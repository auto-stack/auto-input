// Shared by the offline resource and TSF stroke fixtures. Reads a raw
// librime backup only after the profile's writer has flushed and exited.
#ifndef AUTOIME_TESTS_LEARNING_SNAPSHOT_H_
#define AUTOIME_TESTS_LEARNING_SNAPSHOT_H_

#include "../rime_engine.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace learning_fixture {
namespace fs = std::filesystem;

#define SNAPSHOT_CHECK(expr) do { \
  if (!(expr)) { std::fprintf(stderr, "snapshot line %d: %s\n", __LINE__, #expr); return false; } \
} while (false)

inline bool OrdinaryPinyinControl(RimeEngine& engine) {
  const auto session = engine.CreateSession();
  SNAPSHOT_CHECK(session != 0);
  struct CloseSession {
    RimeEngine& engine;
    uintptr_t session;
    ~CloseSession() { engine.DestroySession(session); }
  } close{engine, session};
  for (const char key : std::string("nihao")) SNAPSHOT_CHECK(engine.ProcessKey(session, key, 0));
  RimeEngine::Snapshot snapshot;
  SNAPSHOT_CHECK(engine.GetContext(session, &snapshot) && snapshot.is_composing);
  const auto candidate = std::find(snapshot.candidates.begin(), snapshot.candidates.end(), L"你好");
  SNAPSHOT_CHECK(candidate != snapshot.candidates.end());
  SNAPSHOT_CHECK(engine.SelectCandidateOnPage(session, static_cast<size_t>(candidate -
              snapshot.candidates.begin()), snapshot.version, true));
  bool committed = false, literal = true;
  SNAPSHOT_CHECK(engine.TakeCommit(session, &committed, &literal) == "你好" && committed && !literal);
  return true;
}

// Prefix of librime 1.13.1 src/rime_levers_api.h, not part of rime_api.h.
// Keep the offsets of the preceding callbacks and size-check the module API.
struct RimeCustomSettings;
struct RimeSwitcherSettings;
struct RimeSchemaInfo;
struct RimeUserDictIterator;
struct LeversBackupApi {
  int data_size;
  RimeCustomSettings* (*custom_settings_init)(const char*, const char*);
  void (*custom_settings_destroy)(RimeCustomSettings*);
  Bool (*load_settings)(RimeCustomSettings*);
  Bool (*save_settings)(RimeCustomSettings*);
  Bool (*customize_bool)(RimeCustomSettings*, const char*, Bool);
  Bool (*customize_int)(RimeCustomSettings*, const char*, int);
  Bool (*customize_double)(RimeCustomSettings*, const char*, double);
  Bool (*customize_string)(RimeCustomSettings*, const char*, const char*);
  Bool (*is_first_run)(RimeCustomSettings*);
  Bool (*settings_is_modified)(RimeCustomSettings*);
  Bool (*settings_get_config)(RimeCustomSettings*, RimeConfig*);
  RimeSwitcherSettings* (*switcher_settings_init)();
  Bool (*get_available_schema_list)(RimeSwitcherSettings*, RimeSchemaList*);
  Bool (*get_selected_schema_list)(RimeSwitcherSettings*, RimeSchemaList*);
  void (*schema_list_destroy)(RimeSchemaList*);
  const char* (*get_schema_id)(RimeSchemaInfo*);
  const char* (*get_schema_name)(RimeSchemaInfo*);
  const char* (*get_schema_version)(RimeSchemaInfo*);
  const char* (*get_schema_author)(RimeSchemaInfo*);
  const char* (*get_schema_description)(RimeSchemaInfo*);
  const char* (*get_schema_file_path)(RimeSchemaInfo*);
  Bool (*select_schemas)(RimeSwitcherSettings*, const char*[], int);
  const char* (*get_hotkeys)(RimeSwitcherSettings*);
  Bool (*set_hotkeys)(RimeSwitcherSettings*, const char*);
  Bool (*user_dict_iterator_init)(RimeUserDictIterator*);
  void (*user_dict_iterator_destroy)(RimeUserDictIterator*);
  const char* (*next_user_dict)(RimeUserDictIterator*);
  Bool (*backup_user_dict)(const char*);
};

using Rows = std::vector<std::string>;

// Called only after the adapter has finalized and flushed its sessions/DB.
// Unlike export_user_dict, this raw backup preserves weights and tombstones.
inline bool SnapshotLearning(const RimeEngine& engine, const char* phase,
                      std::string* installation_id, Rows* rows) {
  const auto dll = GetModuleHandleW(fs::u8path(engine.dll_path()).c_str());
  SNAPSHOT_CHECK(dll != nullptr);
  const auto get_api = reinterpret_cast<RimeApi* (*)()>(GetProcAddress(dll, "rime_get_api"));
  SNAPSHOT_CHECK(get_api != nullptr);
  RimeApi* api = get_api();
  SNAPSHOT_CHECK(RIME_PROVIDED(api, get_version) && api->get_version() &&
        std::string(api->get_version()) == "1.13.1");
  SNAPSHOT_CHECK(RIME_PROVIDED(api, deployer_initialize) && RIME_PROVIDED(api, finalize) &&
        RIME_PROVIDED(api, run_task) && RIME_PROVIDED(api, find_module) &&
        RIME_PROVIDED(api, get_user_id) && RIME_PROVIDED(api, get_user_data_sync_dir));
  const std::string shared = engine.shared_data_dir(), user = engine.user_data_dir();
  RIME_STRUCT(RimeTraits, traits);
  traits.shared_data_dir = shared.c_str();
  traits.user_data_dir = user.c_str();
  traits.distribution_name = "AutoIME";
  traits.distribution_code_name = "autoime-ime";
  traits.distribution_version = "0.1.0";
  api->deployer_initialize(&traits);
  struct Finalize {
    RimeApi* api;
    ~Finalize() { api->finalize(); }
  } finalize{api};
  // Load the existing installation identity so backup cannot rewrite DB
  // metadata as it would when exporting under a different user ID.
  SNAPSHOT_CHECK(api->run_task("installation_update"));
  const char* id = api->get_user_id();
  SNAPSHOT_CHECK(id && *id);
  if (installation_id->empty()) *installation_id = id;
  SNAPSHOT_CHECK(*installation_id == id);
  const auto id_path = fs::u8path(id);
  SNAPSHOT_CHECK(id_path == id_path.filename() && id_path != "." && id_path != "..");
  const auto expected_sync = fs::u8path(user) / "sync" / id_path;
  char sync_dir[4096]{};
  api->get_user_data_sync_dir(sync_dir, sizeof(sync_dir));
  SNAPSHOT_CHECK(fs::u8path(sync_dir) == expected_sync);
  const auto backup = expected_sync / "autoime_user.userdb.txt";
  SNAPSHOT_CHECK(!fs::exists(backup));  // never parse a stale snapshot
  auto* module = api->find_module("levers");
  SNAPSHOT_CHECK(RIME_PROVIDED(module, get_api));
  const auto* custom_api = module->get_api();
  SNAPSHOT_CHECK(custom_api && custom_api->data_size >=
        static_cast<int>(sizeof(LeversBackupApi) - sizeof(custom_api->data_size)));
  LeversBackupApi levers{};
  std::memcpy(&levers, custom_api, sizeof(levers));
  SNAPSHOT_CHECK(levers.backup_user_dict && levers.backup_user_dict("autoime_user"));
  const auto snapshot = expected_sync / (std::string(phase) + ".userdb.txt");
  fs::rename(backup, snapshot);
  std::ifstream input(snapshot, std::ios::binary);
  SNAPSHOT_CHECK(input.is_open());
  const auto user_id_header = "#@/user_id\t" + *installation_id;
  bool same_user = false, right_db = false;
  for (std::string line; std::getline(input, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    same_user |= line == user_id_header;
    right_db |= line == "#@/db_name\tautoime_user";
    if (!line.empty() && line.front() != '#') rows->push_back(line);
  }
  SNAPSHOT_CHECK(input.eof() && !input.bad() && same_user && right_db);
  std::sort(rows->begin(), rows->end());
  return true;
}

inline bool OwnerExited(const std::string& instance) {
  std::wstring mutex;
  SNAPSHOT_CHECK(autoime::UserMutexName(instance, &mutex, nullptr));
  const auto deadline = GetTickCount64() + 1000;
  do {
    const HANDLE handle = OpenMutexW(SYNCHRONIZE, FALSE, mutex.c_str());
    if (!handle) return GetLastError() == ERROR_FILE_NOT_FOUND;
    CloseHandle(handle);
    Sleep(10);
  } while (GetTickCount64() < deadline);
  std::fprintf(stderr, "fixture owner did not exit after shutdown\n");
  return false;
}

#undef SNAPSHOT_CHECK

}  // namespace learning_fixture
#endif  // AUTOIME_TESTS_LEARNING_SNAPSHOT_H_
