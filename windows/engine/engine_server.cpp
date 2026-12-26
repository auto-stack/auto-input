// AutoIME shared engine owner (PLAN-078 T-02 prototype, productized by T-03).
//
// One process per interactive user owns librime and the writable user
// dictionary. Clients (TSF DLL, manager, deploy tool) connect to the per-user
// named pipe and forward session operations. Because every session lives in
// this single process, a confirmation learned in one host is immediately
// visible to the next composition in another host, and only this process opens
// %LOCALAPPDATA%\AutoIME\rime\autoime_user.userdb (no LOCK contention).
//
// Startup order: user mutex (single owner) -> RimeEngine deploy/initialize ->
// accept loop. A second instance exits with code 8 so callers use the running
// owner. Clients are authenticated by their token user SID; a mismatching
// client is disconnected before it can touch a session.
#include <windows.h>
#include <sddl.h>

#include <atomic>
#include <memory>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <cstdarg>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../../core/neural_ipc.h"
#include "../../core/neural_job.h"
#include "engine_client.h"
#include "engine_version.h"
#include "protocol.h"
#include "../ime/diag.h"
#include "../ime/deployment.h"
#include "../ime/rime_engine.h"
#include "../ime/user_settings.h"
#include "../ime/english_candidates.h"
#include "../ime/edit_model.h"
#include "../ime/key_router.h"
#include "engine_ui.h"
#include "personal_lexicon.h"
#include "personal_reading.h"
#include "personal_service.h"
#include "profile_backup.h"
#include "programming_vocabulary_store.h"

// The protocol lives in autoime::ipc; the server code reads better with the
// short alias.
namespace ipc = autoime::ipc;

void ImeLog(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  std::fprintf(stderr, "[engine] ");
  std::vfprintf(stderr, fmt, args);
  std::fprintf(stderr, "\n");
  va_end(args);
}

namespace {

void HostLog(const char* fmt, ...);

constexpr const char* kEngineVersion =
    "autoime-engine " AUTOIME_PRODUCT_VERSION "/config1";

struct Options {
  std::wstring pipe_name;
  std::string resources_dir;
  std::string user_data_dir;
  std::string instance;  // side-by-side owner (tests, staged upgrades)
  int idle_exit_ms = 0;  // 0 = stay until shutdown/kill
  bool serve = false;
  bool help = false;
  // PLAN-003/PLAN-004 headless operations (one shot, no --serve). They exist so
  // the same transaction the window runs can be exercised and evidenced without
  // a desktop, and so the tray/menu path has a documented manual entry.
  std::string reading_text;      // --reading <text>
  std::string personal_add_text;  // --personal-add <text>
  std::string personal_code;      // --code <syllables>
  std::string personal_delete_text;  // --personal-delete <text>
  bool personal_list = false;
  bool settings_get = false;
  std::string settings_set;  // --settings-set traditional=1,full_width=0,...
  std::string open_ui;       // --open-ui quickadd|settings
  bool show_reading_source = false;
  std::string shared_data_dir;  // --shared-data-dir (reading source)
  // PLAN-004 evidence: replay keys through the owner with the persisted
  // preferences applied. Tokens are single letters/digits or `vk:NAME[:shift]`.
  std::string type_keys;
  bool commit_first = false;
  // PLAN-005 T-01: select one candidate by its current-page index before
  // committing, so a harness can train a non-first candidate and observe the
  // learned rank. -1 keeps the historical first/`--commit-first` behavior.
  int select_index = -1;
  // PLAN-005 T-01: select by candidate text when training must keep hitting
  // the same word even after the first confirmation reorders the page.
  std::string select_text;
  // PLAN-005 test seam: keep a composition alive so a concurrent backup sees
  // the owner busy instead of silently cancelling it.
  int type_hold_ms = 0;
  // PLAN-003 review F5/F13: `--recall <text>` reports the rank of a personal
  // record through its full, abbreviated and mixed spelling (the production
  // verifier), so a harness can observe recall in the same process as a save.
  std::string personal_recall_text;
  // `--batch <file>`: one UTF-8 operation per line (tab-separated arguments,
  // '#' comments), run by ONE process on one profile ownership. The engine is
  // started lazily, so a line whose outcome needs no redeploy (idempotent save,
  // refused write) costs no dictionary session.
  std::string batch_file;
  // PLAN-005 profile backup/preview/restore. Restore is transactional and
  // takes the same per-profile single-writer lock as every other owner op.
  std::string profile_backup_file;
  std::string profile_preview_file;
  std::string profile_restore_file;
  std::string profile_confirm;   // digest a preview binding approved
  std::string profile_snapshot;  // explicit pre-restore snapshot path
  // PLAN-005 test surface: run the owner callbacks (the settings-window path)
  // in this process, with librime started here, without a UI.
  std::string profile_owner_backup;
  std::string profile_owner_restore;
};

RimeEngine g_engine;
std::mutex g_engine_mutex;
autoime::NeuralJobCenter g_neural_jobs;
std::string g_neural_cfg_key;

std::string NeuralEnv(const char* name) {
  const char* v = std::getenv(name);
  return v ? std::string(v) : std::string();
}

void SyncNeuralJobConfigLocked() {
  const std::string model = NeuralEnv("AUTOIME_NEURAL_MODEL");
  const std::string enable = NeuralEnv("AUTOIME_NEURAL_ENABLE");
  const std::string ort = NeuralEnv("AUTOIME_NEURAL_ORT_LIB");
  const std::string tmo = NeuralEnv("AUTOIME_NEURAL_TIMEOUT_MS");
  const std::string key = enable + "|" + model + "|" + ort + "|" + tmo;
  if (key == g_neural_cfg_key) return;
  g_neural_cfg_key = key;
  uint32_t timeout_ms = autoime::kNeuralInferTimeoutMs;
  if (!tmo.empty()) {
    const int v = std::atoi(tmo.c_str());
    if (v >= 0 && v <= 60000) timeout_ms = static_cast<uint32_t>(v);
  }
  std::string resolved_ort = ort;
  if (resolved_ort.empty()) {
    char exe[MAX_PATH]{};
    if (GetModuleFileNameA(nullptr, exe, MAX_PATH)) {
      const std::string p(exe);
      const size_t slash = p.find_last_of("\\/");
      resolved_ort = (slash == std::string::npos ? std::string() : p.substr(0, slash + 1)) +
                     "onnxruntime.dll";
    }
  }
  const std::string manifest = !NeuralEnv("AUTOIME_NEURAL_MANIFEST").empty() ? NeuralEnv("AUTOIME_NEURAL_MANIFEST") : (g_engine.resources_dir() + "\\neural-model.json");
  const std::string effective_model = (enable == "1") ? model : std::string();
  g_neural_jobs.Configure(manifest, effective_model, resolved_ort, timeout_ms);
}
std::atomic<int> g_clients{0};
std::atomic<bool> g_stop{false};
std::atomic<uint64_t> g_last_activity_ms{0};

// PLAN-003/PLAN-004 user data owned by this process (the only writer).
autoime::UserSettings g_settings;
autoime::ProgrammingVocabularyStore g_vocabulary;
autoime::PinyinReadingSource g_readings;
// Per-session settings generation already applied. Sessions that are composing
// keep the configuration their composition started with and pick up the new one
// at the next idle boundary (kKey/kContext).
std::map<uint64_t, uint32_t> g_session_settings;
// Every session this owner serves (PLAN-004 repair F3/F7: the settings page
// reports how many of them still wait for the current generation).
std::set<uint64_t> g_live_sessions;
uint64_t g_session_epoch = 0;
uint64_t g_next_session = 1;
std::string g_module_dir;

uint64_t NowMs() { return GetTickCount64(); }

std::wstring Utf8ToWide(const std::string& utf8);

// UTF-16 -> UTF-8 for the machine-readable lines this tool prints.
std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                      &out[0], n, nullptr, nullptr);
  return out;
}

// Every machine-readable line this tool prints must be valid JSON, so Windows
// paths ("C:\\dir") and messages are escaped before printing.
std::string JsonEscape(const std::string& in) {
  std::string out;
  for (unsigned char c : in) {
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buffer[8];
          std::snprintf(buffer, sizeof(buffer), "\\u%04x", c);
          out += buffer;
        } else {
          out.push_back(static_cast<char>(c));
        }
    }
  }
  return out;
}

// Case-insensitive path identity for "is this the user dir I own?".
bool ExistsFile(const std::string& path) {
  const DWORD attrs = GetFileAttributesW(Utf8ToWide(path).c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

std::string EnvText(const char* name) {
  wchar_t buffer[32768];
  const DWORD n = GetEnvironmentVariableW(Utf8ToWide(name).c_str(), buffer,
                                          static_cast<DWORD>(32768));
  if (n == 0 || n >= 32768) return std::string();
  return WideToUtf8(std::wstring(buffer, n));
}

using autoime::SameProfilePath;

void Touch() { g_last_activity_ms.store(NowMs()); }

// ---- user preferences and personal lexicon (PLAN-003 / PLAN-004) ----------

// Applies the persisted output preferences to one session. ascii_mode stays
// per-session (the user's Shift click), so it is never overwritten here.
void ApplySettingsToSession(uint64_t session) {
  if (!session) return;
  bool all_applied = true;
  autoime::ApplyOutputOptions(
      g_settings, [session, &all_applied](const char* name, bool value) {
        // PLAN-004 repair F10: a value the engine did not take is not
        // "applied"; the session stays behind and retries at its next key
        // instead of being marked current with its previous values.
        all_applied = g_engine.SetOption(static_cast<uintptr_t>(session), name,
                                         value) &&
                      all_applied;
      });
  if (all_applied)
    g_session_settings[session] = g_settings.generation;
  else
    g_session_settings.erase(session);
}

// A settings change reaches a session at the next safe boundary: an idle
// session picks it up now, a composing one keeps its configuration until the
// composition ends.
void ApplyPendingSettings(uint64_t session, bool allow_while_composing) {
  if (!session) return;
  const uint32_t generation = g_settings.generation;
  const auto applied = g_session_settings.find(session);
  if (applied != g_session_settings.end() && applied->second == generation)
    return;
  if (!allow_while_composing) {
    RimeEngine::Snapshot snapshot;
    if (g_engine.GetContext(static_cast<uintptr_t>(session), &snapshot) &&
        snapshot.is_composing)
      return;
  }
  ApplySettingsToSession(session);
}

// Sessions that still wait for the current generation (PLAN-004 repair F3/F7):
// live sessions running another generation while a composition is open. An
// idle session behind the file catches up at its next key and is not counted
// as "editing". Callers hold g_engine_mutex.
uint32_t PendingSettingsSessions() {
  uint32_t pending = 0;
  for (const uint64_t session : g_live_sessions) {
    const auto applied = g_session_settings.find(session);
    if (applied != g_session_settings.end() &&
        applied->second == g_settings.generation)
      continue;
    RimeEngine::Snapshot snapshot;
    if (g_engine.GetContext(static_cast<uintptr_t>(session), &snapshot) &&
        snapshot.is_composing)
      ++pending;
  }
  return pending;
}

// PLAN-004 repair F2: the file is the single source of truth. The owner used
// to read it once at start, so a write made any other way (command line, a
// restored backup) never reached the three options it applies, while the TSF
// host kept reading `programmer_mode` from the file - two sources of truth.
// The owner now re-reads the file at every key boundary when its stamp changed
// (or once per second, which also covers a write that landed on the same
// timestamp tick as the previous read) and keeps the generation monotonic:
// max(file, memory) + 1 when the values changed.
std::string g_settings_path;
uint64_t g_settings_stamp = 0;
uint64_t g_settings_checked_ms = 0;
bool g_settings_loaded = false;

void AdoptSettings(const autoime::UserSettings& disk) {
  const bool first = !g_settings_loaded;
  const bool same_values = autoime::SameSettingsValues(disk, g_settings);
  uint32_t generation = g_settings.generation;
  if (!first && !same_values) {
    // A new effective generation whether the file's number went up, stayed or
    // went backwards (an older backup restored over newer values).
    generation = (std::max)(disk.generation, g_settings.generation) + 1;
  } else {
    generation = (std::max)(disk.generation, g_settings.generation);
  }
  g_settings = disk;
  g_settings.generation = generation;
  g_settings_loaded = true;
  if (g_vocabulary.loaded())
    g_vocabulary.SetEnabled(g_settings.programming_vocabulary_learning);
}

// Brings g_settings in line with the file (throttled as described above).
// False when the file cannot be read: the last valid state is kept and the
// read is retried at the next boundary; `error` says why.
bool SyncSettings(std::string* error) {
  const std::string path = autoime::DefaultSettingsPath();
  const uint64_t stamp = autoime::FileStamp(path);
  const uint64_t now = NowMs();
  if (g_settings_loaded && g_settings_path == path &&
      stamp == g_settings_stamp && now - g_settings_checked_ms < 1000)
    return true;
  autoime::UserSettings disk;
  std::string read_error;
  if (!autoime::LoadUserSettings(path, &disk, &read_error)) {
    if (error) *error = read_error;
    return false;
  }
  g_settings_path = path;
  g_settings_stamp = stamp;
  g_settings_checked_ms = now;
  AdoptSettings(disk);
  return true;
}

bool LoadSettingsFromDisk(std::string* detail) {
  g_settings_loaded = false;  // the first read adopts the file as it is
  return SyncSettings(detail);
}

// Persists the settings through the single writer (this process) and lets every
// idle session pick them up immediately.
bool ApplyAndSaveSettings(const autoime::UserSettings& next, std::string* detail,
                          bool replace_favorites = false) {
  // Base the new generation on what the file says now, so a value written
  // behind our back is not overwritten by a smaller number (F2).
  std::string ignored;
  SyncSettings(&ignored);
  autoime::UserSettings saved = next;
  saved.generation = g_settings.generation;
  if (!replace_favorites) saved.emoji_favorites = g_settings.emoji_favorites;
  std::string error;
  if (!autoime::SaveUserSettings(&saved, &error)) {
    if (detail) *detail = error.empty() ? "保存失败" : error;
    return false;
  }
  g_settings = saved;
  if (g_vocabulary.loaded())
    g_vocabulary.SetEnabled(g_settings.programming_vocabulary_learning);
  g_settings_path = autoime::DefaultSettingsPath();
  g_settings_stamp = autoime::FileStamp(g_settings_path);
  for (const uint64_t session : g_live_sessions)
    ApplyPendingSettings(session, false);
  if (detail)
    *detail = "已保存（generation " + std::to_string(g_settings.generation) + "）";
  return true;
}

uint64_t VocabularyProcessNonce() {
  LARGE_INTEGER counter{};
  QueryPerformanceCounter(&counter);
  return static_cast<uint64_t>(counter.QuadPart) ^
         (static_cast<uint64_t>(GetCurrentProcessId()) << 32) ^
         static_cast<uint64_t>(GetTickCount64());
}

// All callers hold g_engine_mutex. The store itself is memory-only pending
// state; Load() validates the persisted bytes before accepting any write.
void ReloadProgrammingVocabularyLocked() {
  autoime::ProgrammingVocabularyStore fresh;
  std::string detail;
  if (fresh.Load(g_engine.user_data_dir(), &detail, VocabularyProcessNonce())) {
    fresh.SetEnabled(g_settings.programming_vocabulary_learning);
  } else {
    HostLog("programming vocabulary load failed: %s", detail.c_str());
  }
  g_vocabulary = std::move(fresh);
}

void RefreshVocabularyAfterProfileChangeLocked() {
  std::string detail;
  LoadSettingsFromDisk(&detail);
  ReloadProgrammingVocabularyLocked();
}

// All callers hold g_engine_mutex. Reading a corrupt settings file fails closed
// instead of guessing whether learning is allowed.
bool SyncVocabularySettings(std::string* detail) {
  if (!g_vocabulary.loaded()) {
    if (detail) *detail = "编程词汇档案未成功读取";
    return false;
  }
  std::string error;
  if (!SyncSettings(&error)) {
    if (detail) *detail = error.empty() ? "无法读取设置" : error;
    return false;
  }
  g_vocabulary.SetEnabled(g_settings.programming_vocabulary_learning);
  return true;
}

// The settings window uses the same single writer as IPC and the command line
// (PLAN-004 repair F2/F7): it reads what the owner would apply now, reports a
// read failure instead of showing defaults, and can tell how many sessions
// still wait for the saved values.
bool ToggleOwnerProgrammerMode() {
  std::lock_guard<std::mutex> lock(g_engine_mutex);
  std::string detail;
  if (!SyncSettings(&detail)) return false;
  autoime::UserSettings next = g_settings;
  next.programmer_mode = !next.programmer_mode;
  return ApplyAndSaveSettings(next, &detail);
}

void BindSettingsHost(autoime::UiHost* host) {
  host->toggle_programmer_mode = ToggleOwnerProgrammerMode;
  host->load_settings = [](autoime::UserSettings* out, std::string* detail) {
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    std::string error;
    if (!SyncSettings(&error)) {
      if (detail)
        *detail = error.empty() ? std::string("无法读取设置文件") : error;
      return false;
    }
    *out = g_settings;
    return true;
  };
  host->save_settings = [](autoime::UserSettings* next, std::string* detail) {
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    return ApplyAndSaveSettings(*next, detail);
  };
  host->pending_settings_sessions = []() -> uint32_t {
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    SyncSettings(nullptr);
    return PendingSettingsSessions();
  };
  host->list_programming_vocabulary =
      [](std::vector<autoime::ProgrammingVocabularyWord>* rows,
         std::string* detail) {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        std::string error;
        if (!SyncVocabularySettings(&error)) {
          if (detail) *detail = error;
          return false;
        }
        return g_vocabulary.List(rows, detail);
      };
  host->forget_programming_word =
      [](const std::string& word, std::string* detail) {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        std::string error;
        if (!SyncVocabularySettings(&error)) {
          if (detail) *detail = error;
          return false;
        }
        bool removed = false;
        const bool ok = g_vocabulary.Forget(word, &removed, detail);
        if (ok && !removed && detail) *detail = "该词已不存在";
        return ok;
      };
  host->clear_programming_vocabulary = [](std::string* detail) {
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    std::string error;
    if (!SyncVocabularySettings(&error)) {
      if (detail) *detail = error;
      return false;
    }
    return g_vocabulary.Clear(detail);
  };
}

// The TSF DLL keeps its structural log in %TEMP%\autoime-host.log. An owner
// started by the DLL runs hidden without a console, so a failure that only
// reached stderr was invisible; append it to the same file (PLAN-004 repair
// F7). Payload-free like the DLL's log; `AUTOIME_HOST_LOG` redirects the file
// (isolated tests).
void HostLog(const char* fmt, ...) {
  char path[MAX_PATH];
  size_t length = 0;
  if (const char* override_path = std::getenv("AUTOIME_HOST_LOG")) {
    strncpy_s(path, override_path, _TRUNCATE);
    length = strlen(path);
  } else if (GetTempPathA(MAX_PATH, path) != 0) {
    if (strcat_s(path, "autoime-host.log") != 0) return;
    length = strlen(path);
  } else {
    return;
  }
  if (length == 0) return;
  HANDLE file = CreateFileA(path, FILE_APPEND_DATA,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  SYSTEMTIME st;
  GetLocalTime(&st);
  char line[1024];
  int n = _snprintf_s(line, sizeof(line), _TRUNCATE,
                      "%04u-%02u-%02u %02u:%02u:%02u pid=%lu [engine-owner] ",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                      st.wSecond, GetCurrentProcessId());
  va_list args;
  va_start(args, fmt);
  _vsnprintf_s(line + n, sizeof(line) - static_cast<size_t>(n), _TRUNCATE, fmt,
               args);
  va_end(args);
  strcat_s(line, "\r\n");
  DWORD written = 0;
  WriteFile(file, line, static_cast<DWORD>(strlen(line)), &written, nullptr);
  CloseHandle(file);
}

// Reading source identity/logging without forcing a full deploy (the CLI
// `--reading` probe must work before any dictionary is compiled).
std::string ResolveSharedDataDirForReading(const std::string& module_dir) {
  wchar_t buffer[32768];
  const DWORD n = GetEnvironmentVariableW(L"AUTOIME_RIME_SHARED_DATA_DIR", buffer,
                                          static_cast<DWORD>(32768));
  if (n > 0 && n < 32768) return WideToUtf8(std::wstring(buffer, n));
  if (!module_dir.empty()) {
    const std::string candidate = module_dir + "\\data";
    if (GetFileAttributesW(Utf8ToWide(candidate).c_str()) !=
        INVALID_FILE_ATTRIBUTES)
      return candidate;
  }
  HKEY key = nullptr;
  const char* const paths[] = {"SOFTWARE\\WOW6432Node\\Rime\\Weasel",
                               "SOFTWARE\\Rime\\Weasel"};
  for (const char* path : paths) {
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key) !=
        ERROR_SUCCESS)
      continue;
    char root[MAX_PATH]{};
    DWORD size = sizeof(root);
    DWORD type = 0;
    const LSTATUS status =
        RegQueryValueExA(key, "WeaselRoot", nullptr, &type,
                         reinterpret_cast<LPBYTE>(root), &size);
    RegCloseKey(key);
    if (status == ERROR_SUCCESS && type == REG_SZ)
      return std::string(root) + "\\data";
  }
  return std::string();
}


// The owner resolves rime.dll + data\ next to its own executable (the
// installed package), before the registry WeaselRoot dev fallback.
std::string SelfDirUtf8() {
  wchar_t path[MAX_PATH]{};
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return std::string();
  const size_t slash = std::wstring(path, n).find_last_of(L"\\/");
  if (slash == std::wstring::npos) return std::string();
  const int len = WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(slash),
                                      nullptr, 0, nullptr, nullptr);
  if (len <= 0) return std::string();
  std::string out(static_cast<size_t>(len), char(0));
  WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(slash), &out[0], len,
                      nullptr, nullptr);
  return out;
}

bool ReadMessage(HANDLE pipe, std::vector<char>* buffer, ipc::Header* header) {
  buffer->resize(ipc::kMaxPayload);
  DWORD read = 0;
  if (!ReadFile(pipe, buffer->data(), static_cast<DWORD>(buffer->size()), &read,
                nullptr)) {
    return false;
  }
  if (read < sizeof(ipc::Header)) return false;
  std::memcpy(header, buffer->data(), sizeof(*header));
  if (header->magic != ipc::kMagic || header->version != ipc::kProtocolVersion)
    return false;
  if (read != sizeof(ipc::Header) + header->payload_len) return false;
  Touch();
  return true;
}

bool WriteMessage(HANDLE pipe, ipc::Op op, uint64_t session,
                  const std::string& payload) {
  ipc::Header header{};
  header.magic = ipc::kMagic;
  header.version = ipc::kProtocolVersion;
  header.op = static_cast<uint16_t>(op);
  header.payload_len = static_cast<uint32_t>(payload.size());
  header.session = session;
  std::string message(reinterpret_cast<const char*>(&header), sizeof(header));
  message += payload;
  DWORD written = 0;
  return WriteFile(pipe, message.data(), static_cast<DWORD>(message.size()),
                   &written, nullptr) &&
         written == message.size();
}

bool ClientIsOwner(HANDLE pipe) {
  ULONG pid = 0;
  if (!GetNamedPipeClientProcessId(pipe, &pid)) return false;
  HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return false;
  HANDLE token = nullptr;
  const bool opened = OpenProcessToken(process, TOKEN_QUERY, &token) != 0;
  CloseHandle(process);
  if (!opened) return false;
  DWORD size = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  std::vector<char> buffer(size);
  const bool ok =
      GetTokenInformation(token, TokenUser, buffer.data(), size, &size) != 0;
  CloseHandle(token);
  if (!ok) return false;
  const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
  LPWSTR client_sid = nullptr;
  if (!ConvertSidToStringSidW(user->User.Sid, &client_sid)) return false;
  std::string sid;
  if (!autoime::CurrentUserSidString(&sid, nullptr)) {
    LocalFree(client_sid);
    return false;
  }
  std::wstring wide(sid.begin(), sid.end());
  const bool same = wide == client_sid;
  LocalFree(client_sid);
  return same;
}

// All callers hold the engine lock. A failed or idempotent edit that never
// finalized librime leaves existing sessions and applied settings intact.
void SyncSessionEpoch() {
  const uint64_t epoch = g_engine.session_epoch();
  if (g_session_epoch == epoch) return;
  g_session_epoch = epoch;
  g_session_settings.clear();
  g_live_sessions.clear();
}

bool OwnerPersonalAdd(const std::string& text, const std::string& reading,
                      bool* already, std::string* detail) {
  std::lock_guard<std::mutex> lock(g_engine_mutex);
  const bool ok = autoime::PersonalAdd(g_engine, text, reading, already, detail);
  SyncSessionEpoch();
  return ok;
}

bool OwnerPersonalDelete(const std::string& text, const std::string& reading,
                         int* removed, std::string* detail) {
  std::lock_guard<std::mutex> lock(g_engine_mutex);
  const bool ok = autoime::PersonalDelete(g_engine, text, reading, removed, detail);
  SyncSessionEpoch();
  return ok;
}

deployment::PhraseResult ApplyOwnerPhrases(const std::string& request_path,
                                           const std::string& profile);
void StopOwnerPhraseEngine();
bool RestartOwnerEngine(std::string* detail);

void HandleConnection(HANDLE pipe) {
  g_clients.fetch_add(1);
  // The wire ID belongs to this connection, independent of librime recycling
  // native session IDs after maintenance.
  struct Session {
    uintptr_t native = 0;
    uint64_t epoch = 0;
    bool ascii = false;
  };
  std::map<uint64_t, Session> sessions;
  // PLAN-078 review F-01: the TSF side forgets a commit without repeating the
  // code, so remember the last confirmed (code, text) per session.
  struct Selected { std::string code; std::string text; };
  std::map<uint64_t, Selected> last_selected;
  std::map<uint64_t, std::string> last_code;
  auto native_session = [&](uint64_t id, bool resume = false) -> uintptr_t {
    const auto it = sessions.find(id);
    if (it == sessions.end()) return 0;
    Session& session = it->second;
    const uint64_t epoch = g_engine.session_epoch();
    if (session.native && session.epoch == epoch) return session.native;
    if (!resume) return 0;
    last_code.erase(id);
    last_selected.erase(id);
    const uintptr_t native = g_engine.CreateSession();
    if (!native) return 0;
    if (!g_engine.SetOption(native, "ascii_mode", session.ascii)) {
      g_engine.DestroySession(native);
      return 0;
    }
    g_live_sessions.insert(native);
    SyncSettings(nullptr);
    ApplySettingsToSession(native);
    session.native = native;
    session.epoch = epoch;
    return native;
  };
  auto destroy_session = [&](uint64_t id) {
    if (const uintptr_t native = native_session(id)) {
      g_session_settings.erase(native);
      g_live_sessions.erase(native);
      g_engine.DestroySession(native);
    }
  };
  auto close_connection = [&] {
    {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      for (const auto& entry : sessions) destroy_session(entry.first);
    }
    CloseHandle(pipe);
    g_clients.fetch_sub(1);
  };
  bool hello_ok = false;
  std::vector<char> buffer;
  ipc::Header header{};
  while (!g_stop.load() && ReadMessage(pipe, &buffer, &header)) {
    const char* payload = buffer.data() + sizeof(ipc::Header);
    const size_t payload_size = header.payload_len;
    ipc::Writer out;
    // PLAN-078 review F-08: every connection must authenticate (kHello) before
    // it can touch sessions; kPing stays open for liveness probes.
    const ipc::Op op = static_cast<ipc::Op>(header.op);
    if (!hello_ok && op != ipc::Op::kHello && op != ipc::Op::kPing) {
      out.I32(0);
      WriteMessage(pipe, op, header.session, out.data());
      continue;
    }
    switch (op) {
      case ipc::Op::kHello: {
        if (!ClientIsOwner(pipe)) {
          out.I32(0);
          out.Str("client user does not match the engine owner");
          out.Str("");
          WriteMessage(pipe, ipc::Op::kHelloReply, 0, out.data());
          close_connection();
          return;
        }
        hello_ok = true;
        out.I32(1);
        out.Str(kEngineVersion);
        {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          out.Str(g_engine.deployment_version());
          out.Str(g_engine.user_data_dir());
        }
        out.U32(ipc::kCapabilityPhraseApply | ipc::kCapabilityDictionaryApply |
                ipc::kCapabilityEnglishCandidates | ipc::kCapabilityOfflineLookup |
                ipc::kCapabilityAiCandidateRead | ipc::kCapabilityNeuralRank |
                ipc::kCapabilityProgrammingVocabulary);
        WriteMessage(pipe, ipc::Op::kHelloReply, 0, out.data());
        break;
      }
      case ipc::Op::kCreateSession: {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        SyncSessionEpoch();
        const uintptr_t native = g_engine.CreateSession();
        uint64_t id = 0;
        // PLAN-004: a new session reads the persisted output preferences once,
        // so reopening a host never needs a settings visit. F2: from the file
        // as it is now, not as it was when the owner started.
        if (native) {
          Session session;
          session.native = native;
          session.epoch = g_engine.session_epoch();
          bool disabled = false;
          g_engine.GetStatus(native, &session.ascii, &disabled);
          id = g_next_session++;
          sessions.emplace(id, session);
          g_live_sessions.insert(native);
          SyncSettings(nullptr);
          ApplySettingsToSession(native);
        }
        out.I32(id != 0 ? 1 : 0);
        out.U64(id);
        WriteMessage(pipe, ipc::Op::kCreateSessionReply, 0, out.data());
        break;
      }
      case ipc::Op::kDestroySession: {
        last_selected.erase(header.session);
        last_code.erase(header.session);
        {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          destroy_session(header.session);
        }
        sessions.erase(header.session);
        out.I32(1);
        WriteMessage(pipe, ipc::Op::kDestroySession, header.session,
                     out.data());
        break;
      }
      case ipc::Op::kKey: {
        ipc::Reader in(payload, payload_size);
        int32_t keysym = 0;
        int32_t modifiers = 0;
        bool consumed = false;
        bool known = false;
        if (in.I32(&keysym) && in.I32(&modifiers)) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          // PLAN-004: the next key after a settings save uses the new values -
          // unless a composition is running, which keeps its own configuration.
          // F2: a save made any other way (file written behind the owner's
          // back) converges here too, before the pending check.
          if (const uintptr_t native = native_session(header.session, true)) {
            known = true;
            SyncSettings(nullptr);
            ApplyPendingSettings(native, false);
            consumed = g_engine.ProcessKey(native, keysym, modifiers);
          }
        }
        out.I32(consumed ? 1 : 0);
        out.U8(known ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kKey, header.session, out.data());
        break;
      }
      case ipc::Op::kContext: {
        RimeEngine::Snapshot snapshot;
        const bool known = sessions.count(header.session) != 0;
        bool ok = false;
        if (known) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session))
            ok = g_engine.GetContext(native, &snapshot);
          if (ok) {
            // PLAN-078 review N-05: a key-driven commit (Space/Return) has no
            // select, so remember the composition code on every context read.
            std::string code = snapshot.preedit_utf8;
            code.erase(std::remove_if(code.begin(), code.end(),
                                      [](unsigned char c) {
                                        return c == ' ' || c == '\t';
                                      }),
                       code.end());
            if (!code.empty()) last_code[header.session] = code;
          }
        }
        if (!ok) {
          out.U64(0);
          out.U8(known ? ipc::kSnapSessionOk : 0);
          out.WStr(std::wstring());
          out.I32(0);
          out.I32(0);
          out.I32(0);
          out.I32(0);
          out.I32(0);
          out.Str("");
          out.Str("");
          out.I32(0);
          out.U32(0);
          WriteMessage(pipe, ipc::Op::kContext, header.session, out.data());
          break;
        }
        uint8_t flags = ipc::kSnapSessionOk;
        if (snapshot.is_composing) flags |= ipc::kSnapComposing;
        if (snapshot.is_last_page) flags |= ipc::kSnapLastPage;
        if (snapshot.segment_available) flags |= ipc::kSnapSegmentAvailable;
        if (snapshot.segment_local) flags |= ipc::kSnapSegmentLocal;
        if (snapshot.can_forget_highlighted) flags |= ipc::kSnapCanForget;
        out.U64(snapshot.version);
        out.U8(flags);
        out.WStr(snapshot.preedit_utf16);
        out.I32(snapshot.preedit_cursor);
        out.I32(snapshot.preedit_sel_start);
        out.I32(snapshot.preedit_sel_end);
        out.I32(snapshot.highlighted);
        out.I32(snapshot.page_no);
        out.Str(snapshot.select_keys);
        out.Str(snapshot.commit_preview_utf8);
        out.I32(snapshot.segment_prefix_end);
        out.U32(static_cast<uint32_t>(snapshot.candidates.size()));
        for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
          out.WStr(snapshot.candidates[i]);
          out.WStr(i < snapshot.labels.size() ? snapshot.labels[i]
                                              : std::wstring());
          out.WStr(i < snapshot.comments.size() ? snapshot.comments[i]
                                                : std::wstring());
        }
        WriteMessage(pipe, ipc::Op::kContext, header.session, out.data());
        break;
      }
      case ipc::Op::kToggleSegment: {
        ipc::Reader in(payload, payload_size);
        uint64_t version = 0;
        bool toggled = false;
        if (in.U64(&version)) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session))
            toggled = g_engine.ToggleSegment(native, version);
        }
        out.I32(toggled ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kToggleSegment, header.session, out.data());
        break;
      }
      case ipc::Op::kStatus: {
        bool ascii_mode = false;
        bool disabled = true;
        if (sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session, true)) {
            if (g_engine.GetStatus(native, &ascii_mode, &disabled))
              sessions.at(header.session).ascii = ascii_mode;
          } else {
            disabled = true;
          }
        }
        out.I32(ascii_mode ? 1 : 0);
        out.I32(disabled ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kStatus, header.session, out.data());
        break;
      }
      case ipc::Op::kSetOption: {
        ipc::Reader in(payload, payload_size);
        std::string name;
        int32_t value = 0;
        bool applied = false;
        if (in.Str(&name) && in.I32(&value)) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          // PLAN-004 repair F10: answer what the engine did, not "ok".
          if (const uintptr_t native = native_session(header.session, true)) {
            applied = g_engine.SetOption(native, name.c_str(), value != 0);
            if (applied && name == "ascii_mode")
              sessions.at(header.session).ascii = value != 0;
          }
        }
        out.I32(applied ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kSetOption, header.session, out.data());
        break;
      }
      case ipc::Op::kSelectCompleteCandidate:
      case ipc::Op::kSelect: {
        ipc::Reader in(payload, payload_size);
        int32_t index = -1;
        uint64_t version = 0;
        bool selected = false;
        if (in.I32(&index) && index >= 0 && in.U64(&version)) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session)) {
            // Remember the raw code for a possible learning rollback.
            RimeEngine::Snapshot before;
            if (g_engine.GetContext(native, &before)) {
              std::string code = before.preedit_utf8;
              code.erase(std::remove_if(code.begin(), code.end(),
                                        [](unsigned char c) {
                                          return c == ' ' || c == '\t';
                                        }),
                         code.end());
              last_code[header.session] = code;
            }
            selected = g_engine.SelectCandidateOnPage(
                native, index, version,
                static_cast<ipc::Op>(header.op) == ipc::Op::kSelectCompleteCandidate);
          }
        }
        out.I32(selected ? 1 : 0);
        WriteMessage(pipe, static_cast<ipc::Op>(header.op), header.session, out.data());
        break;
      }
      case ipc::Op::kCommit: {
        std::string text;
        bool has = false;
        bool literal = false;
        uint64_t token = 0;
        if (sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session))
            text = g_engine.TakeCommit(native, &has, &literal, &token);
        }
        if (literal) {
          // No Rime selection occurred, so a failed edit needs no learning
          // rollback and must not reuse an earlier selection's code.
          last_code.erase(header.session);
          last_selected.erase(header.session);
        } else if (has) {
          const auto code = last_code.find(header.session);
          if (code != last_code.end()) {
            last_selected[header.session] = Selected{code->second, text};
            last_code.erase(code);
          }
        }
        out.I32(has ? 1 : 0);
        out.Str(text);
        out.U64(token);
        WriteMessage(pipe, ipc::Op::kCommit, header.session, out.data());
        break;
      }
      case ipc::Op::kClear: {
        last_code.erase(header.session);
        if (sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session))
            g_engine.ClearComposition(native);
        }
        out.I32(1);
        WriteMessage(pipe, ipc::Op::kClear, header.session, out.data());
        break;
      }
      case ipc::Op::kConfirm: {
        ipc::Reader in(payload, payload_size);
        uint64_t token = 0;
        uint8_t accepted = 0;
        bool confirmed = false;
        if (in.U64(&token) && in.U8(&accepted) && accepted <= 1) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session))
            confirmed = g_engine.ConfirmCommit(native, token, accepted != 0);
        }
        out.I32(confirmed ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kConfirm, header.session, out.data());
        break;
      }
      case ipc::Op::kForgetLearnedCandidate: {
        ipc::Reader in(payload, payload_size);
        uint64_t version = 0;
        int32_t index = -1;
        bool forgotten = false;
        if (in.U64(&version) && version && in.I32(&index) && index >= 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session))
            forgotten = g_engine.ForgetLearnedCandidate(native, index, version);
        }
        out.I32(forgotten ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kForgetLearnedCandidate, header.session, out.data());
        break;
      }
      case ipc::Op::kForget: {
        // The host failed to apply an already committed text. librime learned
        // the confirmation at select time, so replay the same code in a
        // scratch session and delete that user-dictionary entry.
        ipc::Reader in(payload, payload_size);
        std::string code, text;
        bool ok = in.Str(&code) && in.Str(&text);
        if (ok && code.empty()) {
          const auto remembered = last_selected.find(header.session);
          if (remembered != last_selected.end()) {
            code = remembered->second.code;
            if (text.empty()) text = remembered->second.text;
          }
        }
        // A forget that cannot find the entry is benign: the contract is
        // "do not count this learning", and librime may never have written it.
        bool deleted = false;
        if (ok) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          ok = native_session(header.session) != 0;
          const uintptr_t scratch = ok && !code.empty() ? g_engine.CreateSession() : 0;
          if (scratch != 0) {
            for (char c : code) {
              const bool upper = c >= 'A' && c <= 'Z';
              g_engine.ProcessKey(scratch, static_cast<int>(c), upper ? 1 : 0);
            }
            RimeEngine::Snapshot snapshot;
            if (g_engine.GetContext(scratch, &snapshot)) {
              const std::wstring target = Utf8ToWide(text);
              // PLAN-078 review N-05: the confirmed entry may sit on a later
              // page after other learning; walk the pages before giving up.
              for (int page = 0; page < 20; ++page) {
                for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
                  if (snapshot.candidates[i] == target &&
                      g_engine.DeleteCandidateOnPage(scratch, i)) {
                    deleted = true;
                    break;
                  }
                }
                if (deleted || snapshot.is_last_page) break;
                g_engine.ProcessKey(scratch, 0xff56, 0);  // Page_Down
                if (!g_engine.GetContext(scratch, &snapshot)) break;
              }
            }
            g_engine.DestroySession(scratch);
          }
        }
        if (deleted) last_selected.erase(header.session);
        out.I32(ok ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kForget, header.session, out.data());
        break;
      }
      case ipc::Op::kPing: {
        out.U64(NowMs());
        WriteMessage(pipe, ipc::Op::kPing, 0, out.data());
        break;
      }
      case ipc::Op::kDeploy: {
        // A redeploy finalizes librime, which drops every live session; clients
        // recover by recreating their session on the next composition.
        ipc::Reader in(payload, payload_size);
        std::string resources, user_dir;
        bool ok = in.Str(&resources) && in.Str(&user_dir);
        std::string deploy_error;
        bool fallback = false;
        bool disabled = false;
        std::string schema;
        std::string version;
        std::string detail;
        {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (ok && !user_dir.empty() &&
              !SameProfilePath(g_engine.user_data_dir(), user_dir)) {
            deploy_error = "owner serves a different user data dir";
            ok = false;
          }
          if (ok) {
            if (!resources.empty())
              g_engine.SetPaths(resources, g_engine.user_data_dir());
            const auto recovered = deployment::RecoverPendingPhrase(
                g_engine.user_data_dir(), &deploy_error,
                {StopOwnerPhraseEngine, RestartOwnerEngine});
            if (recovered == deployment::PhraseRecovery::kNone) {
              ok = g_engine.Redeploy(&deploy_error);
              SyncSessionEpoch();
            } else {
              ok = recovered == deployment::PhraseRecovery::kRestored;
              if (ok) deploy_error.clear();
            }
          }
          fallback = g_engine.fallback();
          disabled = g_engine.disabled();
          schema = g_engine.schema();
          version = g_engine.deployment_version();
          detail = g_engine.deployment_detail();
        }
        out.I32(ok ? 1 : 0);
        out.I32(fallback ? 1 : 0);
        out.I32(disabled ? 1 : 0);
        out.Str(schema);
        out.Str(version);
        out.Str(detail);
        out.Str(deploy_error);
        WriteMessage(pipe, ipc::Op::kDeploy, 0, out.data());
        break;
      }
      case ipc::Op::kPhraseApply: {
        ipc::Reader in(payload, payload_size);
        std::string request_path, profile;
        deployment::PhraseResult result;
        if (in.Str(&request_path) &&
            (in.remaining() == 0 || in.Str(&profile))) {
          result = ApplyOwnerPhrases(request_path, profile);
        } else {
          result.code = 4;
          result.detail = "invalid phrase request";
        }
        out.I32(result.code);
        out.U8(result.conflict ? 1 : 0);
        out.U8(result.busy ? 1 : 0);
        out.U8(result.rolled_back ? 1 : 0);
        out.U8(result.recovered ? 1 : 0);
        out.Str(result.before_version);
        out.Str(result.after_version);
        out.Str(result.detail);
        WriteMessage(pipe, ipc::Op::kPhraseApply, 0, out.data());
        break;
      }
      case ipc::Op::kOpenUi: {
        ipc::Reader in(payload, payload_size);
        int32_t kind = 0;
        const bool parsed = in.I32(&kind);
        // P003-F12: answer ok=0 when no UI thread/window can show it.
        const bool valid = kind >= static_cast<int>(autoime::UiKind::kQuickAdd) &&
                           kind <= static_cast<int>(autoime::UiKind::kEnglishPhrases);
        const bool opened = parsed && valid &&
            autoime::RequestUi(static_cast<autoime::UiKind>(kind));
        out.I32(opened ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kOpenUi, 0, out.data());
        break;
      }
      case ipc::Op::kPersonalAdd: {
        ipc::Reader in(payload, payload_size);
        std::string text, reading;
        bool ok = in.Str(&text) && in.Str(&reading);
        bool already = false;
        std::string detail;
        if (!ok) {
          detail = "请求格式错误";
        } else {
          ok = OwnerPersonalAdd(text, reading, &already, &detail);
        }
        out.I32(ok ? 1 : 0);
        out.I32(already ? 1 : 0);
        out.Str(detail);
        WriteMessage(pipe, ipc::Op::kPersonalAdd, 0, out.data());
        break;
      }
      case ipc::Op::kPersonalDelete: {
        ipc::Reader in(payload, payload_size);
        std::string text, reading;
        bool ok = in.Str(&text) && in.Str(&reading);
        int removed = 0;
        std::string detail;
        if (!ok) {
          detail = "请求格式错误";
        } else {
          ok = OwnerPersonalDelete(text, reading, &removed, &detail);
        }
        out.I32(ok ? 1 : 0);
        out.I32(removed);
        out.Str(detail);
        WriteMessage(pipe, ipc::Op::kPersonalDelete, 0, out.data());
        break;
      }
      case ipc::Op::kPersonalList: {
        autoime::PersonalLexicon lexicon;
        std::string error;
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        // P003-F12: a table the owner cannot read is an error, not "empty".
        if (!lexicon.Load(g_engine.user_data_dir(), &error)) {
          out.I32(0);
          out.Str(error);
          WriteMessage(pipe, ipc::Op::kPersonalList, 0, out.data());
          break;
        }
        const std::vector<autoime::PersonalEntry>& entries = lexicon.entries();
        out.I32(1);
        out.U32(static_cast<uint32_t>(entries.size()));
        for (const autoime::PersonalEntry& entry : entries) {
          out.Str(entry.text);
          out.Str(entry.reading);
        }
        WriteMessage(pipe, ipc::Op::kPersonalList, 0, out.data());
        break;
      }
      case ipc::Op::kSettingsGet: {
        // F2: report the file as it is now (an out-of-band write is adopted
        // here first). F10: with a session id the reply also carries what that
        // session's engine reports, and how many sessions still wait.
        bool known = false;
        bool simplification = true;
        bool full_shape = false;
        bool ascii_punct = false;
        uint32_t applied_generation = 0;
        uint32_t pending = 0;
        int32_t traditional_now = 0, full_width_now = 0, ascii_punct_now = 0,
                programmer_now = 0;
        uint32_t generation_now = 0;
        {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          SyncSettings(nullptr);
          pending = PendingSettingsSessions();
          if (const uintptr_t session = native_session(header.session)) {
            known = g_engine.GetOption(session, "simplification", &simplification) &&
                    g_engine.GetOption(session, "full_shape", &full_shape) &&
                    g_engine.GetOption(session, "ascii_punct", &ascii_punct);
            if (known) {
              const auto applied = g_session_settings.find(session);
              if (applied != g_session_settings.end())
                applied_generation = applied->second;
            }
          }
          // Final-review finding: the reply used to read g_settings after the
          // lock was released, while another connection could adopt a newer
          // file. Snapshot the values under the same lock as the session map.
          traditional_now = g_settings.traditional ? 1 : 0;
          full_width_now = g_settings.full_width ? 1 : 0;
          ascii_punct_now = g_settings.ascii_punct ? 1 : 0;
          programmer_now = g_settings.programmer_mode ? 1 : 0;
          generation_now = g_settings.generation;
        }
        out.I32(1);
        out.I32(traditional_now);
        out.I32(full_width_now);
        out.I32(ascii_punct_now);
        out.I32(programmer_now);
        out.U32(generation_now);
        out.U32(pending);
        out.I32(known ? 1 : 0);
        out.I32(known && !simplification ? 1 : 0);  // traditional
        out.I32(full_shape ? 1 : 0);
        out.I32(ascii_punct ? 1 : 0);
        out.U32(applied_generation);
        out.I32(g_settings.programming_vocabulary_learning ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kSettingsGet, 0, out.data());
        break;
      }
      case ipc::Op::kSettingsSet: {
        ipc::Reader in(payload, payload_size);
        int32_t traditional = 0, full_width = 0, ascii_punct = 0, programmer = 0;
        bool ok = in.I32(&traditional) && in.I32(&full_width) &&
                  in.I32(&ascii_punct) && in.I32(&programmer);
        int32_t programming_learning = 0;
        const bool has_programming_learning = in.I32(&programming_learning);
        if (has_programming_learning &&
            (programming_learning < 0 || programming_learning > 1))
          ok = false;
        if (in.remaining() != 0) ok = false;
        std::string detail;
        uint32_t saved_generation = 0;
        uint32_t pending_sessions = 0;
        if (!ok) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          SyncSettings(nullptr);
          autoime::UserSettings next = g_settings;
          next.traditional = traditional != 0;
          next.full_width = full_width != 0;
          next.ascii_punct = ascii_punct != 0;
          next.programmer_mode = programmer != 0;
          if (has_programming_learning)
            next.programming_vocabulary_learning = programming_learning != 0;
          ok = ApplyAndSaveSettings(next, &detail);
          // Final-review finding: the generation and the pending count were
          // read after the lock was released; PendingSettingsSessions also
          // iterates g_live_sessions and calls into the engine, so it must
          // stay under g_engine_mutex.
          saved_generation = g_settings.generation;
          pending_sessions = ok ? PendingSettingsSessions() : 0;
        }
        out.I32(ok ? 1 : 0);
        out.Str(detail);
        out.U32(saved_generation);
        // PLAN-004 repair F7: "saved" and "who applies it when" are two facts.
        // Sessions still editing a composition apply the save at their next
        // input; the settings page reports that instead of a constant line.
        out.U32(pending_sessions);
        WriteMessage(pipe, ipc::Op::kSettingsSet, 0, out.data());
        break;
      }
      case ipc::Op::kLookupOffline: {
        ipc::Reader in(payload, payload_size);
        uint8_t kind = 0;
        uint32_t page = 0;
        std::string code;
        bool ok = false, more = false;
        std::vector<std::wstring> items;
        if (header.session == 0 && in.U8(&kind) && in.Str(&code) &&
            in.U32(&page) && in.remaining() == 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          ok = g_engine.LookupOffline(static_cast<autoime::LookupKind>(kind),
                                      code, page, &items, &more);
        }
        out.U8(ok ? 1 : 0);
        out.U8(more ? 1 : 0);
        out.U32(static_cast<uint32_t>(items.size()));
        for (const auto& item : items) out.WStr(item);
        WriteMessage(pipe, ipc::Op::kLookupOffline, header.session, out.data());
        break;
      }
      case ipc::Op::kReadAiCandidate: {
        ipc::Reader in(payload, payload_size);
        uint64_t version = 0;
        int32_t highlighted = -1;
        std::wstring expected_text;
        autoime::AiCandidateRead read;
        bool parsed = in.U64(&version) && in.I32(&highlighted) &&
                      in.WStr(&expected_text) && in.remaining() == 0 &&
                      version != 0 && highlighted >= 0;
        if (parsed) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session)) {
            if (!g_engine.ReadCompleteCandidate(native, version, highlighted,
                                                expected_text, &read)) {
              read.status = autoime::AiCandidateStatus::kUnavailable;
            }
          }
        }
        out.I32(static_cast<int32_t>(read.status));
        out.U64(read.version);
        out.I32(read.highlighted);
        out.I32(read.page_no);
        out.WStr(read.text);
        out.I32(read.learned_count);
        out.Str(read.reading);
        WriteMessage(pipe, ipc::Op::kReadAiCandidate, header.session, out.data());
        break;
      }
      case ipc::Op::kNeuralContext: {
        ipc::Reader in(payload, payload_size);
        uint8_t clear = 0;
        std::string text;
        bool ok = false;
        if (in.U8(&clear) && clear <= 1 && in.Str(&text) && text.size() <= 4096 &&
            in.remaining() == 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session))
            ok = g_engine.NeuralSetContext(native, clear != 0, text);
        }
        out.I32(ok ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kNeuralContext, header.session, out.data());
        break;
      }
      case ipc::Op::kNeuralPool: {
        autoime::NeuralPool pool;
        pool.status = autoime::NeuralPoolStatus::kUnavailable;
        if (sessions.count(header.session) != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session))
            g_engine.EnumerateNeuralPool(native, &pool);
        }
        autoime::neural_ipc::WritePoolReply(&out, pool);
        WriteMessage(pipe, ipc::Op::kNeuralPool, header.session, out.data());
        break;
      }
      case ipc::Op::kNeuralSelect: {
        ipc::Reader in(payload, payload_size);
        uint8_t action = 0;
        autoime::NativeCandidateIdentity id;
        int32_t abs_i = -1, end_p = -1;
        autoime::NeuralSelectStatus status = autoime::NeuralSelectStatus::kUnavailable;
        if (in.U8(&action) && action >= 1 && action <= 2 && in.U64(&id.version) &&
            in.I32(&abs_i) && in.I32(&end_p) && in.Str(&id.text) &&
            in.Str(&id.reading) && in.Str(&id.genuine_text) && in.remaining() == 0) {
          id.abs_index = abs_i;
          id.end_pos = end_p;
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session)) {
            RimeEngine::Snapshot before;
            if (g_engine.GetContext(native, &before)) {
              std::string code = before.preedit_utf8;
              code.erase(std::remove_if(code.begin(), code.end(), [](unsigned char c) {
                return c == ' ' || c == '\t';
              }), code.end());
              last_code[header.session] = code;
            }
            if (!g_engine.SelectNeuralCandidate(native, action, id, &status))
              status = autoime::NeuralSelectStatus::kUnavailable;
          }
        }
        out.I32(static_cast<int32_t>(status));
        WriteMessage(pipe, ipc::Op::kNeuralSelect, header.session, out.data());
        break;
      }
      case ipc::Op::kNeuralPinyinMatch: {
        ipc::Reader in(payload, payload_size);
        std::string code, text;
        bool ok = false, match = false;
        if (in.Str(&code) && in.Str(&text) && in.remaining() == 0 &&
            !code.empty() && !text.empty()) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (const uintptr_t native = native_session(header.session)) {
            ok = g_engine.VerifyNeuralPredictionPinyin(native, code, text, &match);
          }
        }
        out.I32(ok ? 1 : 0);
        out.I32(match ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kNeuralPinyinMatch, header.session, out.data());
        break;
      }
      case ipc::Op::kNeuralRerankRequest: {
        ipc::Reader in(payload, payload_size);
        uint64_t version = 0, client_token = 0, job_id = 0;
        autoime::NeuralRerankStatus status = autoime::NeuralRerankStatus::kDisabled;
        if (in.U64(&version) && in.U64(&client_token) && in.remaining() == 0 && version != 0) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          SyncNeuralJobConfigLocked();
          const uintptr_t native = native_session(header.session);
          if (!native) {
            status = autoime::NeuralRerankStatus::kStale;
          } else if (!g_neural_jobs.configured()) {
            status = autoime::NeuralRerankStatus::kDisabled;
          } else {
            RimeEngine::Snapshot snap;
            if (!g_engine.GetContext(native, &snap) || snap.version != version) {
              status = autoime::NeuralRerankStatus::kStale;
            } else {
              autoime::NeuralPool pool;
              if (g_engine.EnumerateNeuralPool(native, &pool) &&
                  pool.status == autoime::NeuralPoolStatus::kOk && pool.rerankable()) {
                job_id = g_neural_jobs.Submit(header.session, client_token, pool,
                                             g_engine.NeuralContextText(native));
                status = job_id ? autoime::NeuralRerankStatus::kPending
                                : autoime::NeuralRerankStatus::kDisabled;
              } else {
                status = autoime::NeuralRerankStatus::kNotRerankable;
              }
            }
          }
        }
        out.I32(static_cast<int32_t>(status));
        out.U64(job_id);
        WriteMessage(pipe, ipc::Op::kNeuralRerankRequest, header.session, out.data());
        break;
      }
      case ipc::Op::kNeuralRerankPoll: {
        ipc::Reader in(payload, payload_size);
        uint64_t job_id = 0, expected_version = 0;
        autoime::NeuralJobResult res;
        if (in.U64(&job_id) && in.U64(&expected_version) && in.remaining() == 0) {
          g_neural_jobs.PollForSession(job_id, header.session, expected_version, &res);
          res.job_id = job_id;
          if (res.status == autoime::NeuralRerankStatus::kReady) {
            std::lock_guard<std::mutex> lock(g_engine_mutex);
            const uintptr_t native = native_session(header.session);
            RimeEngine::Snapshot snap;
            const bool ok = native && g_engine.GetContext(native, &snap);
            if (!ok || expected_version == 0 || snap.version != expected_version) {
              res.status = autoime::NeuralRerankStatus::kStale;
              res.view.clear();
              res.has_suggestion = false;
            } else if (res.job_ms > autoime::kNeuralFirstFrameBudgetMs) {
              res.status = autoime::NeuralRerankStatus::kSuggestionOnly;
              res.view.clear();
              res.suggestion.id.version = res.source_version;
            }
          }
        } else {
          res.status = autoime::NeuralRerankStatus::kStale;
        }
        out.I32(static_cast<int32_t>(res.status));
        out.Double(res.job_ms);
        out.Double(res.score_ms);
        out.Str(res.detail.substr(0, 128));
        out.U32(static_cast<uint32_t>(res.view.size()));
        for (const auto& v : res.view) autoime::neural_ipc::WriteViewItem(&out, v);
        out.U8(res.has_suggestion ? 1 : 0);
        if (res.has_suggestion) autoime::neural_ipc::WriteViewItem(&out, res.suggestion);
        WriteMessage(pipe, ipc::Op::kNeuralRerankPoll, header.session, out.data());
        break;
      }
      case ipc::Op::kEnglishCandidates: {
        ipc::Reader in(payload, payload_size);
        std::string prefix;
        uint32_t page = 0;
        bool more = false;
        std::vector<std::string> matches;
        std::vector<uint8_t> match_sources;
        uint64_t vocabulary_revision = 0;
        uint8_t include_vocabulary = 0;
        const bool parsed = in.Str(&prefix) && in.U32(&page) &&
            (!in.remaining() || (in.U8(&include_vocabulary) &&
                                 include_vocabulary == 1 && !in.remaining()));
        if (parsed) {
          std::unique_lock<std::mutex> lock(g_engine_mutex, std::try_to_lock);
          if (lock.owns_lock()) {
            const bool readable = SyncSettings(nullptr);
            const bool vocabulary_visible = include_vocabulary && readable &&
                g_settings.english_candidates &&
                g_settings.programming_vocabulary_learning &&
                g_vocabulary.loaded();
            const bool vocabulary_prefix =
                vocabulary_visible &&
                autoime::IsProgrammingVocabularyPrefix(prefix);
            if (autoime::IsEnglishCode(prefix) || vocabulary_prefix) {
              const std::string path = g_engine.resources_dir() + "\\" +
                                       autoime::kEnglishWordList;
              static std::string loaded_path;
              static std::vector<std::string> words;
              static const std::vector<std::string> no_words;
              if (loaded_path != path && autoime::LoadEnglishWords(path, &words))
                loaded_path = path;
              std::vector<autoime::EnglishPhrase> phrases;
              autoime::LoadEnglishPhrases(g_engine.user_data_dir() + "\\" +
                                         autoime::kEnglishPhraseFile, &phrases);
              std::vector<std::string> vocabulary;
              if (vocabulary_prefix) {
                for (size_t page_no = 0;; ++page_no) {
                  bool auto_more = false;
                  const auto chunk = autoime::MatchProgrammingVocabulary(
                      prefix, g_vocabulary.words(), page_no, &auto_more);
                  for (const auto& item : chunk)
                    vocabulary.push_back(item.text);
                  if (!auto_more) break;
                }
              }
              matches = autoime::MatchEnglishCandidates(
                  prefix, phrases, loaded_path == path ? words : no_words, page,
                  &more, vocabulary, vocabulary_prefix, &match_sources);
              if (vocabulary_visible)
                vocabulary_revision = g_vocabulary.revision();
            }
          }
        }
        out.U8(more ? 1 : 0);
        out.U32(static_cast<uint32_t>(matches.size()));
        for (const auto& text : matches) out.WStr(autoime::Utf8ToUtf16(text));
        if (include_vocabulary) {
          out.U64(vocabulary_revision);
          for (uint8_t source : match_sources) out.U8(source);
        }
        WriteMessage(pipe, ipc::Op::kEnglishCandidates, 0, out.data());
        break;
      }
      case ipc::Op::kVocabularyObserve: {
        ipc::Reader in(payload, payload_size);
        uint64_t event_id = 0;
        std::string word;
        const bool parsed = in.U64(&event_id) && in.Str(&word) &&
                            in.remaining() == 0;
        autoime::VocabularyObservation result;
        std::string detail;
        if (!parsed) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (SyncVocabularySettings(&detail))
            result = g_vocabulary.Observe(word, event_id, NowMs());
        }
        out.I32(result.ok ? 1 : 0);
        out.U8(result.accepted ? 1 : 0);
        out.U8(result.duplicate ? 1 : 0);
        out.U8(result.pending ? 1 : 0);
        out.U8(result.persisted ? 1 : 0);
        out.U32(result.typed);
        out.U32(result.selected);
        out.U64(result.revision);
        out.Str(result.detail.empty() ? detail : result.detail);
        WriteMessage(pipe, ipc::Op::kVocabularyObserve, 0, out.data());
        break;
      }
      case ipc::Op::kVocabularyQuery: {
        ipc::Reader in(payload, payload_size);
        std::string prefix;
        uint32_t page = 0;
        const bool parsed = in.Str(&prefix) && in.U32(&page) &&
                            in.remaining() == 0 &&
                            autoime::IsProgrammingVocabularyPrefix(prefix);
        autoime::VocabularyQueryResult result;
        std::string detail;
        if (!parsed) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (SyncVocabularySettings(&detail))
            result = g_vocabulary.Query(prefix, page);
        }
        out.I32(result.ok ? 1 : 0);
        out.U8(result.enabled ? 1 : 0);
        out.U8(result.more ? 1 : 0);
        out.U64(result.revision);
        out.U32(static_cast<uint32_t>(result.total));
        out.U32(static_cast<uint32_t>(result.items.size()));
        for (const auto& item : result.items) {
          out.Str(item.text);
          out.U32(item.typed);
          out.U32(item.selected);
          out.U64(item.score);
          out.U8(item.literal ? 1 : 0);
        }
        WriteMessage(pipe, ipc::Op::kVocabularyQuery, 0, out.data());
        break;
      }
      case ipc::Op::kVocabularyConfirm: {
        ipc::Reader in(payload, payload_size);
        std::string word, query;
        uint64_t revision = 0, confirmation_id = 0;
        const bool parsed = in.Str(&word) && in.Str(&query) &&
                            in.U64(&revision) && in.U64(&confirmation_id) &&
                            in.remaining() == 0 && revision != 0;
        autoime::VocabularyConfirmation result;
        std::string detail;
        if (!parsed) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (SyncVocabularySettings(&detail))
            result =
                g_vocabulary.Confirm(word, query, revision, confirmation_id);
        }
        out.I32(result.ok ? 1 : 0);
        out.U8(result.counted ? 1 : 0);
        out.U8(result.stale ? 1 : 0);
        out.U8(result.duplicate ? 1 : 0);
        out.U32(result.typed);
        out.U32(result.selected);
        out.U64(result.revision);
        out.Str(result.detail.empty() ? detail : result.detail);
        WriteMessage(pipe, ipc::Op::kVocabularyConfirm, 0, out.data());
        break;
      }
      case ipc::Op::kVocabularyForget: {
        ipc::Reader in(payload, payload_size);
        std::string word;
        const bool parsed = in.Str(&word) && in.remaining() == 0 &&
                            autoime::IsProgrammingVocabularyWord(word);
        bool ok = false, removed = false;
        std::string detail;
        uint64_t revision = 0;
        if (!parsed) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (SyncVocabularySettings(&detail))
            ok = g_vocabulary.Forget(word, &removed, &detail);
          revision = g_vocabulary.revision();
        }
        out.I32(ok ? 1 : 0);
        out.U8(removed ? 1 : 0);
        out.U64(revision);
        out.Str(detail);
        WriteMessage(pipe, ipc::Op::kVocabularyForget, 0, out.data());
        break;
      }
      case ipc::Op::kVocabularyClear: {
        ipc::Reader in(payload, payload_size);
        bool ok = false;
        std::string detail;
        uint64_t revision = 0;
        if (in.remaining() != 0) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (SyncVocabularySettings(&detail))
            ok = g_vocabulary.Clear(&detail);
          revision = g_vocabulary.revision();
        }
        out.I32(ok ? 1 : 0);
        out.U64(revision);
        out.Str(detail);
        WriteMessage(pipe, ipc::Op::kVocabularyClear, 0, out.data());
        break;
      }
      case ipc::Op::kVocabularyList: {
        ipc::Reader in(payload, payload_size);
        bool ok = false;
        std::string detail;
        std::vector<autoime::ProgrammingVocabularyWord> rows;
        uint64_t revision = 0;
        if (in.remaining() != 0) {
          detail = "请求格式错误";
        } else {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (SyncVocabularySettings(&detail))
            ok = g_vocabulary.List(&rows, &detail);
          revision = g_vocabulary.revision();
        }
        out.I32(ok ? 1 : 0);
        out.U64(revision);
        out.U32(static_cast<uint32_t>(rows.size()));
        for (const auto& row : rows) {
          out.Str(row.text);
          out.U32(row.typed);
          out.U32(row.selected);
        }
        WriteMessage(pipe, ipc::Op::kVocabularyList, 0, out.data());
        break;
      }
      case ipc::Op::kEmojiFavorite: {
        ipc::Reader in(payload, payload_size);
        std::string id, saved;
        uint8_t add = 0;
        bool ok = false;
        if (in.Str(&id) && in.U8(&add) && add <= 1 && !id.empty() && id.size() <= 256 &&
            id.size() % 4 == 0 && id.find_first_not_of("0123456789abcdef") == std::string::npos) {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          if (SyncSettings(nullptr)) {
            auto next = g_settings;
            std::string list;
            size_t start = 0;
            while (start < next.emoji_favorites.size()) {
              const size_t end = next.emoji_favorites.find(',', start);
              const std::string item = next.emoji_favorites.substr(start, end - start);
              if (item != id) list += (list.empty() ? "" : ",") + item;
              if (end == std::string::npos) break;
              start = end + 1;
            }
            if (add) list += (list.empty() ? "" : ",") + id;
            if (list.size() <= 8192) {
              next.emoji_favorites = std::move(list);
              ok = ApplyAndSaveSettings(next, nullptr, true);
              if (ok) saved = next.emoji_favorites;
            }
          }
        }
        out.I32(ok ? 1 : 0);
        out.Str(saved);
        WriteMessage(pipe, ipc::Op::kEmojiFavorite, 0, out.data());
        break;
      }
      case ipc::Op::kToggleProgrammerMode: {
        out.I32(ToggleOwnerProgrammerMode() ? 1 : 0);
        WriteMessage(pipe, ipc::Op::kToggleProgrammerMode, 0, out.data());
        break;
      }
      case ipc::Op::kProfileBusy: {
        // PLAN-005: the manager must not stop the owner while any host is
        // mid-composition; it reports busy and the user retries.
        int busy = 0;
        {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          for (uint64_t session : g_live_sessions) {
            RimeEngine::Snapshot snapshot;
            if (g_engine.GetContext(static_cast<uintptr_t>(session), &snapshot) &&
                snapshot.is_composing) {
              busy = 1;
              break;
            }
          }
        }
        out.I32(busy);
        WriteMessage(pipe, ipc::Op::kProfileBusy, 0, out.data());
        break;
      }
      case ipc::Op::kShutdown: {
        out.I32(1);
        WriteMessage(pipe, ipc::Op::kShutdown, 0, out.data());
        // Finalize librime (which flushes the user dictionary) before the
        // process leaves, then exit without waiting for the accept loop.
        g_stop.store(true);
        {
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          g_neural_jobs.Shutdown();
          g_engine.Shutdown();
        }
        std::fflush(stdout);
        std::fflush(stderr);
        ExitProcess(0);
      }
      case ipc::Op::kBye: {
        close_connection();
        return;
      }
      default:
        break;
    }
  }
  close_connection();
}

std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                    static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &out[0], n);
  return out;
}

bool ParseArgs(int argc, char** argv, Options* options, std::string* error) {
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto value = [&](std::string* out) {
      if (i + 1 >= argc) {
        *error = arg + " needs a value";
        return false;
      }
      *out = argv[++i];
      return true;
    };
    std::string text;
    if (arg == "--serve") {
      options->serve = true;
    } else if (arg == "--help" || arg == "-h") {
      options->help = true;
    } else if (arg == "--pipe") {
      if (!value(&text)) return false;
      options->pipe_name = Utf8ToWide(text);
    } else if (arg == "--resources-dir") {
      if (!value(&options->resources_dir)) return false;
    } else if (arg == "--user-data-dir") {
      if (!value(&options->user_data_dir)) return false;
    } else if (arg == "--instance") {
      if (!value(&options->instance)) return false;
    } else if (arg == "--idle-exit-ms") {
      if (!value(&text)) return false;
      options->idle_exit_ms = std::atoi(text.c_str());
    } else if (arg == "--reading") {
      if (!value(&options->reading_text)) return false;
    } else if (arg == "--personal-add") {
      if (!value(&options->personal_add_text)) return false;
    } else if (arg == "--code") {
      if (!value(&options->personal_code)) return false;
    } else if (arg == "--personal-delete") {
      if (!value(&options->personal_delete_text)) return false;
    } else if (arg == "--personal-list") {
      options->personal_list = true;
    } else if (arg == "--personal-recall") {
      if (!value(&options->personal_recall_text)) return false;
    } else if (arg == "--profile-backup") {
      if (!value(&options->profile_backup_file)) return false;
    } else if (arg == "--profile-preview") {
      if (!value(&options->profile_preview_file)) return false;
    } else if (arg == "--profile-restore") {
      if (!value(&options->profile_restore_file)) return false;
    } else if (arg == "--profile-confirm") {
      if (!value(&options->profile_confirm)) return false;
    } else if (arg == "--profile-snapshot") {
      if (!value(&options->profile_snapshot)) return false;
    } else if (arg == "--profile-owner-backup") {
      if (!value(&options->profile_owner_backup)) return false;
    } else if (arg == "--profile-owner-restore") {
      if (!value(&options->profile_owner_restore)) return false;
    } else if (arg == "--batch") {
      if (!value(&options->batch_file)) return false;
    } else if (arg == "--settings-get") {
      options->settings_get = true;
    } else if (arg == "--settings-set") {
      if (!value(&options->settings_set)) return false;
    } else if (arg == "--open-ui") {
      if (!value(&options->open_ui)) return false;
    } else if (arg == "--reading-source") {
      options->show_reading_source = true;
    } else if (arg == "--shared-data-dir") {
      if (!value(&options->shared_data_dir)) return false;
    } else if (arg == "--type") {
      if (!value(&options->type_keys)) return false;
    } else if (arg == "--commit-first") {
      options->commit_first = true;
    } else if (arg == "--select-index") {
      if (!value(&text)) return false;
      options->select_index = std::atoi(text.c_str());
    } else if (arg == "--select-text") {
      if (!value(&options->select_text)) return false;
    } else if (arg == "--type-hold") {
      if (!value(&text)) return false;
      options->type_hold_ms = std::atoi(text.c_str());
    } else {
      *error = "unknown argument: " + arg;
      return false;
    }
  }
  return true;
}

// Prints one machine-readable line the harness and the installer can gate on.
void PrintStatus(bool ready, long long deploy_ms, const std::string& error) {
  std::printf("{\"engine\":\"%s\",\"ready\":%s,\"deploy_ms\":%lld,"
              "\"schema\":\"%s\",\"resources_version\":\"%s\","
              "\"resources_dir\":\"%s\",\"user_data_dir\":\"%s\","
              "\"dll\":\"%s\",\"error\":\"%s\"}\n",
              kEngineVersion, ready ? "true" : "false", deploy_ms,
              g_engine.schema().c_str(), g_engine.deployment_version().c_str(),
              g_engine.resources_dir().c_str(), g_engine.user_data_dir().c_str(),
              g_engine.dll_path().c_str(), error.c_str());
  std::fflush(stdout);
}

// Settings/reading-source operations that never touch librime.
int RunFileOperations(const Options& options) {
  if (options.show_reading_source) {
    std::string shared = options.shared_data_dir;
    if (shared.empty()) shared = ResolveSharedDataDirForReading(g_module_dir);
    std::string error;
    if (!g_readings.Load(shared, &error)) {
      std::printf("{\"ok\":false,\"error\":\"%s\"}\n", error.c_str());
      return 1;
    }
    std::printf("{\"ok\":true,\"source\":\"%s\",\"sha256_prefix\":\"%s\","
                "\"bytes\":%llu}\n",
                JsonEscape(g_readings.path()).c_str(), g_readings.sha256_prefix().c_str(),
                static_cast<unsigned long long>(g_readings.bytes()));
    return 0;
  }
  return -1;  // no file-only operation requested
}

// "traditional=1,full_width=0,ascii_punct=1,programmer_mode=0": the keys the
// line names are replaced, the others keep the current value.
void ParseSettingsSpec(const std::string& spec, autoime::UserSettings* settings) {
  size_t pos = 0;
  while (pos <= spec.size()) {
    const size_t comma = spec.find(',', pos);
    const std::string pair =
        spec.substr(pos, comma == std::string::npos ? std::string::npos
                                                    : comma - pos);
    const size_t eq = pair.find('=');
    if (eq != std::string::npos) {
      const std::string key = pair.substr(0, eq);
      const bool value = pair.substr(eq + 1) == "1";
      if (key == "traditional") settings->traditional = value;
      else if (key == "full_width") settings->full_width = value;
      else if (key == "ascii_punct") settings->ascii_punct = value;
      else if (key == "programmer_mode") settings->programmer_mode = value;
      else if (key == "programming_vocabulary_learning")
        settings->programming_vocabulary_learning = value;
    }
    if (comma == std::string::npos) break;
    pos = comma + 1;
  }
}

void PrintSettings(const char* via, const autoime::UserSettings& s) {
  std::printf("{\"ok\":true,\"via\":\"%s\",\"path\":\"%s\",\"traditional\":%d,"
              "\"full_width\":%d,\"ascii_punct\":%d,\"programmer_mode\":%d,"
              "\"programming_vocabulary_learning\":%d,\"generation\":%u}\n",
              via, JsonEscape(autoime::DefaultSettingsPath()).c_str(),
              s.traditional ? 1 : 0, s.full_width ? 1 : 0, s.ascii_punct ? 1 : 0,
              s.programmer_mode ? 1 : 0,
              s.programming_vocabulary_learning ? 1 : 0, s.generation);
  std::fflush(stdout);
}

// PLAN-004 repair F2: `--settings-get` / `--settings-set` go through whoever
// serves the profile. A running owner is the single writer (its live sessions
// pick the values up at once and the generation stays monotonic); without one
// this process holds the profile mutex and writes the file itself.
extern autoime::EngineClient* g_owner_client;  // defined below ClaimProfile
int RunSettingsOp(const Options& options) {
  const char* via = g_owner_client ? "owner" : "local";
  autoime::UserSettings current;
  if (g_owner_client) {
    autoime::EngineClient::SettingsSnapshot snapshot;
    std::string error;
    if (!g_owner_client->SettingsGet(&snapshot, &error)) {
      std::printf("{\"ok\":false,\"via\":\"owner\",\"error\":\"%s\"}\n",
                  JsonEscape(error).c_str());
      return 1;
    }
    current.traditional = snapshot.traditional;
    current.full_width = snapshot.full_width;
    current.ascii_punct = snapshot.ascii_punct;
    current.programmer_mode = snapshot.programmer_mode;
    current.programming_vocabulary_learning =
        snapshot.programming_vocabulary_learning;
    current.generation = snapshot.generation;
  } else {
    std::string error;
    if (!autoime::LoadUserSettings(&current, &error)) {
      std::printf("{\"ok\":false,\"error\":\"%s\"}\n", JsonEscape(error).c_str());
      return 1;
    }
  }
  if (options.settings_get) {
    PrintSettings(via, current);
    return 0;
  }
  ParseSettingsSpec(options.settings_set, &current);
  std::string detail;
  bool ok = false;
  if (g_owner_client) {
    autoime::EngineClient::SettingsSnapshot next;
    next.traditional = current.traditional;
    next.full_width = current.full_width;
    next.ascii_punct = current.ascii_punct;
    next.programmer_mode = current.programmer_mode;
    next.programming_vocabulary_learning =
        current.programming_vocabulary_learning;
    std::string error;
    uint32_t generation = current.generation;
    ok = g_owner_client->SettingsSet(next, &detail, &generation, &error);
    if (!ok && detail.empty()) detail = error;
    if (ok) current.generation = generation;
  } else {
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    ok = ApplyAndSaveSettings(current, &detail);
    if (ok) current = g_settings;
  }
  if (!ok) {
    std::printf("{\"ok\":false,\"via\":\"%s\",\"error\":\"%s\"}\n", via,
                JsonEscape(detail).c_str());
    return 1;
  }
  PrintSettings(via, current);
  return 0;
}

// True when an operation needs librime (sessions, a redeploy).
bool NeedsEngine(const Options& options) {
  return !options.reading_text.empty() || !options.type_keys.empty() ||
         !options.personal_add_text.empty() ||
         !options.personal_delete_text.empty() || !options.open_ui.empty();
}

// Prints the personal table as one JSON line. Reading the file needs neither
// librime nor the engine owner (the writer replaces it atomically), so the
// list stays a file-only operation; a load error is reported, never shown as
// an empty table (P003-F12).
int PrintPersonalList(const std::string& user_dir) {
  autoime::PersonalLexicon lexicon;
  std::string error;
  if (!lexicon.Load(user_dir, &error)) {
    std::printf("{\"ok\":false,\"error\":\"%s\"}\n", JsonEscape(error).c_str());
    return 1;
  }
  std::printf("{\"ok\":true,\"via\":\"local\",\"path\":\"%s\",\"count\":%zu,"
              "\"entries\":[",
              JsonEscape(lexicon.path()).c_str(), lexicon.entries().size());
  for (size_t i = 0; i < lexicon.entries().size(); ++i) {
    std::printf("%s{\"text\":\"%s\",\"reading\":\"%s\"}", i ? "," : "",
                JsonEscape(lexicon.entries()[i].text).c_str(),
                JsonEscape(lexicon.entries()[i].reading).c_str());
  }
  std::printf("]}\n");
  return 0;
}

bool IsHeadlessOperation(const Options& options) {
  return !options.reading_text.empty() || options.show_reading_source ||
         !options.personal_add_text.empty() ||
         !options.personal_delete_text.empty() || options.personal_list ||
         !options.personal_recall_text.empty() ||
         !options.batch_file.empty() ||
         options.settings_get || !options.settings_set.empty() ||
         !options.open_ui.empty() || !options.type_keys.empty() ||
         !options.profile_backup_file.empty() ||
         !options.profile_preview_file.empty() ||
         !options.profile_restore_file.empty() ||
         !options.profile_owner_backup.empty() ||
         !options.profile_owner_restore.empty();
}

// P003-F3: who owns a user data dir. The owner (`--serve`) and every headless
// operation derive the same per-profile instance from the directory, so a
// headless tool either holds that mutex itself (it is the single writer for
// the life of the process) or finds it held (an owner is serving and the
// operation is forwarded over IPC instead of writing behind its back).
struct ProfileOwnership {
  HANDLE mutex = nullptr;       // held for the process life when acquired
  bool owner_serving = false;   // the per-profile mutex is held elsewhere
  bool known = false;           // the mutex could be created and tried
  std::string instance;         // per-profile instance of this dir
};

ProfileOwnership ClaimProfile(const std::string& user_dir) {
  ProfileOwnership result;
  std::wstring mutex_name;
  if (!autoime::ProfileInstanceForUserDir(user_dir, &result.instance, nullptr) ||
      !autoime::UserMutexName(result.instance, &mutex_name, nullptr)) {
    return result;
  }
  HANDLE mutex = CreateMutexW(nullptr, FALSE, mutex_name.c_str());
  if (!mutex) return result;
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    // Somebody holds a handle to the per-profile mutex. The owner takes no
    // ownership of it (it only tests for its existence), so "exists" - not
    // "owned" - is the signal that the profile is being served.
    CloseHandle(mutex);
    result.owner_serving = true;
    result.known = true;
    return result;
  }
  // Created here: own it for the life of this process, so a second tool for
  // the same profile and a later `--serve` both see it.
  const DWORD wait = WaitForSingleObject(mutex, 0);
  if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
    result.mutex = mutex;
    result.known = true;
    return result;
  }
  CloseHandle(mutex);
  return result;
}

// ---------------------------------------------------------------------------
// PLAN-005 profile backup / preview / restore
// ---------------------------------------------------------------------------

autoime::ProfilePaths ProfilePathsFor(const std::string& user_dir) {
  autoime::ProfilePaths paths;
  paths.user_dir = user_dir;
  paths.settings_file = autoime::DefaultSettingsPath();
  return paths;
}

void PrintProfileSummary(const char* operation, const std::string& file,
                         const autoime::ProfileSummary& summary,
                         const std::string& snapshot, bool rolled_back,
                         const std::string& detail) {
  std::printf("{\"ok\":%s,\"operation\":\"%s\",\"file\":\"%s\","
              "\"digest\":\"%s\",\"confirm\":\"%s\",\"format\":\"%s\",\"version\":%u,"
              "\"created\":\"%s\",\"source_engine\":\"%s\","
              "\"source_schema\":\"%s\",\"total_files\":%u,"
              "\"total_bytes\":%llu,\"snapshot\":\"%s\","
              "\"rolled_back\":%s,\"layers\":[",
              detail.empty() ? "true" : "false", operation,
              JsonEscape(file).c_str(), summary.digest.c_str(),
              JsonEscape(summary.confirm).c_str(), summary.format.c_str(),
              summary.version,
              JsonEscape(summary.created_at).c_str(),
              JsonEscape(summary.source_engine).c_str(),
              JsonEscape(summary.source_schema).c_str(), summary.total_files,
              static_cast<unsigned long long>(summary.total_bytes),
              JsonEscape(snapshot).c_str(), rolled_back ? "true" : "false");
  for (size_t i = 0; i < summary.layers.size(); ++i) {
    const autoime::ProfileLayerInfo& layer = summary.layers[i];
    std::printf("%s{\"name\":\"%s\",\"present\":%s,\"files\":%u,"
                "\"bytes\":%llu,\"records\":%u,\"sha256\":\"%s\"}",
                i ? "," : "", layer.name.c_str(),
                layer.present ? "true" : "false", layer.files,
                static_cast<unsigned long long>(layer.bytes), layer.records,
                layer.sha256.c_str());
  }
  std::printf("],\"error\":\"%s\"}\n", JsonEscape(detail).c_str());
  std::fflush(stdout);
}

int RunProfilePreview(const std::string& file, const std::string& user_dir) {
  if (!ExistsFile(file)) {
    std::printf("{\"ok\":false,\"operation\":\"preview\",\"error\":"
                "\"backup file not found\"}\n");
    return 4;
  }
  autoime::ProfileSummary summary;
  std::string detail;
  if (!autoime::ReadProfileBackup(file, "", &summary, &detail)) {
    std::printf("{\"ok\":false,\"operation\":\"preview\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 3;
  }
  if (!user_dir.empty()) {
    std::string state_digest;
    if (!autoime::ProfileStateDigest(ProfilePathsFor(user_dir), &state_digest,
                                     &detail)) {
      std::printf("{\"ok\":false,\"operation\":\"preview\",\"error\":\"%s\"}\n",
                  JsonEscape(detail).c_str());
      return 4;
    }
    summary.confirm = autoime::ProfileConfirmToken(summary.digest, user_dir,
                                                   state_digest);
  }
  PrintProfileSummary("preview", file, summary, "", false, "");
  return 0;
}

struct ProfileWriteLock {
  HANDLE mutex = nullptr;
  ~ProfileWriteLock() {
    if (mutex) CloseHandle(mutex);
  }
};

// Stops a serving owner (its sessions are invalidated) and then takes the
// per-profile mutex, so the restore/export sees no live dictionary writer.
bool AcquireProfileForWrite(const std::string& user_dir,
                            const ProfileOwnership& already,
                            ProfileWriteLock* lock, std::string* detail) {
  if (already.mutex) {
    lock->mutex = already.mutex;  // the caller's claim is the same handle
    return true;
  }
  ProfileOwnership ownership = ClaimProfile(user_dir);
  if (ownership.mutex) {
    lock->mutex = ownership.mutex;
    return true;
  }
  if (!ownership.known) {
    *detail = "cannot create the per-profile mutex";
    return false;
  }
  if (!ownership.owner_serving) {
    *detail = "the profile is busy";
    return false;
  }
  std::string instance;
  std::wstring pipe_name;
  std::string error;
  if (!autoime::ProfileInstanceForUserDir(user_dir, &instance, &error) ||
      !autoime::UserPipeName(instance, &pipe_name, &error)) {
    *detail = error.empty() ? "cannot resolve the owner pipe" : error;
    return false;
  }
  autoime::EngineClient client;
  if (!client.Connect(&error, 2000, pipe_name) || !client.Hello(&error) ||
      !SameProfilePath(client.user_data_dir(), user_dir)) {
    *detail = "the serving owner is unreachable";
    return false;
  }
  bool busy = false;
  if (!client.ProfileBusy(&busy, &error)) {
    *detail = "cannot ask the owner whether a composition is active";
    return false;
  }
  if (busy) {
    *detail = "the profile has an active composition; retry after it ends";
    return false;
  }
  if (!client.Shutdown(&error)) {
    *detail = "the serving owner did not accept shutdown";
    return false;
  }
  for (int attempt = 0; attempt < 100; ++attempt) {
    Sleep(100);
    ProfileOwnership retry = ClaimProfile(user_dir);
    if (retry.mutex) {
      lock->mutex = retry.mutex;
      return true;
    }
  }
  *detail = "the serving owner did not release the profile";
  return false;
}

int RunProfileBackup(const Options& options, const ProfileOwnership& already) {
  ProfileWriteLock lock;
  std::string detail;
  if (!AcquireProfileForWrite(options.user_data_dir, already, &lock, &detail)) {
    std::printf("{\"ok\":false,\"operation\":\"backup\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 7;
  }
  const autoime::ProfilePaths paths = ProfilePathsFor(options.user_data_dir);
  if (autoime::ProfilePathWithin(options.user_data_dir,
                                 options.profile_backup_file)) {
    std::printf("{\"ok\":false,\"operation\":\"backup\",\"error\":"
                "\"backup file must be outside the profile\"}\n");
    return 4;
  }
  if (!autoime::RecoverProfileJournal(options.user_data_dir, paths, &detail) ||
      deployment::RecoverPendingPhrase(paths.user_dir, &detail) ==
          deployment::PhraseRecovery::kBlocked) {
    std::printf("{\"ok\":false,\"operation\":\"backup\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 6;
  }
  autoime::ProfileSummary summary;
  if (!autoime::WriteProfileBackup(paths, options.profile_backup_file, &summary,
                                   &detail)) {
    std::printf("{\"ok\":false,\"operation\":\"backup\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 4;
  }
  PrintProfileSummary("backup", options.profile_backup_file, summary, "", false,
                      "");
  return 0;
}

bool ProfileTestFlag(const wchar_t* name) {
  wchar_t value[4] = {};
  return GetEnvironmentVariableW(name, value, 4) == 1 && value[0] == L'1';
}

bool ValidateRestoredProfile(RimeEngine* engine, const std::string& user_dir,
                             const std::string& settings_file,
                             bool settings_present, std::string* detail) {
  if (settings_present) {
    autoime::UserSettings settings;
    std::string error;
    if (!autoime::LoadUserSettings(settings_file, &settings, &error)) {
      *detail = "restored settings are invalid: " + error;
      return false;
    }
  }
  std::vector<autoime::ProfileProbe> probes;
  if (!autoime::CollectProfileProbes(user_dir, &probes, detail)) return false;
  autoime::RecallProbe probe(*engine);
  if (!probe.ok()) {
    *detail = "recall probe session unavailable";
    return false;
  }
  for (const autoime::ProfileProbe& item : probes) {
    if (probe.Rank(item.code, Utf8ToWide(item.text)) == 0) {
      const char* kind = item.kind == autoime::ProfileProbe::kPhrase
                             ? "phrase"
                             : (item.kind == autoime::ProfileProbe::kTerm
                                    ? "term"
                                    : "personal");
      *detail = std::string("restored ") + kind + " was not recalled";
      return false;
    }
  }
  return true;
}

bool StartValidationEngine(const Options& options, const std::string& user_dir,
                           std::unique_ptr<RimeEngine>* engine,
                           std::string* detail) {
  auto instance = std::make_unique<RimeEngine>();
  instance->SetModuleDir(g_module_dir);
  instance->SetPaths(options.resources_dir, user_dir);
  std::string error;
  if (!instance->EnsureReady(&error)) {
    *detail = error.empty() ? "engine not ready" : error;
    return false;
  }
  if (instance->fallback() || instance->disabled() || !instance->ready()) {
    *detail = "engine is not in the primary ready state";
    instance->Shutdown();
    return false;
  }
  *engine = std::move(instance);
  return true;
}

int RunProfileRestore(const Options& options,
                      const ProfileOwnership& already) {
  const std::string file = options.profile_restore_file;
  if (!ExistsFile(file)) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":"
                "\"backup file not found\"}\n");
    return 4;
  }
  autoime::ProfileSummary summary;
  std::string detail;
  if (!autoime::ReadProfileBackup(file, "", &summary, &detail)) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 3;
  }
  ProfileWriteLock lock;
  if (!AcquireProfileForWrite(options.user_data_dir, already, &lock, &detail)) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 7;
  }
  const autoime::ProfilePaths paths = ProfilePathsFor(options.user_data_dir);
  if (autoime::ProfilePathWithin(options.user_data_dir, file)) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":"
                "\"backup file must be outside the profile\"}\n");
    return 4;
  }
  if (!autoime::RecoverProfileJournal(options.user_data_dir, paths, &detail) ||
      deployment::RecoverPendingPhrase(paths.user_dir, &detail) ==
          deployment::PhraseRecovery::kBlocked) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 6;
  }
  const bool has_data = autoime::ProfileHasData(paths);
  const std::string archive_digest = summary.digest;
  std::string state_digest;
  if (!autoime::ProfileStateDigest(paths, &state_digest, &detail)) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 4;
  }
  const std::string expected =
      autoime::ProfileConfirmToken(archive_digest, options.user_data_dir,
                                   state_digest);
  if ((has_data || !options.profile_confirm.empty()) &&
      options.profile_confirm != expected) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"digest\":\"%s\","
                "\"error\":\"confirmation does not match this backup and target\"}\n",
                archive_digest.c_str());
    return 5;
  }
  std::string snapshot = options.profile_snapshot;
  if (snapshot.empty()) snapshot = autoime::DefaultProfileSnapshotPath(
      options.user_data_dir);
  if (autoime::ProfilePathWithin(options.user_data_dir, snapshot)) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":"
                "\"snapshot file must be outside the profile\"}\n");
    return 4;
  }
  autoime::ProfileSummary snapshot_summary;
  if (has_data &&
      !autoime::SnapshotProfileBeforeRestore(paths, snapshot, &snapshot_summary,
                                             &detail)) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 4;
  }
  const std::string staging = options.user_data_dir + ".restore-staging-" +
                              std::to_string(GetCurrentProcessId()) + "-" +
                              std::to_string(GetTickCount64());
  deployment::RemoveTree(staging);
  if (!autoime::ReadProfileBackup(file, staging, &summary, &detail)) {
    deployment::RemoveTree(staging);
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 4;
  }
  if (summary.digest != archive_digest) {
    deployment::RemoveTree(staging);
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":"
                "\"backup changed between confirmation and extraction\"}\n");
    return 5;
  }
  if (ProfileTestFlag(L"AUTOIME_PROFILE_TEST_FAIL_STAGE")) {
    deployment::RemoveTree(staging);
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"rolled_back\":false,"
                "\"error\":\"injected staging validation failure\"}\n");
    return 6;
  }
  bool present = false;
  std::string settings_bytes;
  if (!autoime::ReadRestoredSettings(staging, &present, &settings_bytes,
                                     &detail)) {
    deployment::RemoveTree(staging);
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 4;
  }
  std::unique_ptr<RimeEngine> validation;
  if (!StartValidationEngine(options, staging, &validation, &detail)) {
    deployment::RemoveTree(staging);
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 6;
  }
  const std::string staging_settings = staging + "\\settings.ini";
  const bool validated = ValidateRestoredProfile(
      validation.get(), staging, staging_settings, present, &detail);
  validation->Shutdown();
  if (!validated) {
    deployment::RemoveTree(staging);
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"error\":\"%s\"}\n",
                JsonEscape(detail).c_str());
    return 6;
  }
  bool rolled_back = false;
  if (!autoime::PublishProfileRestore(options.user_data_dir, staging, paths,
                                     snapshot, &rolled_back, &detail)) {
    deployment::RemoveTree(staging);
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"snapshot\":\"%s\","
                "\"rolled_back\":%s,\"error\":\"%s\"}\n",
                JsonEscape(snapshot).c_str(), rolled_back ? "true" : "false",
                JsonEscape(detail).c_str());
    return 6;
  }
  std::unique_ptr<RimeEngine> published;
  bool post_ok = !ProfileTestFlag(L"AUTOIME_PROFILE_TEST_FAIL_VERIFY");
  if (!post_ok) detail = "injected post-publish verification failure";
  if (post_ok) {
    post_ok = StartValidationEngine(options, options.user_data_dir, &published,
                                    &detail) &&
              ValidateRestoredProfile(published.get(), options.user_data_dir,
                                      paths.settings_file, true, &detail);
  }
  if (published) published->Shutdown();
  if (!post_ok) {
    const bool restored = autoime::RollbackProfileRestore(
        options.user_data_dir, paths, &detail);
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"snapshot\":\"%s\","
                "\"rolled_back\":%s,\"error\":\"%s\"}\n",
                JsonEscape(snapshot).c_str(), restored ? "true" : "false",
                JsonEscape(detail).c_str());
    return 6;
  }
  if (!autoime::CommitProfileRestore(options.user_data_dir, &detail)) {
    std::printf("{\"ok\":false,\"operation\":\"restore\",\"snapshot\":\"%s\","
                "\"rolled_back\":false,\"error\":\"%s\"}\n",
                JsonEscape(snapshot).c_str(), JsonEscape(detail).c_str());
    return 6;
  }
  PrintProfileSummary("restore", file, summary, has_data ? snapshot : "", false,
                      "");
  return 0;
}

// The settings window runs inside the owner. These callbacks stop librime
// (releasing LevelDB), do the file work, and bring the owner back on the new
// profile. Every live session is invalidated, as after a redeploy.
bool RestartOwnerEngine(std::string* detail) {
  std::string error;
  const bool restarted = g_engine.Redeploy(&error);
  SyncSessionEpoch();
  if (!restarted) {
    if (detail) *detail = error.empty() ? "engine restart failed" : error;
    return false;
  }
  if (!g_engine.ready() || g_engine.fallback() || g_engine.disabled()) {
    if (detail) *detail = "engine is not in the primary ready state";
    return false;
  }
  return true;
}

bool OwnerHasComposition() {
  for (uint64_t session : g_live_sessions) {
    RimeEngine::Snapshot snapshot;
    if (g_engine.GetContext(static_cast<uintptr_t>(session), &snapshot) &&
        snapshot.is_composing)
      return true;
  }
  return false;
}

void StopOwnerPhraseEngine() {
  g_engine.Shutdown();
  SyncSessionEpoch();
}

deployment::PhraseResult ApplyOwnerPhrases(const std::string& request_path,
                                           const std::string& profile) {
  deployment::PhraseResult result;
  deployment::PhraseRequest request;
  if (!deployment::ReadPhraseRequest(request_path, &request, &result.detail)) {
    result.code = 4;
    return result;
  }
  std::lock_guard<std::mutex> lock(g_engine_mutex);
  if (!SameProfilePath(g_engine.user_data_dir(),
                       profile.empty() ? request.user_dir : profile)) {
    result.code = 4;
    result.detail = "owner serves a different user data directory";
    return result;
  }
  if (autoime::ProfileRestorePending(g_engine.user_data_dir())) {
    result.code = 7;
    result.busy = true;
    result.detail = "profile restore recovery is pending";
    return result;
  }
  if (OwnerHasComposition()) {
    result.code = 7;
    result.busy = true;
    result.detail = "finish the active input composition and retry";
    return result;
  }
  request.user_dir = g_engine.user_data_dir();
  // This thread owns the deployment mutex across both publication and the
  // reload. The new session below uses the engine that serves real hosts.
  return deployment::ApplyPhraseFile(
      request,
      [&](std::string* error) {
        return RestartOwnerEngine(error) &&
               (request.verify_file.empty() ||
                g_engine.VerifyPhrases(
                    request.verify_file, error,
                    request.dictionary == deployment::DictionarySource::kTerms));
      },
      {StopOwnerPhraseEngine, RestartOwnerEngine});
}

bool OwnerProfileBackup(const std::string& file, std::string* detail) {
  std::lock_guard<std::mutex> lock(g_engine_mutex);
  if (OwnerHasComposition()) {
    if (detail) *detail = "有正在编辑的组合，请在组合结束后重试";
    return false;
  }
  const autoime::ProfilePaths paths = ProfilePathsFor(g_engine.user_data_dir());
  if (autoime::ProfilePathWithin(paths.user_dir, file)) {
    if (detail) *detail = "备份文件必须位于档案目录之外";
    return false;
  }
  g_engine.Shutdown();
  if (!autoime::RecoverProfileJournal(paths.user_dir, paths, detail) ||
      deployment::RecoverPendingPhrase(paths.user_dir, detail) ==
          deployment::PhraseRecovery::kBlocked) {
    RestartOwnerEngine(nullptr);
    return false;
  }
  RefreshVocabularyAfterProfileChangeLocked();
  autoime::ProfileSummary summary;
  const bool backed_up =
      autoime::WriteProfileBackup(paths, file, &summary, detail);
  std::string restart_error;
  const bool restarted = RestartOwnerEngine(&restart_error);
  if (!restarted) {
    if (detail) *detail = restart_error;
    return false;
  }
  return backed_up;
}

bool OwnerProfileRestore(const std::string& file, const std::string& confirm,
                         std::string* snapshot, bool* rolled_back,
                         std::string* detail) {
  if (rolled_back) *rolled_back = false;
  std::lock_guard<std::mutex> lock(g_engine_mutex);
  if (OwnerHasComposition()) {
    if (detail) *detail = "有正在编辑的组合，请在组合结束后重试";
    return false;
  }
  const autoime::ProfilePaths paths = ProfilePathsFor(g_engine.user_data_dir());
  if (autoime::ProfilePathWithin(paths.user_dir, file)) {
    if (detail) *detail = "备份文件必须位于档案目录之外";
    return false;
  }
  autoime::ProfileSummary summary;
  if (!autoime::ReadProfileBackup(file, "", &summary, detail)) return false;
  const std::string archive_digest = summary.digest;
  std::string chosen_snapshot =
      snapshot && !snapshot->empty()
          ? *snapshot
          : autoime::DefaultProfileSnapshotPath(paths.user_dir);
  if (autoime::ProfilePathWithin(paths.user_dir, chosen_snapshot)) {
    if (detail) *detail = "旧档快照必须位于档案目录之外";
    return false;
  }
  // Stop librime before touching the directory it has open.
  g_engine.Shutdown();
  if (!autoime::RecoverProfileJournal(paths.user_dir, paths, detail) ||
      deployment::RecoverPendingPhrase(paths.user_dir, detail) ==
          deployment::PhraseRecovery::kBlocked) {
    RestartOwnerEngine(nullptr);
    return false;
  }
  RefreshVocabularyAfterProfileChangeLocked();
  // Bind to the state after any interrupted restore has been settled.
  const bool had_data = autoime::ProfileHasData(paths);
  std::string state_digest;
  if (!autoime::ProfileStateDigest(paths, &state_digest, detail)) {
    RestartOwnerEngine(nullptr);
    return false;
  }
  const std::string expected = autoime::ProfileConfirmToken(
      archive_digest, paths.user_dir, state_digest);
  if ((had_data || !confirm.empty()) && confirm != expected) {
    if (detail) *detail = "确认摘要与当前备份或目标档案不一致";
    RestartOwnerEngine(nullptr);
    return false;
  }
  autoime::ProfileSummary snapshot_summary;
  if (had_data &&
      !autoime::SnapshotProfileBeforeRestore(paths, chosen_snapshot,
                                             &snapshot_summary, detail)) {
    RestartOwnerEngine(nullptr);
    return false;
  }
  const std::string staging = paths.user_dir + ".restore-staging-" +
                              std::to_string(GetCurrentProcessId()) + "-" +
                              std::to_string(GetTickCount64());
  deployment::RemoveTree(staging);
  if (!autoime::ReadProfileBackup(file, staging, &summary, detail)) {
    deployment::RemoveTree(staging);
    RestartOwnerEngine(nullptr);
    return false;
  }
  if (summary.digest != archive_digest) {
    deployment::RemoveTree(staging);
    RestartOwnerEngine(nullptr);
    if (detail) *detail = "备份在确认后发生变化";
    return false;
  }
  bool present = false;
  std::string settings_bytes;
  bool validated = autoime::ReadRestoredSettings(staging, &present,
                                                 &settings_bytes, detail);
  if (validated) {
    RimeEngine candidate;
    candidate.SetModuleDir(g_module_dir);
    candidate.SetPaths(g_engine.resources_dir(), staging);
    std::string error;
    validated = candidate.EnsureReady(&error) && !candidate.fallback() &&
                !candidate.disabled() && candidate.ready();
    if (!validated) {
      if (detail) *detail = error.empty() ? "暂存档案无法加载" : error;
    } else {
      validated = ValidateRestoredProfile(
          &candidate, staging, staging + "\\settings.ini", present, detail);
    }
    candidate.Shutdown();
  }
  if (!validated) {
    deployment::RemoveTree(staging);
    RestartOwnerEngine(nullptr);
    return false;
  }
  bool published_rollback = false;
  if (!autoime::PublishProfileRestore(paths.user_dir, staging, paths,
                                     chosen_snapshot, &published_rollback,
                                     detail)) {
    deployment::RemoveTree(staging);
    if (rolled_back) *rolled_back = published_rollback;
    RestartOwnerEngine(nullptr);
    return false;
  }
  std::string restart_error;
  bool post_ok = !ProfileTestFlag(L"AUTOIME_PROFILE_TEST_FAIL_VERIFY") &&
                 RestartOwnerEngine(&restart_error) &&
                 ValidateRestoredProfile(&g_engine, paths.user_dir,
                                         paths.settings_file, true, detail);
  if (ProfileTestFlag(L"AUTOIME_PROFILE_TEST_FAIL_VERIFY"))
    restart_error = "injected post-publish verification failure";
  if (!post_ok) {
    if (detail && detail->empty()) *detail = restart_error;
    g_engine.Shutdown();
    const bool restored = autoime::RollbackProfileRestore(paths.user_dir, paths,
                                                          detail);
    if (rolled_back) *rolled_back = restored;
    RestartOwnerEngine(nullptr);
    return false;
  }
  if (!autoime::CommitProfileRestore(paths.user_dir, detail)) {
    RestartOwnerEngine(nullptr);
    return false;
  }
  RefreshVocabularyAfterProfileChangeLocked();
  if (snapshot) *snapshot = autoime::ProfileHasData(paths) ? chosen_snapshot : "";
  return true;
}

autoime::EngineClient* g_owner_client = nullptr;  // set in forwarded mode

// One save/delete in the mode this process runs: in-process under the profile
// mutex, or through the owner's kPersonalAdd/kPersonalDelete.
bool HeadlessPersonalAdd(const std::string& text, const std::string& reading,
                         bool* already, std::string* detail) {
  if (g_owner_client) {
    std::string error;
    const bool ok =
        g_owner_client->PersonalAdd(text, reading, already, detail, &error);
    if (!ok && detail && detail->empty()) *detail = error;
    return ok;
  }
  std::lock_guard<std::mutex> lock(g_engine_mutex);
  return autoime::PersonalAdd(g_engine, text, reading, already, detail);
}

bool HeadlessPersonalDelete(const std::string& text, const std::string& reading,
                            int* removed, std::string* detail) {
  if (g_owner_client) {
    std::string error;
    const bool ok =
        g_owner_client->PersonalDelete(text, reading, removed, detail, &error);
    if (!ok && detail && detail->empty()) *detail = error;
    return ok;
  }
  std::lock_guard<std::mutex> lock(g_engine_mutex);
  return autoime::PersonalDelete(g_engine, text, reading, removed, detail);
}

int RunHeadless(const Options& options, const std::string& pipe_name,
                const std::string& mutex_name);

// One operation of a headless run. `ownership` has been claimed for the
// process; in forwarded mode g_owner_client is set and g_engine is attached
// to the owner. The local engine starts lazily: only an operation that needs
// a session or a redeploy pays for it.
int RunHeadlessOp(const Options& options, const ProfileOwnership& ownership) {
  if (!options.profile_owner_backup.empty() ||
      !options.profile_owner_restore.empty()) {
    // This path starts librime in-process; it must never become a second
    // writer behind a serving owner.
    if (!ownership.mutex || ownership.owner_serving) {
      std::printf("{\"ok\":false,\"operation\":\"owner-profile\",\"busy\":true,"
                  "\"error\":\"profile is served by another owner\"}\n");
      return 7;
    }
    g_engine.SetModuleDir(g_module_dir);
    g_engine.SetPaths(options.resources_dir, options.user_data_dir);
    std::string error;
    if (!autoime::RecoverProfileJournal(options.user_data_dir,
                                        ProfilePathsFor(options.user_data_dir),
                                        &error) ||
        deployment::RecoverPendingPhrase(options.user_data_dir, &error) ==
            deployment::PhraseRecovery::kBlocked ||
        !g_engine.EnsureReady(&error)) {
      std::printf("{\"ok\":false,\"operation\":\"owner-profile\","
                  "\"error\":\"%s\"}\n", JsonEscape(error).c_str());
      return 4;
    }
    bool ok = false;
    bool rolled_back = false;
    std::string snapshot;
    std::string detail;
    if (!options.profile_owner_backup.empty()) {
      ok = OwnerProfileBackup(options.profile_owner_backup, &detail);
    } else {
      ok = OwnerProfileRestore(options.profile_owner_restore,
                               options.profile_confirm, &snapshot,
                               &rolled_back, &detail);
    }
    g_engine.Shutdown();
    autoime::ProfileSummary summary;
    const std::string file = !options.profile_owner_backup.empty()
                                 ? options.profile_owner_backup
                                 : options.profile_owner_restore;
    if (ok) autoime::ReadProfileBackup(file, "", &summary, nullptr);
    if (ok) {
      PrintProfileSummary(!options.profile_owner_backup.empty() ? "backup"
                                                                : "restore",
                          file, summary, snapshot, rolled_back, "");
      return 0;
    }
    std::printf("{\"ok\":false,\"operation\":\"owner-profile\","
                "\"rolled_back\":%s,\"error\":\"%s\"}\n",
                rolled_back ? "true" : "false", JsonEscape(detail).c_str());
    return 6;
  }
  if (!options.profile_backup_file.empty())
    return RunProfileBackup(options, ownership);
  if (!options.profile_restore_file.empty())
    return RunProfileRestore(options, ownership);
  if (options.personal_list && !NeedsEngine(options))
    return PrintPersonalList(options.user_data_dir);
  const int file_result = RunFileOperations(options);
  if (file_result >= 0) return file_result;

  g_engine.SetModuleDir(g_module_dir);
  g_engine.SetPaths(options.resources_dir, options.user_data_dir);
  std::string error;
  LoadSettingsFromDisk(&error);
  const char* via = "local";
  if (ownership.owner_serving) {
    // Forwarded mode: attach to the running owner; never start a second
    // engine on a directory somebody else is serving.
    auto client = std::make_unique<autoime::EngineClient>();
    std::wstring owner_pipe;
    if (autoime::UserPipeName(ownership.instance, &owner_pipe, &error) &&
        client->Connect(&error, 5000, owner_pipe) && client->Hello(&error)) {
      if (SameProfilePath(client->user_data_dir(), options.user_data_dir)) {
        g_owner_client = client.get();
        g_engine.AttachClient(std::move(client));
        via = "owner";
      } else {
        error = "共享引擎正在服务另一个用户数据目录";
      }
    }
    if (!g_owner_client) {
      std::printf("{\"ok\":false,\"via\":\"owner\",\"busy\":true,"
                  "\"error\":\"%s\"}\n",
                  JsonEscape("操作由运行中的共享引擎管理，暂时无法连接：" + error)
                      .c_str());
      return 8;
    }
  }
  // PLAN-004 repair F2: the settings read/write goes through the serving
  // owner when there is one, so nobody writes the file behind its back.
  if (options.settings_get || !options.settings_set.empty())
    return RunSettingsOp(options);
  // The reading source is a file; load it once. Without a running engine the
  // directory is resolved the way the engine itself resolves it (env, module
  // dir, registry), so a file-only operation never starts librime for it.
  std::string shared = options.shared_data_dir;
  if (shared.empty() && !ownership.owner_serving && g_engine.ready())
    shared = g_engine.shared_data_dir();
  if (shared.empty()) shared = ResolveSharedDataDirForReading(g_module_dir);
  std::string reading_error;
  g_readings.Load(shared, &reading_error);
  // Lazily starts the in-process engine (owner of this profile). No-op when
  // it is running or when the operations are forwarded.
  auto ensure_engine = [&](const char* what) {
    if (g_owner_client || g_engine.ready()) return true;
    std::string ready_error;
    if (!g_engine.EnsureReady(&ready_error)) {
      std::printf("{\"ok\":false,\"error\":\"engine not ready for %s: %s\"}\n",
                  what, JsonEscape(ready_error).c_str());
      return false;
    }
    if (!g_readings.loaded())
      g_readings.Load(g_engine.shared_data_dir(), &reading_error);
    return true;
  };

  if (!options.open_ui.empty()) {
    const autoime::UiKind kind = options.open_ui == "settings"
                                     ? autoime::UiKind::kSettings
                                     : autoime::UiKind::kQuickAdd;
    if (g_owner_client) {
      // The owner hosts the windows; ask it and report honestly.
      const bool opened = g_engine.OpenUi(static_cast<int>(kind));
      std::printf("{\"ok\":%s,\"via\":\"owner\",\"ui\":\"%s\"}\n",
                  opened ? "true" : "false", options.open_ui.c_str());
      return opened ? 0 : 5;
    }
    autoime::UiHost host;
    host.resolve = [](const std::string& text) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::ResolveReading(g_engine, g_readings, text);
    };
    host.add_personal = [](const std::string& text, const std::string& reading,
                           bool* already, std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::PersonalAdd(g_engine, text, reading, already, detail);
    };
    host.remove_personal = [](const std::string& text,
                              const std::string& reading, int* removed,
                              std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::PersonalDelete(g_engine, text, reading, removed, detail);
    };
    host.load_settings = [](autoime::UserSettings* out, std::string* detail) {
      return autoime::LoadUserSettings(out, detail);
    };
    host.save_settings = [](autoime::UserSettings* next, std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return ApplyAndSaveSettings(*next, detail);
    };
    {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      if (!g_vocabulary.loaded()) ReloadProgrammingVocabularyLocked();
      if (g_vocabulary.loaded())
        g_vocabulary.SetEnabled(g_settings.programming_vocabulary_learning);
    }
    BindSettingsHost(&host);
    host.version = kEngineVersion;
    host.reading_source = g_readings.path() + " " + g_readings.sha256_prefix();
    if (!ensure_engine("open-ui")) return 4;
    if (!autoime::StartUiThread(g_module_dir, host, [] {})) {
      std::printf("{\"ok\":false,\"error\":\"ui unavailable\"}\n");
      return 5;
    }
    if (!autoime::RequestUi(options.open_ui == "settings"
                                ? autoime::UiKind::kSettings
                                : autoime::UiKind::kQuickAdd)) {
      std::printf("{\"ok\":false,\"error\":\"ui unavailable\"}\n");
      return 5;
    }
    std::printf("{\"ok\":true,\"ui\":\"%s\"}\n", options.open_ui.c_str());
    std::fflush(stdout);
    // Keep the window alive until the process is closed.
    for (;;) Sleep(1000);
  }
  if (!options.reading_text.empty()) {
    if (!ensure_engine("reading")) return 4;
    autoime::ReadingResult result;
    {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      result = autoime::ResolveReading(g_engine, g_readings, options.reading_text);
    }
    if (!result.ok) {
      std::printf("{\"ok\":false,\"text\":\"%s\",\"error\":\"%s\"}\n",
                  JsonEscape(options.reading_text).c_str(),
                  JsonEscape(result.error).c_str());
      return 1;
    }
    std::printf("{\"ok\":true,\"text\":\"%s\",\"needs_confirmation\":%s,"
                "\"via\":\"%s\","
                "\"source\":\"%s\",\"source_sha256_prefix\":\"%s\","
                "\"options\":[",
                JsonEscape(options.reading_text).c_str(),
                result.needs_confirmation() ? "true" : "false", via,
                JsonEscape(g_readings.path()).c_str(),
                g_readings.sha256_prefix().c_str());
    for (size_t i = 0; i < result.options.size(); ++i) {
      std::printf("%s{\"reading\":\"%s\",\"detail\":\"%s\"}", i ? "," : "",
                  JsonEscape(result.options[i].reading).c_str(),
                  JsonEscape(result.options[i].detail).c_str());
    }
    std::printf("]}\n");
    return 0;
  }
  if (!options.type_keys.empty()) {
    if (!ensure_engine("type-keys")) return 4;
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    const uintptr_t session = g_engine.CreateSession();
    if (!session) {
      std::printf("{\"ok\":false,\"error\":\"session unavailable\"}\n");
      return 4;
    }
    ApplySettingsToSession(static_cast<uint64_t>(session));
    // Tokens: one letter/digit each, or `vk:NAME[:shift]` for OEM keys.
    size_t pos = 0;
    const std::string& keys = options.type_keys;
    int operations = 0;
    int declined = 0;
    while (pos <= keys.size()) {
      const size_t space = keys.find(' ', pos);
      const std::string token =
          keys.substr(pos, space == std::string::npos ? std::string::npos
                                                      : space - pos);
      pos = space == std::string::npos ? keys.size() + 1 : space + 1;
      if (token.empty()) continue;
      int keysym = 0;
      int mask = 0;
      if (token.compare(0, 3, "vk:") == 0) {
        std::string spec = token.substr(3);
        bool shift = false;
        const size_t colon = spec.rfind(':');
        if (colon != std::string::npos) {
          shift = spec.substr(colon + 1) == "shift";
          spec = spec.substr(0, colon);
        }
        WPARAM vk = 0;
        if (spec == "OEM_1") vk = VK_OEM_1;
        else if (spec == "OEM_PLUS") vk = VK_OEM_PLUS;
        else if (spec == "OEM_COMMA") vk = VK_OEM_COMMA;
        else if (spec == "OEM_MINUS") vk = VK_OEM_MINUS;
        else if (spec == "OEM_PERIOD") vk = VK_OEM_PERIOD;
        else if (spec == "OEM_2") vk = VK_OEM_2;
        else if (spec == "OEM_3") vk = VK_OEM_3;
        else if (spec == "OEM_4") vk = VK_OEM_4;
        else if (spec == "OEM_5") vk = VK_OEM_5;
        else if (spec == "OEM_6") vk = VK_OEM_6;
        else if (spec == "OEM_7") vk = VK_OEM_7;
        keysym = vk ? KeysymForVk(vk, shift) : 0;
        if (shift) mask |= 1;
      } else {
        // A plain token feeds one key per character ("hanzi" = h,a,n,z,i).
        for (char c : token) {
          const int ch = static_cast<unsigned char>(c);
          if (ch == 0) continue;
          const int ch_mask = (c >= 'A' && c <= 'Z') ? 1 : 0;
          if (g_engine.ProcessKey(session, ch, ch_mask)) ++operations;
        }
        continue;
      }
      if (keysym == 0) continue;
      if (g_engine.ProcessKey(session, keysym, mask))
        ++operations;
      else
        ++declined;
    }
    // A key-driven commit (punctuation, symbol, Return) already produced text;
    // a candidate commit is taken below when --commit-first asks for it.
    bool has_direct = false;
    std::string direct = g_engine.TakeCommit(session, &has_direct);
    if (has_direct) g_engine.ConfirmCommit(session);
    RimeEngine::Snapshot snapshot;
    g_engine.GetContext(session, &snapshot);
    std::string preedit_utf8 = snapshot.preedit_utf8;
    std::printf("{\"ok\":true,\"settings\":{\"traditional\":%d,"
                "\"full_width\":%d,\"ascii_punct\":%d,\"programmer_mode\":%d},"
                "\"operations\":%d,\"declined\":%d,\"preedit\":\"%s\","
                "\"commit_preview\":\"%s\","
                "\"candidates\":[",
                g_settings.traditional ? 1 : 0, g_settings.full_width ? 1 : 0,
                g_settings.ascii_punct ? 1 : 0,
                g_settings.programmer_mode ? 1 : 0, operations, declined,
                JsonEscape(preedit_utf8).c_str(),
                JsonEscape(snapshot.commit_preview_utf8).c_str());
    for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
      const std::string text = WideToUtf8(snapshot.candidates[i]);
      std::printf("%s\"%s\"", i ? "," : "", JsonEscape(text).c_str());
    }
    std::printf("]");
    bool committed = has_direct;
    std::string commit = direct;
    if (!options.select_text.empty() && !committed) {
      bool has = false;
      const std::wstring target = Utf8ToWide(options.select_text);
      for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
        if (snapshot.candidates[i] != target) continue;
        if (g_engine.SelectCandidateOnPage(session, i)) {
          commit = g_engine.TakeCommit(session, &has);
          if (has) {
            g_engine.ConfirmCommit(session);
            committed = true;
          }
        }
        break;
      }
    }
    if (options.select_index >= 0 && !committed) {
      bool has = false;
      if (static_cast<size_t>(options.select_index) < snapshot.candidates.size() &&
          g_engine.SelectCandidateOnPage(
              session, static_cast<size_t>(options.select_index))) {
        commit = g_engine.TakeCommit(session, &has);
        if (has) {
          g_engine.ConfirmCommit(session);
          committed = true;
        }
      }
    }
    if (options.commit_first && !committed) {
      bool has = false;
      if (!snapshot.candidates.empty() &&
          g_engine.SelectCandidateOnPage(session, 0)) {
        commit = g_engine.TakeCommit(session, &has);
        if (has) {
          g_engine.ConfirmCommit(session);
          committed = true;
        }
      }
    }
    std::printf(",\"committed\":\"%s\",\"committed_ok\":%s",
                committed ? JsonEscape(commit).c_str() : "",
                committed ? "true" : "false");
    std::printf("}\n");
    if (options.type_hold_ms > 0) Sleep(options.type_hold_ms);
    g_engine.DestroySession(session);
    g_session_settings.erase(static_cast<uint64_t>(session));
    g_live_sessions.erase(static_cast<uint64_t>(session));
    return 0;
  }
  if (!options.personal_add_text.empty()) {
    std::string reading = options.personal_code;
    if (reading.empty()) {
      // Only the reading resolution needs a session; a save that turns out to
      // be idempotent or refused starts the engine only when it redeploys.
      if (!ensure_engine("personal-add")) return 4;
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      const autoime::ReadingResult resolved =
          autoime::ResolveReading(g_engine, g_readings,
                                  autoime::PinyinReadingSource::TrimText(
                                      options.personal_add_text));
      if (!resolved.ok || resolved.needs_confirmation()) {
        std::printf("{\"ok\":false,\"error\":\"%s\",\"options\":%zu}\n",
                    resolved.ok ? "读音需要确认" : resolved.error.c_str(),
                    resolved.options.size());
        return 1;
      }
      reading = resolved.options[0].reading;
    }
    bool already = false;
    std::string detail;
    // P003-F11: the word is validated and stored without paste whitespace.
    const std::string text =
        autoime::PinyinReadingSource::TrimText(options.personal_add_text);
    const bool ok = HeadlessPersonalAdd(text, reading, &already, &detail);
    std::printf("{\"ok\":%s,\"already\":%s,\"via\":\"%s\",\"text\":\"%s\","
                "\"reading\":\"%s\",\"detail\":\"%s\"}\n",
                ok ? "true" : "false", already ? "true" : "false", via,
                JsonEscape(text).c_str(),
                JsonEscape(reading).c_str(), JsonEscape(detail).c_str());
    return ok ? 0 : 1;
  }
  if (!options.personal_delete_text.empty()) {
    int removed = 0;
    std::string detail;
    const std::string text =
        autoime::PinyinReadingSource::TrimText(options.personal_delete_text);
    const bool ok =
        HeadlessPersonalDelete(text, options.personal_code, &removed, &detail);
    std::printf("{\"ok\":%s,\"via\":\"%s\",\"removed\":%d,\"detail\":\"%s\"}\n",
                ok ? "true" : "false", via, removed, JsonEscape(detail).c_str());
    return ok ? 0 : 1;
  }
  if (!options.personal_recall_text.empty()) {
    // Rank of the text through the full, abbreviated and one mixed spelling of
    // its reading (P003-F5: a harness observes recall without another process).
    std::string reading = options.personal_code;
    if (reading.empty()) {
      if (!ensure_engine("personal-recall")) return 4;
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      const autoime::ReadingResult resolved =
          autoime::ResolveReading(g_engine, g_readings,
                                  autoime::PinyinReadingSource::TrimText(
                                      options.personal_recall_text));
      if (!resolved.ok || resolved.options.empty()) {
        std::printf("{\"ok\":false,\"error\":\"%s\"}\n",
                    JsonEscape(resolved.ok ? "读音需要确认" : resolved.error)
                        .c_str());
        return 1;
      }
      reading = resolved.options[0].reading;
    }
    std::string normalized;
    std::string normalize_error;
    if (!autoime::PinyinReadingSource::NormalizeReading(reading, &normalized,
                                                        &normalize_error)) {
      std::printf("{\"ok\":false,\"error\":\"%s\"}\n",
                  JsonEscape(normalize_error).c_str());
      return 1;
    }
    if (!ensure_engine("personal-recall")) return 4;
    const std::vector<std::string> syllables =
        autoime::PinyinReadingSource::Syllables(normalized);
    std::string full, abbrev, mixed;
    for (size_t i = 0; i < syllables.size(); ++i) {
      full += syllables[i];
      abbrev += syllables[i][0];
      // Mixed: every syllable abbreviated except the second, e.g. asitw.
      mixed += (i == 1) ? syllables[i] : std::string(1, syllables[i][0]);
    }
    const std::string text =
        autoime::PinyinReadingSource::TrimText(options.personal_recall_text);
    int rank_full = 0, rank_abbrev = 0, rank_mixed = 0;
    {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      autoime::RecallProbe probe(g_engine);
      rank_full = probe.Rank(full, Utf8ToWide(text));
      rank_abbrev = probe.Rank(abbrev, Utf8ToWide(text));
      rank_mixed = syllables.size() > 1 ? probe.Rank(mixed, Utf8ToWide(text)) : 0;
    }
    std::printf("{\"ok\":true,\"via\":\"%s\",\"text\":\"%s\",\"reading\":\"%s\","
                "\"keys\":{\"full\":\"%s\",\"abbrev\":\"%s\",\"mixed\":\"%s\"},"
                "\"recall\":{\"full\":%d,\"abbrev\":%d,\"mixed\":%d}}\n",
                via, JsonEscape(text).c_str(), JsonEscape(normalized).c_str(),
                full.c_str(), abbrev.c_str(), mixed.c_str(), rank_full,
                rank_abbrev, rank_mixed);
    return 0;
  }
  if (options.personal_list) {
    // Reached only together with an engine operation; a plain list was
    // answered above without starting librime.
    return PrintPersonalList(options.user_data_dir);
  }
  return 0;
}

// Splits one batch line into tab-separated arguments ('#' starts a comment).
std::vector<std::string> BatchLineTokens(const std::string& line) {
  std::vector<std::string> tokens;
  size_t pos = 0;
  for (;;) {
    const size_t tab = line.find('\t', pos);
    std::string token =
        line.substr(pos, tab == std::string::npos ? std::string::npos : tab - pos);
    while (!token.empty() && (token.back() == '\r' || token.back() == ' '))
      token.pop_back();
    while (!token.empty() && token.front() == ' ') token.erase(token.begin());
    if (!token.empty()) tokens.push_back(token);
    if (tab == std::string::npos) break;
    pos = tab + 1;
  }
  return tokens;
}

// `--batch FILE` (PLAN-003 review F5/F13): the lines of FILE are headless
// operations on ONE profile, executed by ONE process that claims the profile
// once. Each line is tab-separated arguments (the global --user-data-dir /
// --resources-dir / --shared-data-dir of the command line apply to every
// line); '#' starts a comment. Every operation prints its usual JSON line.
// Exit code: 0 when every operation returned 0, else 1.
// `--batch FILE` (PLAN-003 review F5/F13): the lines of FILE are headless
// operations on ONE profile, executed by ONE process that claims the profile
// once. Each line is tab-separated arguments (the --user-data-dir /
// --resources-dir / --shared-data-dir of the command line apply to every
// line); '#' starts a comment. Every operation prints its usual JSON line.
// Exit code: 0 when every operation returned 0, else 1.
int RunBatch(const Options& base) {
  std::string body;
  {
    FILE* f = _wfopen(Utf8ToWide(base.batch_file).c_str(), L"rb");
    if (!f) {
      std::printf("{\"ok\":false,\"error\":\"batch file unreadable\"}\n");
      return 2;
    }
    char buffer[8192];
    size_t n = 0;
    while ((n = std::fread(buffer, 1, sizeof(buffer), f)) > 0) body.append(buffer, n);
    std::fclose(f);
  }
  const ProfileOwnership ownership = ClaimProfile(base.user_data_dir);
  if (!ownership.known) {
    std::printf("{\"ok\":false,\"error\":\"%s\"}\n",
                "无法确认个人词库的所有者（无法创建每用户互斥量）");
    return 8;
  }
  bool all_ok = true;
  size_t pos = 0;
  while (pos <= body.size()) {
    const size_t nl = body.find('\n', pos);
    std::string line =
        body.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? body.size() + 1 : nl + 1;
    const std::vector<std::string> tokens = BatchLineTokens(line);
    if (tokens.empty() || tokens[0][0] == '#') continue;
    Options op = base;
    op.batch_file.clear();
    // ParseArgs works on argv style; reuse it through a small adapter.
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>("autoime_engine"));
    for (const std::string& token : tokens)
      argv.push_back(const_cast<char*>(token.c_str()));
    std::string parse_error;
    if (!ParseArgs(static_cast<int>(argv.size()), argv.data(), &op, &parse_error)) {
      std::printf("{\"ok\":false,\"error\":\"bad batch line: %s\"}\n",
                  JsonEscape(parse_error).c_str());
      all_ok = false;
      continue;
    }
    if (op.user_data_dir.empty()) op.user_data_dir = base.user_data_dir;
    if (op.resources_dir.empty()) op.resources_dir = base.resources_dir;
    if (op.shared_data_dir.empty()) op.shared_data_dir = base.shared_data_dir;
    if (RunHeadlessOp(op, ownership) != 0) all_ok = false;
  }
  {
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    g_engine.Shutdown();
  }
  std::fflush(stdout);
  return all_ok ? 0 : 1;
}

int RunHeadless(const Options& options, const std::string& pipe_name,
                const std::string& mutex_name) {
  (void)pipe_name;
  (void)mutex_name;
  g_module_dir = SelfDirUtf8();
  if (!options.profile_preview_file.empty())
    return RunProfilePreview(options.profile_preview_file,
                             options.user_data_dir);
  if (options.batch_file.empty()) {
    // A plain list reads the file only: no owner claim, no engine.
    if (options.personal_list && !NeedsEngine(options))
      return PrintPersonalList(options.user_data_dir);
    const int file_result = RunFileOperations(options);
    if (file_result >= 0) return file_result;
    const ProfileOwnership ownership = ClaimProfile(options.user_data_dir);
    if (!ownership.known) {
      std::printf("{\"ok\":false,\"error\":\"%s\"}\n",
                  "无法确认个人词库的所有者（无法创建每用户互斥量）");
      return 8;
    }
    const int code = RunHeadlessOp(options, ownership);
    // A one-shot process owns the user dictionary for its lifetime. Finalizing
    // here flushes LevelDB's log so a confirmation really survives the
    // process; without it a `--type`/`--select-index` run learns nothing that
    // the next process can observe (PLAN-005 T-01).
    g_engine.Shutdown();
    return code;
  }
  const int code = RunBatch(options);
  g_engine.Shutdown();
  return code;
}

// PLAN-078 T-02: an owner that nobody talks to must not keep the user
// dictionary open forever (upgrades, logoff, debugging). The monitor finalizes
// librime before exiting so the last learnings are flushed.
void IdleMonitor(int idle_exit_ms) {
  while (!g_stop.load()) {
    Sleep(500);
    if (g_clients.load() > 0) continue;
    const uint64_t last = g_last_activity_ms.load();
    if (last != 0 && NowMs() - last < static_cast<uint64_t>(idle_exit_ms))
      continue;
    {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      g_engine.Shutdown();
    }
    std::fflush(stdout);
    std::fflush(stderr);
    ExitProcess(0);
  }
}

}  // namespace

int main(int argc, char** argv) {
  SetConsoleOutputCP(CP_UTF8);
  Options options;
  std::string error;
  if (!ParseArgs(argc, argv, &options, &error)) {
    std::fprintf(stderr, "ERROR bad usage: %s\n", error.c_str());
    return 2;
  }
  if (options.help || (!options.serve && !IsHeadlessOperation(options))) {
    std::printf(
        "usage: autoime_engine.exe --serve [--pipe NAME] [--instance NAME]\n"
        "       --resources-dir DIR --user-data-dir DIR [--idle-exit-ms N]\n"
        "       --reading TEXT | --reading-source\n"
        "       --personal-add TEXT [--code SYLLABLES] | --personal-delete TEXT\n"
        "       --personal-list | --personal-recall TEXT [--code SYLLABLES]\n"
        "       --type KEYS [--commit-first | --select-index N | --select-text TEXT]\n"
        "           [--type-hold MS]\n"
        "       --batch FILE (one tab-separated operation per line)\n"
        "       --settings-get\n"
        "       --settings-set traditional=1,full_width=0,ascii_punct=1,"
        "programmer_mode=0\n"
        "       --open-ui quickadd|settings|englishphrases\n"
        "       --profile-backup FILE | --profile-preview FILE\n"
        "       --profile-restore FILE [--profile-confirm DIGEST]\n"
        "           [--profile-snapshot FILE]\n");
    return options.help ? 0 : 2;
  }
  if (options.user_data_dir.empty()) {
    // Defaults keep the one-shot operations usable from a plain command line.
    options.user_data_dir = deployment::DefaultUserDir();
  }
  options.user_data_dir = autoime::AbsoluteProfilePath(options.user_data_dir);
  if (options.user_data_dir.empty()) {
    std::fprintf(stderr, "ERROR cannot resolve the profile path\n");
    return 4;
  }
  // The manager passes the confirmation binding through the environment (a
  // digest is not personal text, but four positional slots are already used by
  // the spawn helper). Explicit flags still win.
  if (options.profile_confirm.empty())
    options.profile_confirm = EnvText("AUTOIME_PROFILE_CONFIRM");
  if (options.profile_snapshot.empty())
    options.profile_snapshot = EnvText("AUTOIME_PROFILE_SNAPSHOT");
  if (options.resources_dir.empty()) {
    const std::string module_dir = SelfDirUtf8();
    options.resources_dir = deployment::ResolveResourcesDir(module_dir);
  }
  if (!options.serve && options.open_ui == "englishphrases") {
    RimeEngine owner;
    owner.SetRemote(true);
    owner.SetModuleDir(SelfDirUtf8());
    owner.SetPaths(options.resources_dir, options.user_data_dir);
    const bool opened = owner.EnsureReady(&error) &&
        owner.OpenUi(static_cast<int>(autoime::UiKind::kEnglishPhrases));
    std::printf("{\"ok\":%s}\n", opened ? "true" : "false");
    return opened ? 0 : 5;
  }
  if (!options.serve) return RunHeadless(options, options.instance, "");
  // A directly started owner for an alternate user-data root must use that
  // root's profile instance; the default profile keeps the historical empty
  // instance. The TSF adapter already passes the derived value, this makes the
  // documented `autoime_engine.exe --serve --user-data-dir D` form equivalent.
  if (options.instance.empty()) {
    std::string derived;
    std::string derive_error;
    if (autoime::ProfileInstanceForUserDir(options.user_data_dir, &derived,
                                           &derive_error))
      options.instance = derived;
  }
  std::wstring pipe_name = options.pipe_name;
  if (pipe_name.empty() &&
      !autoime::UserPipeName(options.instance, &pipe_name, &error)) {
    std::fprintf(stderr, "ERROR %s\n", error.c_str());
    return 2;
  }
  std::wstring mutex_name;
  if (!autoime::UserMutexName(options.instance, &mutex_name, &error)) {
    std::fprintf(stderr, "ERROR %s\n", error.c_str());
    return 2;
  }
  HANDLE mutex = CreateMutexW(nullptr, FALSE, mutex_name.c_str());
  if (!mutex) {
    std::fprintf(stderr, "ERROR CreateMutex failed (GetLastError=%lu)\n",
                 GetLastError());
    return 2;
  }
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    std::printf("{\"engine\":\"%s\",\"ready\":false,\"already_running\":true}\n",
                kEngineVersion);
    std::fflush(stdout);
    return 8;  // another owner is already serving this user
  }
  // P003-F3: the directory identity is what headless tools probe, so the owner
  // holds the per-profile mutex as well (a headless tool that still runs for
  // this directory is caught here instead of racing the owner).
  HANDLE profile_mutex = nullptr;
  {
    std::string derived;
    std::wstring derived_name;
    if (autoime::ProfileInstanceForUserDir(options.user_data_dir, &derived,
                                           &error) &&
        autoime::UserMutexName(derived, &derived_name, &error) &&
        derived_name != mutex_name) {
      profile_mutex = CreateMutexW(nullptr, FALSE, derived_name.c_str());
      const bool exists = profile_mutex && GetLastError() == ERROR_ALREADY_EXISTS;
      const DWORD wait =
          profile_mutex ? WaitForSingleObject(profile_mutex, 0) : WAIT_FAILED;
      // A headless tool that still runs for this directory OWNS the mutex; an
      // owner only keeps a handle. Either way no second owner may start here.
      const bool busy = !profile_mutex || exists ||
                        (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED);
      if (busy) {
        if (profile_mutex) CloseHandle(profile_mutex);
        std::printf("{\"engine\":\"%s\",\"ready\":false,\"already_running\":true,"
                    "\"reason\":\"profile busy\"}\n",
                    kEngineVersion);
        std::fflush(stdout);
        return 8;
      }
    }
  }

  g_engine.SetModuleDir(SelfDirUtf8());
  g_engine.SetPaths(options.resources_dir, options.user_data_dir);
  std::string recovery_detail;
  if (!autoime::RecoverProfileJournal(options.user_data_dir,
                                      ProfilePathsFor(options.user_data_dir),
                                      &recovery_detail)) {
    PrintStatus(false, 0, recovery_detail);
    return 4;
  }
  const auto recovered =
      deployment::RecoverPendingPhrase(options.user_data_dir, &recovery_detail);
  if (recovered == deployment::PhraseRecovery::kBlocked) {
    PrintStatus(false, 0, recovery_detail);
    HostLog("owner start failed: %s", recovery_detail.c_str());
    return 4;
  }
  if (recovered == deployment::PhraseRecovery::kRestored)
    HostLog("phrase recovery: %s", recovery_detail.c_str());
  {
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    ReloadProgrammingVocabularyLocked();
  }
  const long long deploy_start = static_cast<long long>(NowMs());
  if (!g_engine.EnsureReady(&error)) {
    PrintStatus(false, static_cast<long long>(NowMs()) - deploy_start, error);
    // F7: an owner started by the DLL has no console; keep the reason in the
    // host log as well. Payload-free: the message names files and error codes.
    HostLog("owner start failed: %s", error.c_str());
    return 4;
  }
  const long long deploy_ms = static_cast<long long>(NowMs()) - deploy_start;
  PrintStatus(true, deploy_ms, "");
  Touch();
  g_module_dir = SelfDirUtf8();

  // PLAN-004: the owner is the single writer of the user preferences; load them
  // once and let new sessions apply them, then host the desktop entry.
  {
    std::string settings_detail;
    if (!LoadSettingsFromDisk(&settings_detail)) {
      // The last valid state (here: the defaults) stays in effect and every
      // key boundary retries the read. Also record it where a hidden owner's
      // stderr never reaches: the host log the TSF DLL writes (F7).
      std::fprintf(stderr, "[engine] settings load failed: %s\n",
                   settings_detail.c_str());
      HostLog("settings load failed: %s", settings_detail.c_str());
    }
    std::string reading_error;
    if (!g_readings.Load(g_engine.shared_data_dir(), &reading_error))
      std::fprintf(stderr, "[engine] reading source unavailable: %s\n",
                   reading_error.c_str());
    autoime::UiHost host;
    host.resolve = [](const std::string& text) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      return autoime::ResolveReading(g_engine, g_readings, text);
    };
    host.add_personal = OwnerPersonalAdd;
    host.remove_personal = OwnerPersonalDelete;
    host.list_english_phrases = [](std::vector<autoime::EnglishPhrase>* rows,
                                   std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      if (autoime::LoadEnglishPhrases(g_engine.user_data_dir() + "\\" +
                                     autoime::kEnglishPhraseFile, rows))
        return true;
      *detail = "无法读取英文短语档案";
      return false;
    };
    host.update_english_phrase = [](const autoime::EnglishPhrase* previous,
                                    const autoime::EnglishPhrase* replacement,
                                    std::string* detail) {
      std::lock_guard<std::mutex> lock(g_engine_mutex);
      if (autoime::ProfileRestorePending(g_engine.user_data_dir())) {
        *detail = "档案恢复尚未完成，请稍后重试";
        return false;
      }
      return autoime::UpdateEnglishPhrase(g_engine.user_data_dir() + "\\" +
                                          autoime::kEnglishPhraseFile,
                                          previous, replacement, detail);
    };
    BindSettingsHost(&host);
    // PLAN-005: the settings window's 备份/预览/恢复 entry. The owner stops
    // librime while it copies or swaps the profile, then restarts it, so the
    // window never races the writable dictionary.
    host.backup_profile = [](const std::string& file, std::string* detail) {
      return OwnerProfileBackup(file, detail);
    };
    host.preview_profile = [](const std::string& file,
                              autoime::ProfileSummary* summary,
                              std::string* detail) {
      if (!autoime::ReadProfileBackup(file, "", summary, detail)) return false;
      const autoime::ProfilePaths paths =
          ProfilePathsFor(g_engine.user_data_dir());
      std::string state_digest;
      if (!autoime::ProfileStateDigest(paths, &state_digest, detail))
        return false;
      summary->confirm = autoime::ProfileConfirmToken(
          summary->digest, paths.user_dir, state_digest);
      return true;
    };
    host.restore_profile = [](const std::string& file, const std::string& confirm,
                              std::string* snapshot, bool* rolled_back,
                              std::string* detail) {
      return OwnerProfileRestore(file, confirm, snapshot, rolled_back, detail);
    };
    host.version = kEngineVersion;
    host.reading_source = g_readings.path();
    if (!autoime::StartUiThread(g_module_dir, host, [] {
          g_stop.store(true);
          std::lock_guard<std::mutex> lock(g_engine_mutex);
          g_engine.Shutdown();
          std::fflush(stdout);
          std::fflush(stderr);
          ExitProcess(0);
        }, EnvText("AUTOIME_LEGACY_TRAY") == "1")) {
      std::fprintf(stderr, "[engine] desktop entry unavailable\n");
    }
  }

  // PLAN-078 follow-up: an owner started by the elevated installer must still be
  // usable by the normal-privilege IME. The default DACL depends on the token
  // that created the process, so grant the current user SID explicitly.
  std::string user_sid;
  std::string sid_error;
  PSECURITY_DESCRIPTOR pipe_sd = nullptr;
  SECURITY_ATTRIBUTES pipe_sa{};
  if (autoime::CurrentUserSidString(&user_sid, &sid_error) && !user_sid.empty()) {
    const std::wstring sddl =
        L"D:(A;;GA;;;" + std::wstring(user_sid.begin(), user_sid.end()) + L")";
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &pipe_sd, nullptr)) {
      pipe_sa.nLength = sizeof(pipe_sa);
      pipe_sa.lpSecurityDescriptor = pipe_sd;
      pipe_sa.bInheritHandle = FALSE;
      std::fprintf(stderr, "[engine] pipe dacl user=%s\n", user_sid.c_str());
    }
  }
  HANDLE pipe = INVALID_HANDLE_VALUE;
  bool first = true;
  if (options.idle_exit_ms > 0) {
    std::thread(IdleMonitor, options.idle_exit_ms).detach();
  }
  while (!g_stop.load()) {
    if (pipe == INVALID_HANDLE_VALUE) {
      pipe = CreateNamedPipeW(
          pipe_name.c_str(), PIPE_ACCESS_DUPLEX,
          PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT |
              PIPE_REJECT_REMOTE_CLIENTS,
          PIPE_UNLIMITED_INSTANCES, static_cast<DWORD>(ipc::kMaxPayload),
          static_cast<DWORD>(ipc::kMaxPayload), 0,
          pipe_sd ? &pipe_sa : nullptr);
      if (pipe == INVALID_HANDLE_VALUE) {
        const DWORD pipe_error = GetLastError();
        // TSF keeps connections open in background hosts. If all instances
        // are in use, keep their sessions alive and wait for a free slot.
        if (pipe_error == ERROR_PIPE_BUSY) {
          Sleep(25);
          continue;
        }
        std::fprintf(stderr, "ERROR CreateNamedPipe failed (GetLastError=%lu)\n",
                     pipe_error);
        g_stop.store(true);
        autoime::StopUiThread();
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_engine.Shutdown();
        ExitProcess(2);
      }
      if (first) {
        std::printf("{\"engine\":\"%s\",\"listening\":true,\"pipe\":\"%ls\"}\n",
                    kEngineVersion, pipe_name.c_str());
        std::fflush(stdout);
        first = false;
      }
    }
    const BOOL connected = ConnectNamedPipe(pipe, nullptr);
    const DWORD last = connected ? ERROR_SUCCESS : GetLastError();
    if (!connected && last != ERROR_PIPE_CONNECTED) {
      CloseHandle(pipe);
      pipe = INVALID_HANDLE_VALUE;
      continue;
    }
    if (g_stop.load()) {
      CloseHandle(pipe);
      pipe = INVALID_HANDLE_VALUE;
      break;
    }
    std::thread(HandleConnection, pipe).detach();
    pipe = INVALID_HANDLE_VALUE;
  }

  g_engine.Shutdown();
  if (mutex) CloseHandle(mutex);
  return 0;
}
