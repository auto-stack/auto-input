// PLAN-019 T-02: production RimeEngine lookup and pipe, without a TSF host.
#include "../rime_engine.h"
#include "learning_snapshot.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

void ImeLog(const char*, ...) {}

namespace {
using autoime::LookupKind;
using learning_fixture::OrdinaryPinyinControl;
using learning_fixture::OwnerExited;
using learning_fixture::Rows;
using learning_fixture::SnapshotLearning;
namespace fs = std::filesystem;

#define CHECK(expr) do { \
  if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return false; } \
} while (false)

bool Page(RimeEngine& engine, LookupKind kind, const std::string& code,
          uint32_t page, const std::vector<std::wstring>& expected,
          bool expected_more = false) {
  std::vector<std::wstring> items = {L"stale"};
  bool more = !expected_more;
  CHECK(engine.LookupOffline(kind, code, page, &items, &more));
  CHECK(items == expected);
  CHECK(more == expected_more);
  return true;
}

bool Rejected(RimeEngine& engine, LookupKind kind, const std::string& code) {
  std::vector<std::wstring> items = {L"stale"};
  bool more = true;
  CHECK(!engine.LookupOffline(kind, code, 0, &items, &more));
  CHECK(items.empty() && !more);
  return true;
}

// The public client rejects kind 1 before any I/O. Send it on the test
// owner's pipe to check that an earlier client cannot reach the retired query.
bool ReservedKindOnWire(const std::string& instance) {
  namespace ipc = autoime::ipc;
  std::wstring name;
  std::string error;
  CHECK(autoime::UserPipeName(instance, &name, &error));
  CHECK(WaitNamedPipeW(name.c_str(), 1000));
  struct Pipe {
    HANDLE handle;
    ~Pipe() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
  } pipe{CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                    OPEN_EXISTING, 0, nullptr)};
  CHECK(pipe.handle != INVALID_HANDLE_VALUE);
  DWORD mode = PIPE_READMODE_MESSAGE;
  CHECK(SetNamedPipeHandleState(pipe.handle, &mode, nullptr, nullptr));
  std::string reply;
  const auto exchange = [&](ipc::Op op, ipc::Op expected, const ipc::Writer& payload) {
    ipc::Header header{ipc::kMagic, ipc::kProtocolVersion, static_cast<uint16_t>(op),
                       static_cast<uint32_t>(payload.data().size()), 0, 0};
    std::string frame(reinterpret_cast<const char*>(&header), sizeof(header));
    frame += payload.data();
    DWORD bytes = 0;
    char buffer[4096];
    CHECK(TransactNamedPipe(pipe.handle, frame.data(), static_cast<DWORD>(frame.size()),
                            buffer, sizeof(buffer), &bytes, nullptr));
    CHECK(bytes >= sizeof(header));
    std::memcpy(&header, buffer, sizeof(header));
    CHECK(header.magic == ipc::kMagic && header.version == ipc::kProtocolVersion &&
          header.op == static_cast<uint16_t>(expected) && header.session == 0 &&
          header.payload_len == bytes - sizeof(header));
    reply.assign(buffer + sizeof(header), header.payload_len);
    return true;
  };
  ipc::Writer hello;
  hello.U32(GetCurrentProcessId());
  CHECK(exchange(ipc::Op::kHello, ipc::Op::kHelloReply, hello));
  ipc::Reader greeting(reply.data(), reply.size());
  int32_t greeted = 0;
  std::string engine, resources, profile;
  uint32_t capabilities = 0;
  CHECK(greeting.I32(&greeted) && greeted == 1 && greeting.Str(&engine) &&
        greeting.Str(&resources) && greeting.Str(&profile) &&
        greeting.U32(&capabilities) && (capabilities & ipc::kCapabilityOfflineLookup));
  for (const auto& code : {"szszh", "dunhao"}) {
    ipc::Writer query;
    query.U8(1);
    query.Str(code);
    query.U32(0);
    CHECK(exchange(ipc::Op::kLookupOffline, ipc::Op::kLookupOffline, query));
    CHECK(reply == std::string(6, '\0'));  // ok=0, more=0, count=0
  }
  ipc::Writer symbol;
  symbol.U8(static_cast<uint8_t>(LookupKind::kSymbol));
  symbol.Str("dunhao");
  symbol.U32(0);
  CHECK(exchange(ipc::Op::kLookupOffline, ipc::Op::kLookupOffline, symbol));
  ipc::Reader result(reply.data(), reply.size());
  uint8_t ok = 0, more = 0;
  uint32_t count = 0;
  std::wstring text;
  CHECK(result.U8(&ok) && ok == 1 && result.U8(&more) && more == 0 &&
        result.U32(&count) && count == 1 && result.WStr(&text) && text == L"、" &&
        result.remaining() == 0);
  return true;
}

bool AllOfficialCategories(RimeEngine& engine) {
  std::ifstream yaml(fs::u8path(engine.shared_data_dir()) / "symbols.yaml");
  CHECK(yaml.is_open());
  std::string line;
  size_t count = 0;
  while (std::getline(yaml, line)) {
    if (line.compare(0, 6, "    '/") != 0) continue;
    const auto end = line.find("':", 6);
    if (end == std::string::npos) continue;  // slash punctuation, not a category
    std::vector<std::wstring> items;
    bool more = false;
    CHECK(engine.LookupOffline(LookupKind::kSymbol, line.substr(6, end - 6),
                               0, &items, &more));
    CHECK(!items.empty());
    ++count;
  }
  CHECK(count == 201);  // bundle-manifest's pinned symbols tree
  return true;
}

bool Exercise(RimeEngine& engine) {
  constexpr auto symbol = LookupKind::kSymbol;
  // Empty probes work before the host creates its first session.
  CHECK(Page(engine, symbol, "", 0, {}));
  const uintptr_t session = engine.CreateSession();
  CHECK(session != 0);
  struct CloseSession {
    RimeEngine& engine;
    uintptr_t session;
    ~CloseSession() { engine.DestroySession(session); }
  } close{engine, session};
  CHECK(engine.ProcessKey(session, 'n', 0));
  CHECK(engine.ProcessKey(session, 'i', 0));
  RimeEngine::Snapshot before, after;
  CHECK(engine.GetContext(session, &before) && before.is_composing);
  CHECK(!before.candidates.empty());
  bool ascii_before = false, disabled_before = false;
  CHECK(engine.GetStatus(session, &ascii_before, &disabled_before));
  const auto epoch = engine.session_epoch();

  // The old wire value remains reserved; reject both its former code and an alias.
  CHECK(Rejected(engine, static_cast<LookupKind>(1), "szszh"));
  CHECK(Rejected(engine, static_cast<LookupKind>(1), "dunhao"));
  CHECK(Rejected(engine, static_cast<LookupKind>(0), ""));

  constexpr auto stroke = LookupKind::kStroke;
  CHECK(Page(engine, stroke, "", 0, {}));
  CHECK(Page(engine, stroke, "szszh", 0, {L"冋", L"册", L"凹"}));
  CHECK(Page(engine, stroke, "szszh", 1, {}));
  CHECK(Page(engine, stroke, "hshz", 0, {L"㐊", L"㐋", L"丐", L"圠", L"𠃖"}, true));
  CHECK(Page(engine, stroke, "hshz", 1, {L"𢀒", L"𢀓", L"𢀔", L"𢀕", L"𢎜"}, true));
  CHECK(Page(engine, stroke, "hshz", 2, {L"扎", L"𠀀", L"𢩧"}));
  CHECK(Page(engine, stroke, "hshz", UINT32_MAX, {}));
  CHECK(Page(engine, stroke, std::string(64, 'h'), 0, {}));
  CHECK(Rejected(engine, stroke, "pznnn6zznzn"));
  CHECK(Rejected(engine, stroke, std::string(65, 'h')));
  CHECK(Page(engine, symbol, "dunhao", 0, {L"、"}));
  CHECK(Page(engine, symbol, "jifen", 0, {L"∫"}));
  CHECK(Page(engine, symbol, "bd", 0, {L"、", L"。", L"「", L"」", L"『"}, true));
  CHECK(Page(engine, symbol, "sx", 5, {L"∩", L"∪", L"∫", L"∮", L"∴"}, true));
  CHECK(Page(engine, symbol, "mj", 0, {L"🀀", L"🀁", L"🀂", L"🀃", L"🀄"}, true));
  CHECK(Page(engine, symbol, "xzm", 0, {L"白羊座", L"金牛座", L"雙子座", L"巨蟹座", L"獅子座"}, true));
  CHECK(Page(engine, symbol, "sd", 4, {L"〪", L"〫", L"〬", L"〭"}));
  CHECK(Page(engine, symbol, "0", 1, {L"⓿", L"０"}));
  CHECK(Page(engine, symbol, "a", 0, {L"ā", L"á", L"ǎ", L"à", L"ȁ"}, true));
  CHECK(Page(engine, symbol, "A", 0, {L"Ā", L"Á", L"Ǎ", L"À", L"Ȁ"}, true));
  CHECK(Page(engine, symbol, "notacategory", 0, {}));
  CHECK(Rejected(engine, symbol, "/bd"));
  CHECK(Page(engine, symbol, std::string(64, 'a'), 0, {}));
  CHECK(Rejected(engine, symbol, std::string(65, 'a')));
  CHECK(Page(engine, symbol, "sx", UINT32_MAX, {}));
  if (!engine.remote()) CHECK(AllOfficialCategories(engine));

  CHECK(engine.GetContext(session, &after) && after.is_composing);
  CHECK(after.preedit_utf8 == before.preedit_utf8 &&
        after.commit_preview_utf8 == before.commit_preview_utf8 &&
        after.preedit_cursor == before.preedit_cursor &&
        after.version == before.version && after.candidates == before.candidates &&
        after.labels == before.labels && after.highlighted == before.highlighted &&
        after.page_no == before.page_no);
  bool ascii_after = !ascii_before, disabled_after = !disabled_before;
  CHECK(engine.GetStatus(session, &ascii_after, &disabled_after));
  CHECK(ascii_before == ascii_after && disabled_before == disabled_after);
  CHECK(engine.session_epoch() == epoch);
  bool committed = true;
  CHECK(engine.TakeCommit(session, &committed).empty() && !committed);
  return true;
}

bool LearningCases(const fs::path& module, const fs::path& resources, const fs::path& user,
                   bool prepared) {
  // Always create a fresh destination. The standalone cold test never consumes
  // a profile. PLAN-020 can clone only its own paired, just-deployed base.
  CHECK(!user.empty() && user.is_absolute());
  for (const auto* setting : {L"AUTOIME_RIME_DLL", L"AUTOIME_RIME_SHARED_DATA_DIR",
                              L"AUTOIME_RIME_SCHEMA", L"AUTOIME_RIME_LOG_DIR"}) {
    if (GetEnvironmentVariableW(setting, nullptr, 0)) {
      std::fprintf(stderr, "learning mode requires %ls to be unset\n", setting);
      return false;
    }
  }
  CHECK(fs::is_regular_file(module / "rime.dll") && fs::is_directory(module / "data"));
  CHECK(fs::is_regular_file(resources / "autoime_pinyin.schema.yaml"));
  CHECK(fs::create_directory(user));
  const auto profile = fs::canonical(user);
  if (prepared) {
    const auto stage = fs::canonical(module);
    const auto name = stage.filename().wstring();
    const std::wstring prefix = L"autoime-plan020-stage-";
    CHECK(name.size() == prefix.size() + 32 && name.compare(0, prefix.size(), prefix) == 0);
    const auto id = name.substr(prefix.size());
    CHECK(id.find_first_not_of(L"0123456789abcdef") == std::wstring::npos);
    CHECK(profile == stage / "learning");
    const auto base = stage.parent_path() / (L"autoime-host-user-plan020-" + id);
    CHECK(fs::canonical(base) == base && fs::is_regular_file(base / "build/autoime_pinyin.schema.yaml"));
    fs::copy(base, profile, fs::copy_options::recursive | fs::copy_options::skip_symlinks);
    std::printf("learning using fresh clone of the isolated compiled base\n");
  }
  std::string installation_id;
  Rows empty, learned, queried;
  const auto phase = [&](bool (*action)(RimeEngine&), const char* name, Rows* rows) {
    const auto start = GetTickCount64();
    RimeEngine engine;
    engine.SetModuleDir(fs::absolute(module).u8string());
    engine.SetPaths(fs::absolute(resources).u8string(), profile.u8string());
    std::string error;
    const bool ready = engine.EnsureReady(&error) && !engine.fallback();
    if (!ready) std::fprintf(stderr, "learning engine unavailable: %s (%s)\n", error.c_str(),
                             engine.deployment_detail().c_str());
    const bool ok = ready && engine.schema() == "autoime_pinyin" && (!action || action(engine));
    engine.Shutdown();
    const bool captured = ok && SnapshotLearning(engine, name, &installation_id, rows);
    std::printf("learning phase=%s rows=%zu wall_ms=%llu\n", name, rows->size(),
                static_cast<unsigned long long>(GetTickCount64() - start));
    return captured;
  };
  CHECK(phase(nullptr, "before-control", &empty));
  CHECK(empty.empty());
  CHECK(phase(OrdinaryPinyinControl, "before-lookup", &learned));
  CHECK(learned.size() == 1 && learned.front().rfind("ni hao \t你好\tc=1 ", 0) == 0);
  CHECK(phase(Exercise, "after-lookup", &queried));
  std::printf("learning rows: fresh=%zu ordinary_pinyin=%zu after_lookup=%zu\n",
              empty.size(), learned.size(), queried.size());
  CHECK(queried == learned);
  return true;
}

bool LegacyOwner(RimeEngine& engine) {
  CHECK(Rejected(engine, LookupKind::kSymbol, "dunhao"));
  // Capability rejection must not use an unknown opcode or tear down the pipe.
  const uintptr_t session = engine.CreateSession();
  CHECK(session != 0);
  const bool accepted = engine.ProcessKey(session, 'n', 0);
  engine.DestroySession(session);
  CHECK(accepted);
  return true;
}

bool FailureCases(const fs::path& scratch) {
  // Use the actual DLL (already initialized by RimeEngine) against isolated
  // malformed files without ever replacing the installed, pinned files.
  const auto dll = GetModuleHandleW(L"rime.dll");
  CHECK(dll != nullptr);
  const auto get_api = reinterpret_cast<RimeApi* (*)()>(GetProcAddress(dll, "rime_get_api"));
  CHECK(get_api != nullptr);
  RimeApi* api = get_api();
  CHECK(api != nullptr);
  const auto missing = scratch.u8string();
  autoime::OfflineLookupCache cache;
  std::vector<std::wstring> items = {L"stale"};
  bool more = true;
  const auto query = [&](LookupKind kind, const char* code) {
    return cache.Lookup(missing, api, kind, code, 0, &items, &more);
  };
  CHECK(!query(LookupKind::kStroke, "szszh") && items.empty() && !more);
  CHECK(!query(LookupKind::kSymbol, "dunhao") && items.empty() && !more);
  CHECK(fs::create_directory(scratch));
  struct RemoveFixtureFiles {
    fs::path path;
    ~RemoveFixtureFiles() {
      std::error_code error;
      fs::remove(path / "stroke.dict.yaml", error);
      fs::remove(path / "symbols.yaml", error);
      fs::remove(path, error);
    }
  } cleanup{scratch};
  const auto write = [&](const char* path, const char* data) {
    std::ofstream f(scratch / path, std::ios::binary);
    f << data;
    f.close();
    return !!f;
  };
  CHECK(write("stroke.dict.yaml", "---\nname: stroke\n...\n一\th\n二\tbroken\n"));
  CHECK(!query(LookupKind::kStroke, "h") && items.empty() && !more);
  CHECK(write("stroke.dict.yaml", "---\nname: stroke\n...\n一二\th\n"));
  CHECK(!query(LookupKind::kStroke, "h") && items.empty() && !more);
  CHECK(write("stroke.dict.yaml", "---\r\nname: stroke\r\n...\r\n一\th\r\n弌\th\r\n一\th\r\n"));
  CHECK(query(LookupKind::kStroke, "h") &&
        (items == std::vector<std::wstring>{L"一", L"弌"}) && !more);
  CHECK(write("symbols.yaml", "punctuator:\n  symbols:\n    '/bd': [ 、\n"));
  CHECK(!query(LookupKind::kSymbol, "bd") && items.empty() && !more);
  CHECK(write("symbols.yaml", "punctuator:\n  symbols:\n    '/bd': [ 。 ]\n    '/sx': [ ∫ ]\n"));
  CHECK(!query(LookupKind::kSymbol, "sx") && items.empty() && !more);
  CHECK(write("symbols.yaml", "punctuator:\n  symbols:\n    '/bd': [ 、, 。, 、 ]\n    '/sx': [ ∫ ]\n"));
  CHECK(query(LookupKind::kSymbol, "bd") &&
        (items == std::vector<std::wstring>{L"、", L"。"}) && !more);
  CHECK(query(LookupKind::kSymbol, "jifen") &&
        (items == std::vector<std::wstring>{L"∫"}) && !more);
  return true;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (argc == 5 && (std::wstring(argv[1]) == L"learning" ||
                    std::wstring(argv[1]) == L"learning-prepared")) {
    const auto start = GetTickCount64();
    bool ok = false;
    try {
      ok = LearningCases(argv[2], argv[3], argv[4], std::wstring(argv[1]) == L"learning-prepared");
    } catch (const fs::filesystem_error& error) {
      std::fprintf(stderr, "learning fixture filesystem error: %s\n", error.what());
    }
    std::printf("offline_lookup/learning %s wall_ms=%llu\n", ok ? "PASS" : "FAIL",
                static_cast<unsigned long long>(GetTickCount64() - start));
    return ok ? 0 : 1;
  }
  // The profile is explicit and isolated. Prepare it before running this test.
  if (argc != 6 && argc != 7) {
    std::fprintf(stderr, "usage: autoime_offline_lookup_fixture installed|failures|wire|legacy "
        "<module-dir> <resources-dir> <isolated-user-dir> <scratch-dir> [owner-exe]\n"
        "       autoime_offline_lookup_fixture learning <module-dir> <resources-dir> <new-profile-dir>\n");
    return 2;
  }
  const auto start = GetTickCount64();
  const std::wstring mode = argv[1];
  const bool remote = mode == L"wire" || mode == L"legacy";
  if ((remote ? argc != 7 : argc != 6) ||
      (!remote && mode != L"installed" && mode != L"failures")) return 2;
  RimeEngine engine;
  engine.SetPaths(fs::path(argv[3]).u8string(), fs::path(argv[4]).u8string());
  engine.SetModuleDir(fs::path(argv[2]).u8string());
  const std::string instance = "offline-lookup-fixture-" +
                               std::to_string(GetCurrentProcessId());
  if (remote) {
    engine.SetRemote(true);
    engine.SetEngineExe(fs::path(argv[6]).u8string());
    engine.SetRemoteInstance(instance);
  }
  std::string error;
  if (!engine.EnsureReady(&error) || engine.fallback()) {
    std::fprintf(stderr, "fixture engine unavailable: %s (%s)\n", error.c_str(),
                 engine.deployment_detail().c_str());
    if (remote && engine.ready()) engine.ShutdownOwner(&error);
    return 1;
  }
  bool ok = mode == L"failures" ? FailureCases(fs::path(argv[5])) :
      mode == L"legacy" ? LegacyOwner(engine) : Exercise(engine);
  if (remote) {
    if (mode == L"wire") ok = ReservedKindOnWire(instance) && ok;
    if (!engine.ShutdownOwner(&error)) {
      std::fprintf(stderr, "fixture owner shutdown failed: %s\n", error.c_str());
      ok = false;
    } else {
      ok = OwnerExited(instance) && ok;
    }
    if (mode == L"wire") ok = Rejected(engine, LookupKind::kSymbol, "bd") && ok;
  } else {
    engine.Shutdown();
  }
  std::printf("offline_lookup/%ls %s wall_ms=%llu\n", mode.c_str(), ok ? "PASS" : "FAIL",
              static_cast<unsigned long long>(GetTickCount64() - start));
  return ok ? 0 : 1;
}
