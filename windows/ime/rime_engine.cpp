// AutoIME - narrow librime adapter implementation (PLAN-069 T-03).
#include "rime_engine.h"
#include "../../core/neural_job.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "deployment.h"
#include "edit_model.h"
#include "diag.h"
#include "ime.h"

namespace {

constexpr char kLocalSegmentOption[] = "_autoime_local_segment";
constexpr char kSegmentSessionOption[] = "_autoime_segment_session";
constexpr char kSegmentRequest[] = "autoime_segment_request";
constexpr char kSegmentResult[] = "autoime_segment_result";
constexpr int kSegmentQueryKey = 0xffca;  // F13, issued only inside the owner.
constexpr int kSegmentQueryModifiers = 5;  // Shift+Control.

size_t ParseSize(const std::string& value) {
  size_t number = 0;
  const auto result = std::from_chars(value.data(), value.data() + value.size(), number);
  return result.ec == std::errc{} && result.ptr == value.data() + value.size()
      ? number : 0;
}

bool IsAsciiLetter(unsigned char ch) {
  return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

bool IsTokenSeparator(int ch) { return ch == '-' || ch == '/' || ch == '.'; }

std::string JoinPath(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (!b.empty() && (b[0] == '\\' || b[0] == '/')) return b;
  if (a.back() == '\\' || a.back() == '/') return a + b;
  return a + "\\" + b;
}

std::wstring Utf8ToUtf16(const std::string& utf8);

bool FileExists(const std::string& p) {
  DWORD attrs = GetFileAttributesW(Utf8ToUtf16(p).c_str());
  return attrs != INVALID_FILE_ATTRIBUTES &&
         !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

std::string ReadRegistryWeaselRoot() {
  char buf[MAX_PATH]{};
  DWORD size = sizeof(buf);
  LSTATUS st = RegGetValueA(HKEY_LOCAL_MACHINE,
                            "SOFTWARE\\WOW6432Node\\Rime\\Weasel",
                            "WeaselRoot", RRF_RT_REG_SZ, nullptr, buf, &size);
  if (st != ERROR_SUCCESS) {
    size = sizeof(buf);
    st = RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Rime\\Weasel",
                      "WeaselRoot", RRF_RT_REG_SZ, nullptr, buf, &size);
  }
  return st == ERROR_SUCCESS ? std::string(buf) : std::string();
}

std::wstring Utf8ToUtf16(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                    static_cast<int>(utf8.size()), nullptr, 0);
  std::wstring out(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &out[0], n);
  return out;
}

std::string Utf16ToUtf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  std::string out(static_cast<size_t>(n), char(0));
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                      &out[0], n, nullptr, nullptr);
  return out;
}

bool IsAsciiDigit(int ch) { return ch >= '0' && ch <= '9'; }

}  // namespace

bool EnglishPunctuationText(int keysym, int modifiers, std::string* utf8) {
  // Letters and digits belong to the composition, control keys and shortcuts
  // never reach this point.
  if ((modifiers & ~1) != 0 || keysym <= 0x20 || keysym >= 0x7f ||
      IsAsciiLetter(static_cast<unsigned char>(keysym)) ||
      IsAsciiDigit(keysym))
    return false;
  utf8->assign(1, static_cast<char>(keysym));
  return true;
}

uint64_t NextSnapshotVersion() {
  static std::atomic<uint64_t> counter{0};
  return ++counter;
}

std::string RimeEngine::EnvOr(const char* env, const std::string& fallback) {
  // PLAN-072 T-03: environment values may name Unicode directories.
  wchar_t buf[32768]{};
  const DWORD n = GetEnvironmentVariableW(Utf8ToUtf16(env).c_str(), buf,
                                          static_cast<DWORD>(32768));
  if (n > 0 && n < 32768) {
    const int len = WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n),
                                        nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(len), char(0));
    if (len > 0)
      WideCharToMultiByte(CP_UTF8, 0, buf, static_cast<int>(n), &out[0], len,
                          nullptr, nullptr);
    return out;
  }
  return fallback;
}

bool RimeEngine::LoadDll(std::string* error) {
  // PLAN-071 T-02 engine resolution. Release mode resolves from the install
  // directory (rime.dll + data\ sit next to the IME DLL / deploy tool), so
  // the offline installer never touches the registry. Order:
  //   1. env overrides (dev/headless runs)
  //   2. <module_dir>\rime.dll + <module_dir>\data  (installed package)
  //   3. registry WeaselRoot (dev machine with an installed Weasel)
  //   4. error -> keyboard pass-through (caller decides)
  std::string weasel_root = ReadRegistryWeaselRoot();
  std::string default_dll, default_shared;
  if (!module_dir_.empty() &&
      FileExists(JoinPath(module_dir_, "rime.dll"))) {
    default_dll = JoinPath(module_dir_, "rime.dll");
    default_shared = JoinPath(module_dir_, "data");
  } else if (!weasel_root.empty()) {
    default_dll = JoinPath(weasel_root, "rime.dll");
    default_shared = JoinPath(weasel_root, "data");
  }
  dll_path_ = EnvOr("AUTOIME_RIME_DLL", default_dll);
  shared_data_dir_ = EnvOr("AUTOIME_RIME_SHARED_DATA_DIR", default_shared);
  if (!dll_path_.empty() && !FileExists(dll_path_)) {
    *error = "rime.dll not found: " + dll_path_;
    return false;
  }
  if (dll_path_.empty() || shared_data_dir_.empty()) {
    *error = "engine not found: no AUTOIME_RIME_DLL, no <module_dir>\\rime.dll, "
             "and no registry WeaselRoot";
    return false;
  }
  module_ = LoadLibraryW(Utf8ToUtf16(dll_path_).c_str());
  if (!module_) {
    char msg[128];
    snprintf(msg, sizeof(msg), "LoadLibrary failed (GetLastError=%lu)",
             GetLastError());
    *error = std::string(msg) + ": " + dll_path_;
    return false;
  }
  using GetApiFn = RimeApi* (*)(void);
  auto get_api = reinterpret_cast<GetApiFn>(GetProcAddress(module_,
                                                           "rime_get_api"));
  if (!get_api || !(api_ = get_api()) || !RIME_PROVIDED(api_, setup) ||
      !RIME_PROVIDED(api_, initialize) ||
      !RIME_PROVIDED(api_, start_maintenance) ||
      !RIME_PROVIDED(api_, join_maintenance_thread) ||
      !RIME_PROVIDED(api_, create_session) ||
      !RIME_PROVIDED(api_, destroy_session) ||
      !RIME_PROVIDED(api_, process_key) ||
      !RIME_PROVIDED(api_, get_commit) || !RIME_PROVIDED(api_, free_commit) ||
      !RIME_PROVIDED(api_, get_context) ||
      !RIME_PROVIDED(api_, free_context) ||
      !RIME_PROVIDED(api_, clear_composition) ||
      !RIME_PROVIDED(api_, select_candidate)) {
    *error = "rime_get_api unavailable or RimeApi too old";
    return false;
  }
  return true;
}

// Pins AutoIME's schema list in the private user dir. A file the user owns
// (no AutoIME marker) is left untouched.
void RimeEngine::WriteDefaultCustomYaml() const {
  const std::string custom = JoinPath(user_data_dir_, "default.custom.yaml");
  std::string wanted =
      "# AutoIME (PLAN-070): pinned schema list with Luna fallback\n"
      "patch:\n"
      "  schema_list:\n"
      "    - schema: " + schema_ + "\n";
  if (schema_ != "luna_pinyin_simp")
    wanted += "    - schema: luna_pinyin_simp\n";
  std::string existing;
  {
    FILE* f = _wfopen(Utf8ToUtf16(custom).c_str(), L"rb");
    if (f) {
      char buffer[4096];
      const size_t n = std::fread(buffer, 1, sizeof(buffer), f);
      existing.assign(buffer, n);
      std::fclose(f);
    }
  }
  if (!existing.empty() && existing.find("# AutoIME") != 0) return;
  // Rewriting an identical file gives it a new time, which librime's build
  // info takes as "every schema changed" and rebuilds every prism.
  if (existing == wanted) return;
  FILE* f = _wfopen(Utf8ToUtf16(custom).c_str(), L"wb");
  if (!f) return;
  std::fwrite(wanted.data(), 1, wanted.size(), f);
  std::fclose(f);
}

// 0 = no maintenance, 1 = non-full, 2 = full (see rime_engine.h).
int RimeEngine::LastMaintenance() const { return last_maintenance_.load(); }

bool RimeEngine::InitializeAndMaintain(int maintenance) {
  if (!api_) return false;
  CreateDirectoryW(Utf8ToUtf16(user_data_dir_).c_str(), nullptr);
  WriteDefaultCustomYaml();
  RIME_STRUCT(RimeTraits, traits);
  traits.shared_data_dir = shared_data_dir_.c_str();
  traits.user_data_dir = user_data_dir_.c_str();
  traits.distribution_name = "AutoIME";
  traits.distribution_code_name = "autoime-ime";
  traits.distribution_version = "0.1.0";
  traits.app_name = "rime.autoime";
  api_->set_notification_handler(nullptr, nullptr);
  // Optional librime info log, for diagnosing deploy cost: the directory.
  if (const char* log_dir = std::getenv("AUTOIME_RIME_LOG_DIR")) {
    traits.min_log_level = 0;
    traits.log_dir = log_dir;
  }
  api_->setup(&traits);
  api_->initialize(&traits);
  const ULONGLONG start = GetTickCount64();
  if (maintenance == kMaintenanceFull) api_->start_maintenance(True);
  else if (maintenance == kMaintenanceNonFull) api_->start_maintenance(False);
  if (api_->is_maintenance_mode()) api_->join_maintenance_thread();
  last_maintenance_.store(maintenance);
  // Structural timing only (PLAN-003 review F5): shows whether a redeploy
  // recompiled dictionaries or found the build output current.
  ImeLog("maintenance mode=%d ms=%llu", maintenance,
         static_cast<unsigned long long>(GetTickCount64() - start));
  return true;
}

std::string RimeEngine::RimeVersion() const {
  return (api_ && RIME_PROVIDED(api_, get_version) && api_->get_version())
             ? api_->get_version()
             : std::string();
}

void RimeEngine::FinalizeEngine() {
  // Redeploy may update files at the same installed path. Recheck them lazily.
  offline_lookup_ = {};
  literal_compositions_.clear();
  adapter_commits_.clear();
  segment_sessions_.clear();
  segment_commits_.clear();
  snapshot_versions_.clear();
  neural_contexts_.ClearAll();
  if (api_) {
    ++session_epoch_;
    api_->finalize();
  }
}

bool RimeEngine::ValidateSchema(const std::string& expected,
                                std::string* actual) {
  if (!api_ || !RIME_PROVIDED(api_, get_status)) return false;
  const RimeSessionId session = api_->create_session();
  if (!session) return false;
  // Validate the named schema itself, independent of the user's previous
  // explicit selection (which is preserved for the runtime sessions).
  if (RIME_PROVIDED(api_, select_schema))
    api_->select_schema(session, expected.c_str());
  std::string id, name;
  RIME_STRUCT(RimeStatus, status);
  if (api_->get_status(session, &status)) {
    if (status.schema_id) id = status.schema_id;
    if (status.schema_name) name = status.schema_name;
    api_->free_status(&status);
  }
  // A schema whose YAML failed to parse still reports its declared id (with
  // the display name falling back to the id), and a stale compiled artifact
  // can keep working. Require both an effective display name and a functional
  // composition probe before declaring the deployed set usable.
  bool functional = false;
  const char* probe = "nihao";
  for (const char* p = probe; *p; ++p) api_->process_key(session, *p, 0);
  RIME_STRUCT(RimeContext, ctx);
  if (api_->get_context(session, &ctx)) {
    functional = ctx.menu.num_candidates > 0 && ctx.menu.candidates &&
                 ctx.menu.candidates[0].text &&
                 ctx.menu.candidates[0].text[0] != '\0';
    api_->free_context(&ctx);
  }
  if (functional && expected == "autoime_pinyin" &&
      RIME_PROVIDED(api_, schema_open) && RIME_PROVIDED(api_, config_get_string) &&
      RIME_PROVIDED(api_, config_close)) {
    RimeConfig config{};
    if (api_->schema_open(expected.c_str(), &config)) {
      char setting[32]{};
      const bool needs_segment = api_->config_get_string(
          &config, "autoime_segment/key", setting, sizeof(setting)) != False;
      api_->config_close(&config);
      if (needs_segment) functional = SegmentQuery(session, "ready") == "ok";
    }
  }
  api_->clear_composition(session);
  api_->destroy_session(session);
  if (actual) *actual = id;
  ImeLog("schema validation id=%s name=%s expected=%s functional=%d",
         id.c_str(), name.c_str(), expected.c_str(), functional ? 1 : 0);
  return id == expected && !name.empty() && name != id && functional;
}

void RimeEngine::CommitResources() {
  if (!resources_dir_.empty()) deployment::Commit(user_data_dir_);
}

bool RimeEngine::RollbackResources() {
  if (resources_dir_.empty()) return false;
  std::string detail;
  const bool restored = deployment::Rollback(user_data_dir_, &detail);
  deployment_detail_ += " | " + detail;
  return restored;
}

RimeEngine::~RimeEngine() {
  if (worker_.joinable()) worker_.join();
}

void RimeEngine::StartAsync() {
  if (remote_) {
    // PLAN-078 T-03: connecting to (or starting) the owner is retryable. A
    // failed attempt leaves the engine not-ready so the host keeps typing and
    // the next attempt can reconnect; the client never becomes an owner.
    std::lock_guard<std::mutex> guard(start_mutex_);
    if (worker_.joinable()) {
      if (!finished_.load()) return;  // a previous attempt is still running
      worker_.join();
    }
    started_.store(true);
    finished_.store(false);
    worker_ = std::thread([this] {
      std::string error;
      if (!EnsureReady(&error))
        ImeLog("async shared-engine connect failed: %s", error.c_str());
      finished_.store(true);
    });
    return;
  }
  bool expected = false;
  if (!started_.compare_exchange_strong(expected, true)) return;
  worker_ = std::thread([this] {
    std::string error;
    if (!EnsureReady(&error))
      ImeLog("async engine initialization failed: %s", error.c_str());
  });
}

void RimeEngine::Shutdown() {
  if (remote_) {
    // The owner is shared by every host of this user: disconnecting our client
    // must not finalize it. Idle exit or an explicit owner shutdown owns that.
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (client_) {
      client_->Close();
      client_.reset();
    }
    ready_.store(false);
    finished_.store(true);
    if (worker_.joinable()) worker_.join();
    return;
  }
  if (worker_.joinable()) worker_.join();
  std::lock_guard<std::mutex> guard(init_mutex_);
  FinalizeEngine();
  ready_.store(false);
}

bool RimeEngine::EnsureReady(std::string* error) {
  if (remote_) return EnsureRemoteReady(error);
  std::lock_guard<std::mutex> guard(init_mutex_);
  if (finished_.load()) return ready_.load();
  if (!LoadDll(error)) {
    finished_.store(true);
    diag::Failure("engine", E_FAIL);
    return false;
  }
  user_data_dir_ =
      user_override_.empty() ? deployment::DefaultUserDir() : user_override_;
  CreateDirectoryW(Utf8ToUtf16(user_data_dir_).c_str(), nullptr);
  resources_dir_ = resources_override_;
  if (resources_dir_.empty() && !module_dir_.empty())
    resources_dir_ = deployment::ResolveResourcesDir(module_dir_);

  // Hold the cross-process deployment gate across Prepare + compile + commit:
  // two hosts cold-starting together must compile the dictionaries only once.
  deployment::DeployLock deploy_lock;
  const ULONGLONG prepare_start = GetTickCount64();
  bool resources_ok = false;
  deployment::Status st;
  if (!resources_dir_.empty()) {
    st = deployment::Prepare(resources_dir_, user_data_dir_);
    resources_ok = st.ok;
    deployment_version_ = st.version;
    deployment_detail_ = st.detail;
    grammar_state_ = st.grammar_state;
    grammar_detail_ = st.grammar_detail;
    ImeLog("deploy resources=%s version=%s copied=%d unchanged=%d ms=%llu "
           "detail=%s",
           resources_dir_.c_str(), st.version.c_str(), st.copied ? 1 : 0,
           st.unchanged ? 1 : 0,
           static_cast<unsigned long long>(GetTickCount64() - prepare_start),
           st.detail.c_str());
    diag::Event("deploy", st.ok ? (st.unchanged ? "unchanged" : "prepared")
                                : "failed");
  } else {
    deployment_detail_ = "no resources directory (Luna fallback)";
    diag::Event("deploy", "no_resources");
  }

  // A failed/unusable resource set that ends on the Luna schema is a FALLBACK,
  // never a success: callers (manager transaction, deploy CLI) must report it
  // as a failure or a named retry state (PLAN-072 T-03).
  schema_ = resources_ok ? "autoime_pinyin" : "luna_pinyin_simp";
  if (!resources_ok) fallback_.store(true);
  const std::string env_schema = EnvOr("AUTOIME_RIME_SCHEMA", "");
  if (!env_schema.empty()) schema_ = env_schema;

  // PLAN-003 review F5: the build stamp says whether every input of the
  // compiled dictionaries is what the last successful maintenance saw. If
  // so, a full maintenance is redundant and a non-full one is enough (it
  // still lets librime detect a changed main schema). Anything else - a
  // stale or missing stamp: upgraded install, edited table, new shared
  // data, wiped output - runs the full maintenance as before.
  bool light = false;
  bool stamp_current = false;  // the stamp already names this exact state
  if (resources_ok && st.unchanged) {
    light = stamp_current = deployment::CheckBuildStamp(
        user_data_dir_, shared_data_dir_, RimeVersion().c_str()) ==
                                deployment::kStampMatch;
  }
  if (!InitializeAndMaintain(light ? kMaintenanceNonFull : kMaintenanceFull)) {
    finished_.store(true);
    deployment_detail_ += " | initialize failed";
    return false;
  }
  std::string actual;
  const ULONGLONG validate_start = GetTickCount64();
  bool validated = ValidateSchema(schema_, &actual);
  if (!validated && light) {
    // The stamp vouched for a build that does not work: do not trust it.
    ImeLog("stamped build failed validation; running full maintenance");
    FinalizeEngine();
    validated = InitializeAndMaintain(kMaintenanceFull) &&
                ValidateSchema(schema_, &actual);
    stamp_current = false;
  }
  if (validated) {
    ImeLog("schema validate ms=%llu",
           static_cast<unsigned long long>(GetTickCount64() - validate_start));
    if (resources_ok) {
      CommitResources();
      if (!stamp_current)
        deployment::WriteBuildStamp(user_data_dir_, shared_data_dir_,
                                    RimeVersion().c_str());
    }
    ready_.store(true);
    diag::Event("engine", "ready");
  } else {
    // 1. Restore the last known-good resource set and retry once. Finalize
    // first so the compile output is no longer mapped and can be dropped.
    FinalizeEngine();
    RollbackResources();
    if (InitializeAndMaintain(kMaintenanceFull) && ValidateSchema(schema_, &actual)) {
      ready_.store(true);
      diag::Event("engine", "ready_after_rollback");
    } else {
      // 2. Last resort: Luna schema shipped with Weasel (no AutoIME data).
      schema_ = "luna_pinyin_simp";
      schema_override_ = "luna_pinyin_simp";
      fallback_.store(true);
      FinalizeEngine();
      if (InitializeAndMaintain(kMaintenanceFull) && ValidateSchema(schema_, &actual)) {
        ready_.store(true);
        diag::Event("engine", "ready_luna");
      } else {
        disabled_.store(true);
        ready_.store(false);
        FinalizeEngine();
        diag::Event("engine", "disabled");
        if (error) *error = "engine disabled: no usable schema";
      }
    }
  }
  if (ready_.load()) ReadSegmentBinding();
  finished_.store(true);
  return ready_.load();
}

bool RimeEngine::Redeploy(std::string* error) {
  // A not-yet-initialized local engine is simply started by the EnsureReady
  // below (headless tools start librime lazily; PLAN-003 review F5).
  if (remote_) return false;
  if (api_) {
    std::lock_guard<std::mutex> guard(init_mutex_);
    FinalizeEngine();
    ready_.store(false);
    finished_.store(false);
    started_.store(false);
    disabled_.store(false);
    fallback_.store(false);
  }
  return EnsureReady(error);
}

bool RimeEngine::ResolvePaths(std::string* error) {
  user_data_dir_ =
      user_override_.empty() ? deployment::DefaultUserDir() : user_override_;
  CreateDirectoryW(Utf8ToUtf16(user_data_dir_).c_str(), nullptr);
  resources_dir_ = resources_override_;
  if (resources_dir_.empty() && !module_dir_.empty())
    resources_dir_ = deployment::ResolveResourcesDir(module_dir_);
  if (resources_dir_.empty()) {
    if (error) *error = "no resources directory for the shared engine owner";
    return false;
  }
  return true;
}

bool RimeEngine::ResolveOwnerExe(std::string* path) {
  if (!engine_exe_override_.empty()) {
    *path = engine_exe_override_;
    return true;
  }
  const std::string env = EnvOr("AUTOIME_ENGINE_EXE", "");
  if (!env.empty()) {
    *path = env;
    return true;
  }
  if (!module_dir_.empty()) {
    const std::string candidate = JoinPath(module_dir_, "autoime_engine.exe");
    if (FileExists(candidate)) {
      *path = candidate;
      return true;
    }
  }
  return false;
}

bool RimeEngine::StartOwner(const std::string& exe, std::string* error) {
  std::string command = "\"" + exe + "\" --serve --resources-dir \"" +
                        resources_dir_ + "\" --user-data-dir \"" +
                        user_data_dir_ + "\" --idle-exit-ms 600000";
  if (!remote_instance_.empty())
    command += " --instance \"" + remote_instance_ + "\"";
  const std::wstring wide_command = Utf8ToUtf16(command);
  STARTUPINFOW si = {sizeof(si)};
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi = {};
  std::vector<wchar_t> mutable_command(wide_command.begin(),
                                       wide_command.end());
  mutable_command.push_back(0);
  if (!CreateProcessW(Utf8ToUtf16(exe).c_str(), mutable_command.data(), nullptr,
                      nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
                      &pi)) {
    char buf[128];
    snprintf(buf, sizeof(buf),
             "CreateProcess(autoime_engine.exe) failed (GetLastError=%lu)",
             GetLastError());
    if (error) *error = buf;
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  ImeLog("shared engine owner started: %s", exe.c_str());
  diag::Event("engine", "owner_started");
  return true;
}

bool RimeEngine::RemoteFailed(const std::string& what, const std::string& error) {
  ImeLog("shared engine %s failed: %s", what.c_str(), error.c_str());
  diag::Event("engine", "remote_lost");
  ready_.store(false);
  return false;
}

// Connect to the per-user owner, starting it when nobody serves the pipe yet.
// The wait covers the first deployment (dictionary compilation happens in the
// owner, so the client never waits on a half-written data set).
bool RimeEngine::EnsureRemoteReady(std::string* error) {
  std::lock_guard<std::mutex> guard(init_mutex_);
  {
    std::lock_guard<std::mutex> client_guard(client_mutex_);
    if (client_ && client_->connected()) {
      ready_.store(true);
      return true;
    }
  }
  if (!ResolvePaths(error)) {
    finished_.store(true);
    return false;
  }
  // One owner per user data root: an alternate/isolated root gets its own
  // deterministic instance so it cannot attach to the default profile's owner.
  if (remote_instance_.empty()) {
    std::string derived;
    if (autoime::ProfileInstanceForUserDir(user_data_dir_, &derived, nullptr)) {
      remote_instance_ = derived;
    }
  }
  std::string owner_exe;
  const bool have_owner_exe = ResolveOwnerExe(&owner_exe);
  std::string connect_error;
  std::wstring pipe_name;
  if (!autoime::UserPipeName(remote_instance_, &pipe_name, &connect_error)) {
    if (error) *error = connect_error;
    finished_.store(true);
    return false;
  }
  std::lock_guard<std::mutex> client_guard(client_mutex_);
  client_.reset(new autoime::EngineClient());
  bool connected = client_->Connect(&connect_error, 200, pipe_name);
  if (!connected) {
    if (!have_owner_exe) {
      if (error)
        *error = "no running engine owner and no autoime_engine.exe: " +
                 connect_error;
      client_.reset();
      finished_.store(true);
      return false;
    }
    if (!StartOwner(owner_exe, error)) {
      client_.reset();
      finished_.store(true);
      return false;
    }
    for (int attempt = 0; attempt < 240 && !connected; ++attempt) {
      if (client_->Connect(&connect_error, 100, pipe_name)) {
        connected = true;
        break;
      }
      Sleep(100);
    }
  }
  if (!connected) {
    if (error) *error = "engine owner did not become reachable: " + connect_error;
    client_.reset();
    finished_.store(true);
    return false;
  }
  if (!client_->Hello(&connect_error)) {
    if (error) *error = connect_error;
    client_.reset();
    finished_.store(true);
    return false;
  }
  deployment_version_ = client_->resources_version();
  deployment_detail_ = "shared engine owner (" + client_->engine_version() + ")";
  schema_ = "autoime_pinyin";
  ready_.store(true);
  finished_.store(true);
  ImeLog("shared engine ready: owner=%s resources=%s user=%s",
         client_->engine_version().c_str(),
         client_->resources_version().c_str(),
         client_->user_data_dir().c_str());
  diag::Event("engine", "remote_ready");
  return true;
}

bool RimeEngine::ShutdownOwner(std::string* error) {
  if (!remote_) return false;
  std::lock_guard<std::mutex> guard(client_mutex_);
  if (!client_ || !client_->connected()) {
    if (error) *error = "shared engine owner not connected";
    return false;
  }
  const bool ok = client_->Shutdown(error);
  ready_.store(false);
  finished_.store(true);
  client_.reset();
  return ok;
}

bool RimeEngine::ConfirmCommit(uintptr_t session, uint64_t token, bool accepted) {
  if (!remote_) {
    if (!token) return true;
    const auto pending = segment_commits_.find(session);
    if (pending == segment_commits_.end() || pending->second.token != token ||
        !pending->second.delivered) return false;
    SegmentCommit result = std::move(pending->second);
    segment_commits_.erase(pending);
    if (!accepted) return true;
    if (GetTickCount64() >= result.expires) return false;
    const auto& word = result.word;
    return SegmentQuery(session, "learn\t" + word.reading + '\t' + word.text) == "ok";
  }
  std::lock_guard<std::mutex> guard(client_mutex_);
  if (!client_ || !client_->connected()) return false;
  std::string error;
  if (!client_->Confirm(static_cast<uint64_t>(session), &error, token, accepted))
    return error.empty() ? false : RemoteFailed("confirm", error);
  return true;
}

bool RimeEngine::ForgetCommit(uintptr_t session,
                              const std::string& text_utf8) {
  if (!remote_) return true;
  std::lock_guard<std::mutex> guard(client_mutex_);
  if (!client_ || !client_->connected()) return false;
  std::string error;
  if (!client_->Forget(static_cast<uint64_t>(session), "", text_utf8, &error))
    return RemoteFailed("forget", error);
  return true;
}

bool RimeEngine::ToggleProgrammerMode() {
  std::lock_guard<std::mutex> guard(client_mutex_);
  std::string error;
  return client_ && client_->connected() && client_->ToggleProgrammerMode(&error);
}

bool RimeEngine::LookupOffline(autoime::LookupKind kind, const std::string& code,
                               uint32_t page, std::vector<std::wstring>* items,
                               bool* more) {
  items->clear();
  *more = false;
  if (remote_) {
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected())
      return RemoteFailed("offline_lookup", "not connected");
    if (client_->LookupOffline(kind, code, page, items, more)) return true;
    // A missing dictionary is local to the panel. Only transport loss should
    // trigger the ordinary bounded owner reconnect on the next request.
    if (!client_->connected()) return RemoteFailed("offline_lookup", "disconnected");
    return false;
  }
  std::lock_guard<std::mutex> guard(init_mutex_);
  return ready_.load() && offline_lookup_.Lookup(shared_data_dir_, api_, kind,
                                                  code, page, items, more);
}

bool RimeEngine::EnglishCandidates(const std::string& prefix, uint32_t page,
                                   std::vector<std::wstring>* words, bool* more,
                                   uint64_t* revision, std::vector<uint8_t>* sources) {
  if (!remote_) return false;
  std::lock_guard<std::mutex> guard(client_mutex_);
  std::string error;
  return client_ && client_->connected() &&
         client_->EnglishCandidates(prefix, page, words, more, &error, revision,
                                    sources);
}

bool RimeEngine::VocabularyObserve(const std::string& word, uint64_t event_id,
                                   autoime::VocabularyObservation* out) {
  if (!remote_) return false;
  std::lock_guard<std::mutex> guard(client_mutex_);
  std::string error;
  return client_ && client_->connected() &&
         client_->VocabularyObserve(word, event_id, out, &error);
}

bool RimeEngine::VocabularyConfirm(const std::string& word,
                                   const std::string& query, uint64_t revision,
                                   uint64_t confirmation_id,
                                   autoime::VocabularyConfirmation* out) {
  if (!remote_) return false;
  std::lock_guard<std::mutex> guard(client_mutex_);
  std::string error;
  return client_ && client_->connected() &&
         client_->VocabularyConfirm(word, query, revision, confirmation_id,
                                    out, &error);
}

bool RimeEngine::ProgrammingVocabularySupported() {
  if (!remote_) return false;
  std::lock_guard<std::mutex> guard(client_mutex_);
  return client_ && client_->connected() &&
         client_->programming_vocabulary_supported();
}

bool RimeEngine::SetEmojiFavorite(const std::string& id, bool add, std::string* saved) {
  std::lock_guard<std::mutex> guard(client_mutex_);
  return client_ && client_->connected() && client_->SetEmojiFavorite(id, add, saved);
}

bool RimeEngine::OpenUi(int kind) {
  if (!remote_) return false;
  std::lock_guard<std::mutex> guard(client_mutex_);
  if (!client_ || !client_->connected()) return false;
  std::string error;
  if (!client_->OpenUi(kind, &error)) return RemoteFailed("open_ui", error);
  return true;
}

void RimeEngine::AttachClient(std::unique_ptr<autoime::EngineClient> client) {
  remote_ = true;
  std::lock_guard<std::mutex> guard(client_mutex_);
  deployment_detail_ = "shared engine owner (" + client->engine_version() + ")";
  client_ = std::move(client);
  ready_.store(true);
  finished_.store(true);
}

namespace {

bool ReadUtf8File(const std::string& path, std::string* out) {
  const std::wstring wide = Utf8ToUtf16(path);
  HANDLE h = CreateFileW(wide.c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  out->clear();
  char buffer[4096];
  DWORD n = 0;
  BOOL read = FALSE;
  while ((read = ReadFile(h, buffer, sizeof(buffer), &n, nullptr)) && n > 0)
    out->append(buffer, n);
  CloseHandle(h);
  return read != FALSE;
}

// One verification row: ("present"|"absent") TAB code TAB text (UTF-8).
struct VerifyRow {
  bool present = true;
  std::string code;
  std::wstring text;
};

bool LoadVerifyRows(const std::string& path, std::vector<VerifyRow>* rows,
                    std::string* error) {
  std::string body;
  if (!ReadUtf8File(path, &body)) {
    *error = "verification file unreadable";
    return false;
  }
  size_t pos = 0;
  while (pos < body.size()) {
    const size_t nl = body.find('\n', pos);
    std::string line = body.substr(pos, nl == std::string::npos ? std::string::npos
                                                               : nl - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) {
      const size_t t1 = line.find('\t');
      const size_t t2 = t1 == std::string::npos ? std::string::npos
                                                : line.find('\t', t1 + 1);
      if (t1 == std::string::npos || t2 == std::string::npos) {
        *error = "malformed verification row";
        return false;
      }
      VerifyRow row;
      const std::string mode = line.substr(0, t1);
      row.present = mode == "present";
      if (!row.present && mode != "absent") {
        *error = "unknown verification mode";
        return false;
      }
      row.code = line.substr(t1 + 1, t2 - t1 - 1);
      row.text = Utf8ToUtf16(line.substr(t2 + 1));
      if (row.code.empty() || row.text.empty()) {
        *error = "empty verification row";
        return false;
      }
      rows->push_back(row);
    }
    if (nl == std::string::npos) break;
    pos = nl + 1;
  }
  return true;
}

}  // namespace

// A NEW engine session must see (present) or not see (absent) the phrase after
// typing its code. This is the "new session loaded the right schema and the
// phrase is visible" oracle; fallback/disabled states never report success.
bool RimeEngine::VerifyPhrases(const std::string& verify_file,
                               std::string* error, bool literal_text) {
  std::vector<VerifyRow> rows;
  if (!LoadVerifyRows(verify_file, &rows, error)) return false;
  if (rows.empty()) return true;
  for (const VerifyRow& row : rows) {
    const uintptr_t session = CreateSession();
    if (!session) {
      *error = "cannot create verification session";
      return false;
    }
    // Terms allow any UTF-8 text. Inspect the compiled literal candidate
    // before the display filter applies the user's simplification preference.
    if (literal_text) SetOption(session, "simplification", false);
    for (char c : row.code) {
      ProcessKey(session, static_cast<unsigned char>(c), 0);
    }
    // R-02 repair: the new-session oracle must cover EVERY page of the code's
    // candidate list, not only the visible page. librime exposes one page per
    // context read, so walk the pages with the Page_Down keysym (the IME routes
    // VK_NEXT to 0xff56) and collect each page's candidates.
    bool found = false;
    bool cancelled = false;
    for (int page = 0; page < 20 && !cancelled; ++page) {
      RimeEngine::Snapshot snap;
      if (!GetContext(session, &snap)) break;
      for (const std::wstring& candidate : snap.candidates) {
        if (std::getenv("AUTOIME_DEBUG_VERIFY")) {
          std::fprintf(stderr, "verify candidate p%d: %s\n", page,
                       Utf16ToUtf8(candidate).c_str());
        }
        if (candidate == row.text) {
          found = true;
          cancelled = true;
          break;
        }
      }
      if (cancelled || snap.is_last_page) break;
      if (!ProcessKey(session, 0xff56, 0)) break;  // XK_Page_Down
    }
    ClearComposition(session);
    DestroySession(session);
    if (found != row.present) {
      *error = row.present ? "verification failed: phrase not visible"
                           : "verification failed: phrase still visible";
      return false;
    }
  }
  return true;
}

uintptr_t RimeEngine::CreateSession() {
  if (remote_) {
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return 0;
    uint64_t session = 0;
    std::string error;
    if (!client_->CreateSession(&session, &error)) {
      RemoteFailed("create_session", error);
      return 0;
    }
    return static_cast<uintptr_t>(session);
  }
  if (!ready_.load() || !api_) return 0;
  const uintptr_t session = api_->create_session();
  if (session && !schema_override_.empty() &&
      RIME_PROVIDED(api_, select_schema))
    api_->select_schema(session, schema_override_.c_str());
  return session;
}

void RimeEngine::DestroySession(uintptr_t session) {
  if (remote_) {
    if (!session) return;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return;
    std::string error;
    client_->DestroySession(static_cast<uint64_t>(session), &error);
    return;
  }
  literal_compositions_.erase(session);
  adapter_commits_.erase(session);
  segment_sessions_.erase(session);
  segment_commits_.erase(session);
  snapshot_versions_.erase(session);
  neural_contexts_.Clear(session);
  if (api_ && session) api_->destroy_session(session);
}

bool RimeEngine::ProcessKey(uintptr_t session, int keysym, int modifiers) {
  if (remote_) {
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected())
      return RemoteFailed("key", "not connected");
    bool consumed = false;
    std::string error;
    if (!client_->Key(static_cast<uint64_t>(session), keysym, modifiers,
                      &consumed, &error)) {
      return RemoteFailed("key", error);
    }
    return consumed;
  }
  if (!api_ || !session) return false;
  snapshot_versions_.erase(session);
  segment_commits_.erase(session);
  if (keysym == segment_key_ && (modifiers == 0 ||
      (keysym == '|' && modifiers == 1)) && ToggleSegment(session)) {
    return true;
  }
  const auto segment = segment_sessions_.find(session);
  if (segment != segment_sessions_.end()) {
    SegmentSession& state = segment->second;
    if (keysym == 0xff1b) {  // Escape.
      EndSegment(session, true);
      return true;
    }
    if (keysym == 0xff0d) {  // Enter commits raw input after the locked prefix.
      std::string text;
      for (const SegmentPart& part : state.parts) text += part.display;
      const char* raw = api_->get_input(session);
      if (raw && std::strlen(raw) >= state.locked_end())
        text += raw + state.locked_end();
      EndSegment(session, true);
      if (!text.empty()) literal_compositions_[session] = {std::move(text), 0, true};
      return true;
    }
    if (keysym == ' ' && modifiers == 0) {
      RIME_STRUCT(RimeContext, context);
      if (!api_->get_context(session, &context)) return false;
      const int index = context.menu.highlighted_candidate_index;
      api_->free_context(&context);
      return index >= 0 && SelectSegmentCandidate(session, static_cast<size_t>(index));
    }
    if (keysym >= '1' && keysym <= '9' && modifiers == 0) {
      return SelectSegmentCandidate(session, static_cast<size_t>(keysym - '1'));
    }
    const size_t caret = api_->get_caret_pos(session);
    const size_t locked = state.locked_end();
    if (locked && keysym == 0xff08 && caret == locked) {
      state.parts.pop_back();
      state.local_end = 0;
      api_->set_option(session, kLocalSegmentOption, False);
      api_->set_caret_pos(session, state.locked_end());
      const char* raw = api_->get_input(session);
      if (raw) api_->set_caret_pos(session, std::strlen(raw));
      if (state.parts.empty()) EndSegment(session, false);
      return true;
    }
    if (locked && (keysym == 0xff50 || (keysym == 0xff51 && caret == locked))) {
      if (state.local_end) ToggleSegment(session);
      api_->set_caret_pos(session, locked);
      return true;
    }
    const bool edit_raw = (keysym >= 'A' && keysym <= 'z' &&
        IsAsciiLetter(static_cast<unsigned char>(keysym))) || keysym == '\'' ||
        keysym == 0xff08 || keysym == 0xffff || keysym == 0xff09 ||
        (keysym >= 0xff50 && keysym <= 0xff53) || keysym == 0xff57;
    if (edit_raw && state.local_end) {
      ToggleSegment(session);
      api_->set_caret_pos(session, caret);
    }
    if ((keysym == 0xff08 || keysym == 0xffff) && (modifiers & ~1) == 0) {
      if (keysym == 0xff08 && caret <= locked) return true;
      const char* input = api_->get_input(session);
      std::string raw = input ? input : "";
      const size_t at = keysym == 0xff08 ? caret - 1 : caret;
      if (at >= raw.size()) return true;
      raw.erase(at, 1);
      if (!api_->set_input(session, raw.c_str())) return false;
      api_->set_caret_pos(session, at);
      if (raw.empty()) EndSegment(session, false);
      return true;
    }
    const bool symbol = keysym > ' ' && keysym <= '~' &&
        !IsAsciiLetter(static_cast<unsigned char>(keysym)) && keysym != '\'' &&
        (modifiers & ~1) == 0;
    if (symbol && segment_sessions_.count(session)) {
      RIME_STRUCT(RimeContext, context);
      if (!api_->get_context(session, &context)) return false;
      const bool page_forward = keysym == '.' || keysym == '=';
      const bool page_backward = keysym == '-' ||
          (keysym == ',' && context.menu.page_no > 0);
      const bool page = context.menu.num_candidates > 0 && (page_forward || page_backward);
      std::string text = context.commit_text_preview ? context.commit_text_preview : "";
      api_->free_context(&context);
      if (page) {
        api_->process_key(session, page_forward ? 0xff56 : 0xff55, 0);
        return true;
      }
      // Commit the preview and ordinary punctuation without invoking Rime's
      // composition commit notifier for the assembled word.
      EndSegment(session, true);
      const bool eaten = ProcessKey(session, keysym, modifiers);
      bool has_symbol = false;
      text += TakeCommit(session, &has_symbol);
      if (!text.empty()) literal_compositions_[session] = {std::move(text), 0, true};
      return eaten;
    }
    const bool eaten = api_->process_key(session, keysym, modifiers) != 0;
    const char* remaining = api_->get_input(session);
    if (!remaining || !*remaining) EndSegment(session, false);
    return eaten;
  }
  // Shift produces the printable keysym. Other modifiers belong to shortcuts.
  if ((modifiers & ~1) == 0) {
    auto literal = literal_compositions_.find(session);
    if (literal != literal_compositions_.end() && !literal->second.committed)
      return ProcessLiteralKey(session, literal->second, keysym);
    if (IsTokenSeparator(keysym) && StartLiteralComposition(session, keysym))
      return true;
  }
  if (api_->process_key(session, keysym, modifiers)) return true;
  // PLAN-004 F1: the key reached librime and was declined while English
  // punctuation is on: librime committed the running composition and dropped
  // the key itself (librime 1.13.1: with `ascii_punct` its punctuator steps
  // aside in half width and the editor only commits). Commit the typed
  // character here so the document gets both, through the normal commit path
  // - the host never has to insert it and the router needs no special case.
  return SupplyEnglishPunctuation(session, keysym, modifiers);
}

void RimeEngine::ReadSegmentBinding() {
  segment_key_ = 0xff09;
  if (!api_ || !RIME_PROVIDED(api_, schema_open) ||
      !RIME_PROVIDED(api_, config_get_string) || !RIME_PROVIDED(api_, config_close))
    return;
  RimeConfig config{};
  if (!api_->schema_open("autoime_pinyin", &config)) return;
  char value[32]{};
  if (api_->config_get_string(&config, "autoime_segment/key", value, sizeof(value)) &&
      std::strcmp(value, "|") == 0) {
    segment_key_ = '|';
  }
  api_->config_close(&config);
}

std::string RimeEngine::SegmentQuery(uintptr_t session,
                                    const std::string& request) {
  if (!RIME_PROVIDED(api_, get_property) || !RIME_PROVIDED(api_, set_property))
    return {};
  api_->set_property(session, kSegmentRequest, request.c_str());
  api_->set_property(session, kSegmentResult, "");
  const bool consumed = api_->process_key(session, kSegmentQueryKey, kSegmentQueryModifiers) != False;
  char result[16384]{};
  if (consumed) api_->get_property(session, kSegmentResult, result, sizeof(result) - 1);
  api_->set_property(session, kSegmentRequest, "");
  api_->set_property(session, kSegmentResult, "");
  return consumed ? result : std::string();
}

size_t RimeEngine::SegmentBoundary(uintptr_t session) {
  if (schema_ != "autoime_pinyin" || !RIME_PROVIDED(api_, get_input) ||
      !RIME_PROVIDED(api_, set_input) ||
      !RIME_PROVIDED(api_, set_caret_pos) || !RIME_PROVIDED(api_, get_caret_pos) ||
      !RIME_PROVIDED(api_, get_option) || !RIME_PROVIDED(api_, set_option) ||
      api_->get_option(session, "ascii_mode") || literal_compositions_.count(session)) {
    return 0;
  }
  const char* input = api_->get_input(session);
  if (!input || !*input) return 0;
  return ParseSize(SegmentQuery(session, "boundary"));
}

bool RimeEngine::ToggleSegment(uintptr_t session, uint64_t version) {
  if (remote_) {
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return false;
    bool toggled = false;
    std::string error;
    if (!client_->ToggleSegment(session, version, &toggled, &error))
      return RemoteFailed("segment", error);
    return toggled;
  }
  if (!api_ || !session) return false;
  if (version && snapshot_versions_[session] != version) return false;
  auto found = segment_sessions_.find(session);
  if (found != segment_sessions_.end() && found->second.local_end) {
    snapshot_versions_.erase(session);
    found->second.local_end = 0;
    if (found->second.parts.empty()) {
      EndSegment(session, false);
    } else {
      api_->set_option(session, kLocalSegmentOption, False);
    }
    const char* raw = api_->get_input(session);
    if (raw) api_->set_caret_pos(session, std::strlen(raw));
    return true;
  }
  const size_t end = SegmentBoundary(session);
  if (!end || (found != segment_sessions_.end() && end <= found->second.locked_end()))
    return false;
  snapshot_versions_.erase(session);
  auto [it, inserted] = segment_sessions_.try_emplace(session);
  if (inserted) {
    it->second.auto_commit = api_->get_option(session, "_auto_commit") != False;
    api_->set_option(session, "_auto_commit", False);
    api_->set_option(session, kSegmentSessionOption, True);
  }
  it->second.local_end = end;
  api_->set_option(session, kLocalSegmentOption, True);
  api_->set_caret_pos(session, end);
  return true;
}

void RimeEngine::EndSegment(uintptr_t session, bool clear) {
  const auto found = segment_sessions_.find(session);
  if (found == segment_sessions_.end()) return;
  if (clear) api_->clear_composition(session);
  api_->set_option(session, kLocalSegmentOption, False);
  api_->set_option(session, kSegmentSessionOption, False);
  api_->set_option(session, "_auto_commit", found->second.auto_commit ? True : False);
  segment_sessions_.erase(found);
}

RimeEngine::SegmentPart RimeEngine::SegmentCandidate(uintptr_t session,
                                                   size_t page_index) {
  RIME_STRUCT(RimeContext, context);
  if (!api_->get_context(session, &context)) return {};
  const size_t count = static_cast<size_t>(context.menu.num_candidates);
  if (!context.menu.candidates || page_index >= count) {
    api_->free_context(&context);
    return {};
  }
  const size_t absolute = static_cast<size_t>(context.menu.page_size) *
      context.menu.page_no + page_index;
  SegmentPart part;
  if (const char* display = context.menu.candidates[page_index].text)
    part.display = display;
  api_->free_context(&context);
  const std::string identity = SegmentQuery(session, std::to_string(absolute));
  const size_t first = identity.find('\t');
  if (first == std::string::npos) return {};
  const size_t second = identity.find('\t', first + 1);
  if (second == std::string::npos) return {};
  part.end = ParseSize(identity.substr(0, first));
  part.reading = identity.substr(first + 1, second - first - 1);
  part.text = identity.substr(second + 1);
  return part;
}

bool RimeEngine::SelectSegmentCandidate(uintptr_t session, size_t page_index) {
  auto& segmented = segment_sessions_.at(session);
  SegmentPart part = SegmentCandidate(session, page_index);
  const char* raw = api_->get_input(session);
  const size_t size = raw ? std::strlen(raw) : 0;
  if (part.display.empty() || part.text.empty() || part.reading.empty() ||
      part.end <= segmented.locked_end() || part.end > size ||
      (segmented.local_end && part.end != segmented.local_end) ||
      !RIME_PROVIDED(api_, select_candidate_on_current_page) ||
      !api_->select_candidate_on_current_page(session, page_index)) {
    return false;
  }
  segmented.parts.push_back(std::move(part));
  snapshot_versions_.erase(session);
  if (segmented.locked_end() < size) {
    segmented.local_end = 0;
    api_->set_option(session, kLocalSegmentOption, False);
    return true;
  }
  SegmentPart word;
  for (const auto& piece : segmented.parts) {
    word.display += piece.display;
    word.text += piece.text;
    if (!word.reading.empty()) word.reading += ' ';
    word.reading += piece.reading;
  }
  segment_commits_[session] = SegmentCommit{std::move(word), NextSnapshotVersion(),
                                             GetTickCount64() + 30000};
  EndSegment(session, true);
  return true;
}

bool RimeEngine::SupplyEnglishPunctuation(uintptr_t session, int keysym,
                                          int modifiers) {
  if (!RIME_PROVIDED(api_, get_option)) return false;
  if (api_->get_option(session, "ascii_punct") == False) return false;
  std::string text;
  if (!EnglishPunctuationText(keysym, modifiers, &text)) return false;
  // Take librime's commit of the same key first: both texts belong to one key
  // press and reach the host in order and as one piece.
  // Append: the command line can decline several punctuation keys before it
  // takes one commit, and clearing here dropped the earlier characters.
  std::string& pending = adapter_commits_[session];
  RIME_STRUCT(RimeCommit, commit);
  if (api_->get_commit(session, &commit)) {
    if (commit.text) pending = commit.text;
    api_->free_commit(&commit);
  }
  pending += text;
  return true;
}

bool RimeEngine::StartLiteralComposition(uintptr_t session, int keysym) {
  if (schema_ != "autoime_pinyin" || !RIME_PROVIDED(api_, get_input) ||
      !RIME_PROVIDED(api_, get_caret_pos) || !RIME_PROVIDED(api_, set_input) ||
      !RIME_PROVIDED(api_, set_caret_pos) ||
      !RIME_PROVIDED(api_, get_option) || api_->get_option(session, "ascii_mode"))
    return false;
  const char* input = api_->get_input(session);
  if (!input) return false;
  std::string raw(input);
  if (raw.size() < 2 || api_->get_caret_pos(session) != raw.size() ||
      !std::all_of(raw.begin(), raw.end(), IsAsciiLetter))
    return false;

  RIME_STRUCT(RimeContext, ctx);
  if (!api_->get_context(session, &ctx)) return false;
  // A later candidate page can highlight a Chinese prefix (e.g. 拟 in
  // "nihao"). Let Rime's period-to-Page_Down binding continue paging it.
  if (keysym == '.' && ctx.menu.page_no > 0) {
    api_->free_context(&ctx);
    return false;
  }
  // The visible preedit can add spaces between syllables. A candidate can
  // cover a prefix only, e.g. "auto" -> "啊uto" with the selected span [0,1).
  // Keep compositions with already converted text in Rime.
  bool unconverted = false;
  if (ctx.composition.preedit && ctx.composition.sel_start == 0 &&
      ctx.commit_text_preview) {
    std::string preedit(ctx.composition.preedit);
    const int end = ctx.composition.sel_end;
    size_t covered = 0;
    if (end > 0 && static_cast<size_t>(end) <= preedit.size()) {
      covered = end - std::count(preedit.begin(), preedit.begin() + end, ' ');
    }
    preedit.erase(std::remove(preedit.begin(), preedit.end(), ' '),
                  preedit.end());
    const std::string preview(ctx.commit_text_preview);
    if (preedit == raw && ctx.menu.num_candidates == 0) {
      unconverted = preview == raw;
    } else if (preedit == raw && covered > 0 && covered < raw.size() &&
               ctx.menu.candidates) {
      const std::string tail = raw.substr(covered);
      const size_t prefix_size =
          preview.size() > tail.size() ? preview.size() - tail.size() : 0;
      const bool raw_tail =
          prefix_size && preview.compare(prefix_size, tail.size(), tail) == 0;
      for (int i = 0; raw_tail && i < ctx.menu.num_candidates; ++i) {
        const char* candidate = ctx.menu.candidates[i].text;
        if (!candidate) continue;
        if (preview == candidate) {
          unconverted = false;
          break;
        }
        if (std::strlen(candidate) == prefix_size &&
            preview.compare(0, prefix_size, candidate) == 0) {
          unconverted = true;
        }
      }
    }
  }
  api_->free_context(&ctx);
  if (!unconverted) return false;
  api_->clear_composition(session);
  raw.push_back(static_cast<char>(keysym));
  const size_t caret = raw.size();
  literal_compositions_[session] = {std::move(raw), caret, false};
  return true;
}

bool RimeEngine::ProcessLiteralKey(uintptr_t session,
                                  LiteralComposition& literal, int keysym) {
  switch (keysym) {
    case 0xff1b:  // Escape
      literal_compositions_.erase(session);
      return true;
    case 0xff0d:  // Return
    case ' ':     // Space confirms the raw token like a candidate.
      literal.committed = true;
      return true;
    case 0xff50:  // Home
      literal.caret = 0;
      return true;
    case 0xff57:  // End
      literal.caret = literal.text.size();
      return true;
    case 0xff51:  // Left
      if (literal.caret > 0) --literal.caret;
      return true;
    case 0xff53:  // Right
      if (literal.caret < literal.text.size()) ++literal.caret;
      return true;
    case 0xff08:  // Backspace
      if (literal.caret > 0) literal.text.erase(--literal.caret, 1);
      break;
    case 0xffff:  // Delete
      if (literal.caret < literal.text.size())
        literal.text.erase(literal.caret, 1);
      break;
    default:
      if (keysym <= ' ' || keysym >= 0x7f) return false;
      literal.text.insert(literal.caret++, 1, static_cast<char>(keysym));
      return true;
  }
  if (literal.text.empty()) {
    literal_compositions_.erase(session);
  } else if (std::all_of(literal.text.begin(), literal.text.end(),
                         IsAsciiLetter) &&
             api_->set_input(session, literal.text.c_str())) {
    api_->set_caret_pos(session, literal.caret);
    literal_compositions_.erase(session);
  }
  return true;
}

bool RimeEngine::GetStatus(uintptr_t session, bool* ascii_mode, bool* disabled) {
  if (remote_) {
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return false;
    bool ascii = false;
    bool engine_disabled = false;
    std::string error;
    if (!client_->Status(static_cast<uint64_t>(session), &ascii,
                         &engine_disabled, &error)) {
      return RemoteFailed("status", error);
    }
    if (ascii_mode) *ascii_mode = ascii;
    if (disabled) *disabled = engine_disabled;
    return true;
  }
  if (!api_ || !RIME_PROVIDED(api_, get_status)) return false;
  RIME_STRUCT(RimeStatus, status);
  if (!session || !api_->get_status(session, &status)) return false;
  if (ascii_mode) *ascii_mode = status.is_ascii_mode != 0;
  if (disabled) *disabled = status.is_disabled != 0;
  api_->free_status(&status);
  return true;
}

bool RimeEngine::SetOption(uintptr_t session, const char* option, bool value) {
  if (remote_) {
    if (!session || !option) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return false;
    bool applied = false;
    std::string error;
    // P004-F10: the owner answers with what the engine now reports.
    if (!client_->SetOption(static_cast<uint64_t>(session), option, value,
                            &applied, &error))
      return RemoteFailed("set_option", error);
    return applied;
  }
  if (!api_ || !session || !option || !RIME_PROVIDED(api_, set_option))
    return false;
  if (value && std::strcmp(option, "ascii_mode") == 0 && segment_sessions_.count(session))
    ClearComposition(session);
  snapshot_versions_.erase(session);
  api_->set_option(session, option, value ? True : False);
  // P004-F10: only a value the engine reports back counts as applied; an
  // option this schema does not know stays unchanged and the caller retries.
  if (!RIME_PROVIDED(api_, get_option)) return true;
  return api_->get_option(session, option) == (value ? True : False);
}

bool RimeEngine::GetOption(uintptr_t session, const char* option, bool* value) {
  if (remote_ || !api_ || !session || !option) return false;
  if (!RIME_PROVIDED(api_, get_option)) return false;
  *value = api_->get_option(session, option) != False;
  return true;
}

bool RimeEngine::GetContext(uintptr_t session, Snapshot* out) {
  if (remote_) {
    if (!session) return false;
    autoime::RemoteSnapshot remote_snapshot;
    std::string error;
    {
      std::lock_guard<std::mutex> guard(client_mutex_);
      if (!client_ || !client_->connected())
        return RemoteFailed("context", "not connected");
      if (!client_->Context(static_cast<uint64_t>(session), &remote_snapshot,
                            &error)) {
        return RemoteFailed("context", error);
      }
    }
    *out = Snapshot{};
    out->preedit_utf16 = remote_snapshot.preedit_utf16;
    out->preedit_utf8 = Utf16ToUtf8(remote_snapshot.preedit_utf16);
    out->preedit_cursor = remote_snapshot.preedit_cursor;
    out->preedit_sel_start = remote_snapshot.preedit_sel_start;
    out->preedit_sel_end = remote_snapshot.preedit_sel_end;
    out->is_composing = remote_snapshot.is_composing;
    out->candidates = remote_snapshot.candidates;
    out->labels = remote_snapshot.labels;
    out->comments = remote_snapshot.comments;
    out->highlighted = remote_snapshot.highlighted;
    out->page_no = remote_snapshot.page_no;
    out->is_last_page = remote_snapshot.is_last_page;
    out->select_keys = remote_snapshot.select_keys;
    out->version = remote_snapshot.version;
    out->commit_preview_utf8 = remote_snapshot.commit_preview_utf8;
    out->segment_available = remote_snapshot.segment_available;
    out->segment_local = remote_snapshot.segment_local;
    out->segment_prefix_end = remote_snapshot.segment_prefix_end;
    out->can_forget_highlighted = remote_snapshot.can_forget_highlighted;
    return true;
  }
  if (!api_ || !session) return false;
  uint64_t& version = snapshot_versions_[session];
  if (!version) version = NextSnapshotVersion();
  const auto literal = literal_compositions_.find(session);
  if (literal != literal_compositions_.end() && !literal->second.committed) {
    const LiteralComposition& state = literal->second;
    *out = Snapshot{};
    out->preedit_utf8 = out->commit_preview_utf8 = state.text;
    out->preedit_utf16.assign(state.text.begin(), state.text.end());
    out->preedit_cursor = static_cast<int>(state.caret);
    out->preedit_sel_start = out->preedit_sel_end = out->preedit_cursor;
    out->version = version;
    out->is_composing = true;
    return true;
  }
  RIME_STRUCT(RimeContext, ctx);
  if (!api_->get_context(session, &ctx)) return false;
  *out = Snapshot{};
  if (ctx.composition.preedit) {
    out->preedit_utf8 = ctx.composition.preedit;
    out->preedit_utf16 = Utf8ToUtf16(out->preedit_utf8);
    int codepoints = 0;
    for (size_t i = 0; i < out->preedit_utf8.size(); ++i) {
      const unsigned char c = static_cast<unsigned char>(out->preedit_utf8[i]);
      if ((c & 0xC0) != 0x80) ++codepoints;
    }
    const int cursor = ctx.composition.cursor_pos;
    const int clamped_cursor =
        (cursor >= 0 && cursor <= codepoints) ? cursor : codepoints;
    out->preedit_cursor =
        autoime::Utf16OffsetFromUtf8Codepoint(out->preedit_utf8, clamped_cursor);
    int sel_start = ctx.composition.sel_start;
    int sel_end = ctx.composition.sel_end;
    if (sel_start < 0 || sel_end <= sel_start) {
      out->preedit_sel_start = out->preedit_cursor;
      out->preedit_sel_end = out->preedit_cursor;
    } else {
      if (sel_start > codepoints) sel_start = codepoints;
      if (sel_end > codepoints) sel_end = codepoints;
      out->preedit_sel_start =
          autoime::Utf16OffsetFromUtf8Codepoint(out->preedit_utf8, sel_start);
      out->preedit_sel_end =
          autoime::Utf16OffsetFromUtf8Codepoint(out->preedit_utf8, sel_end);
    }
  }
  out->is_composing = ctx.composition.length > 0;
  out->page_no = ctx.menu.page_no;
  out->is_last_page = ctx.menu.is_last_page != 0;
  if (ctx.menu.select_keys) out->select_keys = ctx.menu.select_keys;
  // The engine reports the whole candidate list; the snapshot keeps only the
  // current page and pairs every entry with its real selection label
  // (PLAN-070 T-03: labels, page index and page version).
  const int total = ctx.menu.num_candidates;
  const int page_size =
      ctx.menu.page_size > 0 ? ctx.menu.page_size : (total > 0 ? total : 1);
  int begin = ctx.menu.page_no * page_size;
  if (begin >= total) begin = 0;
  int end = begin + page_size;
  if (end > total) end = total;
  for (int i = begin; i < end && ctx.menu.candidates; ++i) {
    out->candidates.push_back(ctx.menu.candidates[i].text
                                  ? Utf8ToUtf16(ctx.menu.candidates[i].text)
                                  : std::wstring());
    out->comments.push_back(ctx.menu.candidates[i].comment
                                ? Utf8ToUtf16(ctx.menu.candidates[i].comment)
                                : std::wstring());
    std::wstring label;
    if (ctx.select_labels && ctx.select_labels[i] &&
        ctx.select_labels[i][0]) {
      label = Utf8ToUtf16(ctx.select_labels[i]);
    } else {
      const int rel = i - begin;
      if (rel < static_cast<int>(out->select_keys.size())) {
        label = std::wstring(
            1, static_cast<wchar_t>(
                   static_cast<unsigned char>(out->select_keys[rel])));
      } else {
        label = std::to_wstring(rel + 1);
      }
    }
    out->labels.push_back(label);
  }
  out->highlighted = ctx.menu.highlighted_candidate_index;
  if (out->highlighted >= begin && out->highlighted < end)
    out->highlighted -= begin;
  else if (out->highlighted >= page_size)
    out->highlighted -= begin;
  out->version = version;
  if (ctx.commit_text_preview)
    out->commit_preview_utf8 = ctx.commit_text_preview;
  api_->free_context(&ctx);
  const auto segment = segment_sessions_.find(session);
  if (segment != segment_sessions_.end()) {
    const SegmentSession& state = segment->second;
    std::string prefix;
    for (const SegmentPart& part : state.parts) prefix += part.display;
    out->segment_prefix_end = static_cast<int>(Utf8ToUtf16(prefix).size());
    out->segment_local = state.local_end != 0;
    if (out->segment_local || !prefix.empty()) {
      const char* input = api_->get_input(session);
      const std::string raw = input ? input : "";
      const size_t start = (std::min)(state.locked_end(), raw.size());
      const std::string gap = prefix.empty() ? "" : " ";
      const std::string tail = !out->segment_local &&
          out->preedit_utf8.compare(0, prefix.size(), prefix) == 0
          ? out->preedit_utf8.substr(prefix.size()) : raw.substr(start);
      if (!tail.empty()) {
        out->preedit_utf8 = prefix + gap + tail;
        out->preedit_utf16 = Utf8ToUtf16(out->preedit_utf8);
        if (out->segment_local) {
          out->preedit_sel_start = out->segment_prefix_end + static_cast<int>(gap.size());
          out->preedit_sel_end = out->preedit_sel_start + static_cast<int>(state.local_end - start);
          out->preedit_cursor = out->preedit_sel_end;
        } else {
          out->preedit_cursor += static_cast<int>(gap.size());
          out->preedit_sel_start += static_cast<int>(gap.size());
          out->preedit_sel_end += static_cast<int>(gap.size());
        }
      }
    }
  }
  out->segment_available = out->segment_local ||
      (!out->candidates.empty() && SegmentBoundary(session) != 0);
  if (schema_ == "autoime_pinyin" && segment == segment_sessions_.end() &&
      out->highlighted >= 0 && static_cast<size_t>(out->highlighted) < out->candidates.size()) {
    const SegmentPart item = SegmentCandidate(session, out->highlighted);
    out->can_forget_highlighted = !item.reading.empty() &&
        LearnedCommitCount(session, item.reading, item.text) >= 0;
  }
  return true;
}

std::string RimeEngine::TakeCommit(uintptr_t session, bool* has_commit,
                                  bool* is_literal, uint64_t* token) {
  *has_commit = false;
  if (is_literal) *is_literal = false;
  if (token) *token = 0;
  if (remote_) {
    if (!session) return "";
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) {
      RemoteFailed("commit", "not connected");
      return "";
    }
    std::string text;
    bool has = false;
    std::string error;
    if (!client_->Commit(static_cast<uint64_t>(session), &text, &has, &error, token)) {
      RemoteFailed("commit", error);
      return "";
    }
    *has_commit = has;
    return has ? text : std::string();
  }
  if (!api_ || !session) return "";
  const auto segment = segment_commits_.find(session);
  if (segment != segment_commits_.end()) {
    if (segment->second.delivered) return "";
    if (GetTickCount64() >= segment->second.expires) {
      segment_commits_.erase(segment);
      return "";
    }
    segment->second.delivered = true;
    *has_commit = true;
    // This path has not caused librime to learn. The legacy server must not
    // run its text-only compensation for an unsuccessful edit.
    if (is_literal) *is_literal = true;
    if (token) *token = segment->second.token;
    return segment->second.word.display;
  }
  // Text the adapter committed itself (English punctuation) goes first.
  const auto adapter = adapter_commits_.find(session);
  if (adapter != adapter_commits_.end()) {
    std::string text = std::move(adapter->second);
    adapter_commits_.erase(adapter);
    *has_commit = true;
    return text;
  }
  const auto literal = literal_compositions_.find(session);
  if (literal != literal_compositions_.end() && literal->second.committed) {
    std::string text = std::move(literal->second.text);
    literal_compositions_.erase(literal);
    *has_commit = true;
    if (is_literal) *is_literal = true;
    return text;
  }
  RIME_STRUCT(RimeCommit, commit);
  std::string text;
  if (api_->get_commit(session, &commit)) {
    *has_commit = true;
    if (commit.text) text = commit.text;
    api_->free_commit(&commit);
  }
  return text;
}

void RimeEngine::ClearComposition(uintptr_t session) {
  if (remote_) {
    if (!session) return;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return;
    std::string error;
    client_->Clear(static_cast<uint64_t>(session), &error);
    return;
  }
  literal_compositions_.erase(session);
  adapter_commits_.erase(session);
  segment_commits_.erase(session);
  snapshot_versions_.erase(session);
  EndSegment(session, false);
  if (api_ && session) api_->clear_composition(session);
}

bool RimeEngine::SelectCandidateOnPage(uintptr_t session, size_t page_index,
                                       uint64_t version, bool require_complete) {
  if (remote_) {
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected())
      return RemoteFailed("select", "not connected");
    bool selected = false;
    std::string error;
    if (!client_->Select(static_cast<uint64_t>(session),
                         static_cast<int>(page_index), &selected, &error,
                         version, require_complete)) {
      return RemoteFailed("select", error);
    }
    return selected;
  }
  if (!api_ || !session) return false;
  if (version && snapshot_versions_[session] != version) return false;
  if (require_complete && !CandidateCoversInput(session, page_index)) return false;
  if (segment_sessions_.count(session))
    return SelectSegmentCandidate(session, page_index);
  snapshot_versions_.erase(session);
  if (RIME_PROVIDED(api_, select_candidate_on_current_page))
    return api_->select_candidate_on_current_page(session, page_index) != 0;
  return false;
}

bool RimeEngine::CandidateCoversInput(uintptr_t session, size_t page_index) {
  if (remote_ || !api_ || !session || !RIME_PROVIDED(api_, get_input)) return false;
  const auto segment = segment_sessions_.find(session);
  if (segment != segment_sessions_.end() && segment->second.local_end) return false;
  RIME_STRUCT(RimeContext, ctx);
  if (!api_->get_context(session, &ctx)) return false;
  const bool valid = page_index < static_cast<size_t>(ctx.menu.num_candidates);
  const size_t absolute = ctx.menu.page_size * ctx.menu.page_no + page_index;
  api_->free_context(&ctx);
  if (!valid) return false;
  const char* input = api_->get_input(session);
  const size_t length = input ? std::strlen(input) : 0;
  return length != 0 &&
      ParseSize(SegmentQuery(session, "candidate_end:" + std::to_string(absolute))) == length;
}

bool RimeEngine::ReadCompleteCandidate(
    uintptr_t session, uint64_t expected_version, int expected_highlight,
    const std::wstring& expected_text, autoime::AiCandidateRead* out) {
  if (!out) return false;
  *out = autoime::AiCandidateRead{};
  if (remote_) {
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) {
      out->status = autoime::AiCandidateStatus::kUnavailable;
      return false;
    }
    std::string error;
    if (!client_->ReadAiCandidate(static_cast<uint64_t>(session), expected_version,
                                  expected_highlight, expected_text, out, &error)) {
      return RemoteFailed("ai_candidate_read", error);
    }
    return true;
  }
  if (!api_ || !session || !expected_version) return false;
  const auto version_it = snapshot_versions_.find(session);
  if (version_it == snapshot_versions_.end() ||
      version_it->second != expected_version) {
    out->status = autoime::AiCandidateStatus::kStale;
    return true;
  }
  Snapshot snap;
  if (!GetContext(session, &snap)) {
    out->status = autoime::AiCandidateStatus::kUnavailable;
    return true;
  }
  out->version = snap.version;
  out->highlighted = snap.highlighted;
  out->page_no = snap.page_no;
  out->text = snap.highlighted >= 0 &&
                      static_cast<size_t>(snap.highlighted) < snap.candidates.size()
                  ? snap.candidates[snap.highlighted] : std::wstring();
  if (snap.version != expected_version || snap.highlighted != expected_highlight ||
      snap.candidates.empty() || snap.highlighted < 0 ||
      static_cast<size_t>(snap.highlighted) >= snap.candidates.size() ||
      out->text != expected_text || expected_text.empty()) {
    out->status = autoime::AiCandidateStatus::kStale;
    return true;
  }
  RIME_STRUCT(RimeContext, raw_ctx);
  if (!api_->get_context(session, &raw_ctx)) {
    out->status = autoime::AiCandidateStatus::kUnavailable;
    return true;
  }
  const int page_size = raw_ctx.menu.page_size > 0 ? raw_ctx.menu.page_size : 1;
  int begin = raw_ctx.menu.page_no * page_size;
  if (begin >= raw_ctx.menu.num_candidates) begin = 0;
  const size_t absolute = static_cast<size_t>(begin + snap.highlighted);
  const char* raw_input = api_->get_input ? api_->get_input(session) : nullptr;
  const size_t input_len = raw_input ? std::strlen(raw_input) : 0;
  api_->free_context(&raw_ctx);
  const auto seg = segment_sessions_.find(session);
  const bool segment_clean =
      seg == segment_sessions_.end() ||
      (seg->second.local_end == 0 && seg->second.parts.empty());
  const bool complete = input_len != 0 && !snap.segment_local &&
      snap.segment_prefix_end == 0 && segment_clean &&
      CandidateCoversInput(session, static_cast<size_t>(snap.highlighted));
  const std::string identity = SegmentQuery(session, std::to_string(absolute));
  const size_t tab1 = identity.find('\t');
  const size_t tab2 = tab1 == std::string::npos
                          ? std::string::npos : identity.find('\t', tab1 + 1);
  if (tab1 != std::string::npos && tab2 != std::string::npos) {
    out->reading = identity.substr(tab1 + 1, tab2 - tab1 - 1);
    const std::string phrase_text = identity.substr(tab2 + 1);
    if (!out->reading.empty() && !phrase_text.empty())
      out->learned_count = LearnedCommitCount(session, out->reading, phrase_text);
  }
  const auto after = snapshot_versions_.find(session);
  if (after == snapshot_versions_.end() || after->second != expected_version) {
    out->status = autoime::AiCandidateStatus::kStale;
    return true;
  }
  out->status = complete ? autoime::AiCandidateStatus::kComplete
                         : autoime::AiCandidateStatus::kIncomplete;
  return true;
}

std::string RimeEngine::RawInput(uintptr_t session) {
  if (remote_ || !api_ || !session || !RIME_PROVIDED(api_, get_input)) return {};
  const char* input = api_->get_input(session);
  return input ? std::string(input) : std::string();
}

void RimeEngine::SelectCandidate(uintptr_t session, size_t index) {
  // The wire protocol selects by PAGE index; an absolute index has no remote
  // meaning, so remote mode only supports SelectCandidateOnPage.
  if (remote_) return;
  if (api_ && session && RIME_PROVIDED(api_, select_candidate))
    api_->select_candidate(session, index);
}

bool RimeEngine::DeleteCandidateOnPage(uintptr_t session, size_t page_index) {
  // Owner-side only: clients compensate through ForgetCommit.
  if (remote_ || !api_ || !session) return false;
  if (RIME_PROVIDED(api_, delete_candidate_on_current_page))
    return api_->delete_candidate_on_current_page(session, page_index) != 0;
  return false;
}

bool RimeEngine::ForgetLearnedCandidate(uintptr_t session, size_t page_index,
                                       uint64_t version) {
  if (remote_) {
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return false;
    bool forgotten = false;
    std::string error;
    if (!client_->ForgetLearnedCandidate(session, version, static_cast<int>(page_index),
                                         &forgotten, &error))
      return RemoteFailed("forget learned candidate", error);
    return forgotten;
  }
  if (!api_ || !session || !version || snapshot_versions_[session] != version ||
      segment_sessions_.count(session)) return false;
  const SegmentPart item = SegmentCandidate(session, page_index);
  if (item.reading.empty() ||
      SegmentQuery(session, "forget\t" + item.reading + '\t' + item.text) != "ok")
    return false;
  snapshot_versions_.erase(session);
  // Refresh the active menu against the changed personal contribution.
  api_->set_option(session, kLocalSegmentOption, False);
  return true;
}

int RimeEngine::LearnedCommitCount(uintptr_t session, const std::string& reading,
                                   const std::string& text) {
  if (remote_ || !api_ || !session || schema_ != "autoime_pinyin") return -1;
  const std::string count = SegmentQuery(session, "lookup\t" + reading + '\t' + text);
  int commits = -1;
  const auto parsed = std::from_chars(count.data(), count.data() + count.size(), commits);
  return parsed.ec == std::errc{} && parsed.ptr == count.data() + count.size() ? commits : -1;
}

bool RimeEngine::NeuralSessionLocalClean(uintptr_t session) const {
  if (!session || segment_sessions_.count(session)) return false;
  const auto lit = literal_compositions_.find(session);
  if (lit != literal_compositions_.end() && !lit->second.committed) return false;
  return true;
}

bool RimeEngine::EnumerateNeuralPoolLocal(uintptr_t session,
                                          autoime::NeuralPool* out) {
  using namespace autoime;
  if (!out) return false;
  *out = NeuralPool{};
  if (!api_ || !session || schema_ != "autoime_pinyin") {
    out->status = NeuralPoolStatus::kUnsupported;
    return true;
  }
  if (!RIME_PROVIDED(api_, get_property) || !RIME_PROVIDED(api_, set_property)) {
    out->status = NeuralPoolStatus::kUnsupported;
    return true;
  }
  Snapshot before;
  if (!GetContext(session, &before)) return false;
  out->version = before.version;
  out->page_no = before.page_no;
  out->highlighted = before.highlighted;
  RIME_STRUCT(RimeContext, raw);
  if (api_->get_context && api_->get_context(session, &raw)) {
    out->page_size = raw.menu.page_size > 0 ? raw.menu.page_size : 5;
    api_->free_context(&raw);
  }
  const std::string input = RawInput(session);
  out->input_len = static_cast<int32_t>(input.size());
  const bool ascii = RIME_PROVIDED(api_, get_option) &&
                     api_->get_option(session, "ascii_mode") != False;
  const bool local_clean = NeuralSessionLocalClean(session) &&
      !before.segment_local && before.segment_prefix_end == 0;
  if (input.empty() || !before.is_composing) {
    out->status = NeuralPoolStatus::kEmptyInput;
    return true;
  }
  if (ascii || !local_clean) {
    out->status = NeuralPoolStatus::kProtectedLocal;
    out->termination = "protected_local";
    return true;
  }

  out->status = NeuralPoolStatus::kOk;
  out->termination.clear();
  for (uint32_t start = 0; start < kNeuralMaxScan; start += kNeuralLuaBatch) {
    if (out->pool.size() >= kNeuralPoolWidth) break;
    const std::string req = "pool:" + std::to_string(start) + ":" +
                            std::to_string(kNeuralLuaBatch);
    const std::string reply = SegmentQuery(session, req);
    if (reply.rfind("POOL\n", 0) != 0) {
      out->status = NeuralPoolStatus::kError;
      out->termination = "query_error";
      return true;
    }
    std::vector<PoolCandidate> slice;
    if (!ParseLuaPoolSlice(reply.substr(5), &slice)) {
      out->status = NeuralPoolStatus::kError;
      out->termination = "parse_error";
      return true;
    }
    if (slice.empty()) {
      out->termination = "exhausted";
      break;
    }
    for (const auto& item : slice) {
      if (item.abs_index != static_cast<int32_t>(out->observed.size())) {
        out->status = NeuralPoolStatus::kError;
        out->termination = "index_mismatch";
        return true;
      }
      if (item.abs_index == 0) {
        out->has_leader = true;
        out->leader = item;
      }
      const bool covers = item.end_pos == static_cast<int32_t>(input.size());
      ObservedCandidate obs;
      obs.abs_index = item.abs_index;
      obs.covers_input = covers;
      obs.text = item.text;
      obs.reading = item.reading;
      obs.genuine_text = item.genuine_text;
      out->observed.push_back(std::move(obs));
      if (covers && out->pool.size() < kNeuralPoolWidth)
        out->pool.push_back(item);
    }
    out->raw_scanned = static_cast<uint32_t>(out->observed.size());
    if (out->pool.size() >= kNeuralPoolWidth) {
      out->termination = "pool_full";
      break;
    }
    if (slice.size() < kNeuralLuaBatch) {
      out->termination = "exhausted";
      break;
    }
  }
  if (out->termination.empty())
    out->termination = out->pool.size() >= kNeuralPoolWidth ? "pool_full" : "scan_limit";
  RefreshNeuralPoolClassification(out, input, local_clean);

  Snapshot after;
  const bool after_ok = GetContext(session, &after);
  const auto vit = snapshot_versions_.find(session);
  const bool invariant = after_ok && vit != snapshot_versions_.end() &&
      vit->second == before.version && after.version == before.version &&
      after.page_no == before.page_no && after.highlighted == before.highlighted &&
      after.candidates == before.candidates && after.preedit_utf8 == before.preedit_utf8 &&
      RawInput(session) == input;
  if (!invariant) {
    out->status = NeuralPoolStatus::kError;
    out->termination = "invariant_breach";
  }
  return true;
}

bool RimeEngine::EnumerateNeuralPool(uintptr_t session,
                                     autoime::NeuralPool* out) {
  if (!out) return false;
  if (remote_) {
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected())
      return RemoteFailed("neural_pool", "not connected");
    std::string error;
    if (!client_->ReadNeuralPool(static_cast<uint64_t>(session), out, &error))
      return RemoteFailed("neural_pool", error);
    return true;
  }
  return EnumerateNeuralPoolLocal(session, out);
}

bool RimeEngine::NeuralSetContext(uintptr_t session, bool clear,
                                  const std::string& text_utf8) {
  if (remote_) {
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return false;
    bool ok = false;
    std::string error;
    if (!client_->NeuralContext(static_cast<uint64_t>(session),
                                clear ? 1 : 0, text_utf8, &ok, &error))
      return RemoteFailed("neural_context", error);
    return ok;
  }
  if (!session || (!clear && text_utf8.size() > 4096)) return false;
  if (clear) neural_contexts_.Clear(session);
  else neural_contexts_.Append(session, text_utf8);
  return true;
}

std::string RimeEngine::NeuralContextText(uintptr_t session) {
  return remote_ ? std::string() : neural_contexts_.Get(session);
}

uint64_t RimeEngine::NeuralContextEpoch(uintptr_t session) {
  return remote_ ? 0 : neural_contexts_.Epoch(session);
}

bool RimeEngine::SelectNeuralCandidateLocal(
    uintptr_t session, uint8_t action, const autoime::NativeCandidateIdentity& id,
    autoime::NeuralSelectStatus* status) {
  using autoime::NeuralSelectStatus;
  if (!status) return false;
  *status = NeuralSelectStatus::kUnavailable;
  if (!api_ || !session || !id.version) return true;
  if (action != 1 && action != 2) {
    *status = NeuralSelectStatus::kIdentityMismatch;
    return true;
  }
  const auto vit = snapshot_versions_.find(session);
  if (vit == snapshot_versions_.end() || vit->second != id.version) {
    *status = NeuralSelectStatus::kStale;
    return true;
  }
  if (!NeuralSessionLocalClean(session) || id.abs_index < 0 ||
      (RIME_PROVIDED(api_, get_option) &&
       api_->get_option(session, "ascii_mode") != False)) {
    *status = NeuralSelectStatus::kProtectedLocal;
    return true;
  }
  Snapshot snap;
  if (!GetContext(session, &snap) || snap.segment_local ||
      snap.segment_prefix_end != 0) {
    *status = NeuralSelectStatus::kProtectedLocal;
    return true;
  }
  const std::string input = RawInput(session);
  const int32_t input_len = static_cast<int32_t>(input.size());
  if (input_len == 0 || id.end_pos != input_len) {
    *status = NeuralSelectStatus::kIncomplete;
    return true;
  }
  const std::string reply = SegmentQuery(session, "pool:" +
                                         std::to_string(id.abs_index) + ":1");
  std::vector<autoime::PoolCandidate> slice;
  if (reply.rfind("POOL\n", 0) != 0 || !autoime::ParseLuaPoolSlice(reply.substr(5), &slice) ||
      slice.size() != 1) {
    *status = NeuralSelectStatus::kIdentityMismatch;
    return true;
  }
  const autoime::PoolCandidate& c = slice[0];
  if (c.abs_index != id.abs_index || c.end_pos != input_len || c.end_pos != id.end_pos) {
    *status = NeuralSelectStatus::kIncomplete;
    return true;
  }
  if (c.text != id.text || c.reading != id.reading || c.genuine_text != id.genuine_text ||
      c.text.empty() || id.text.empty()) {
    *status = NeuralSelectStatus::kIdentityMismatch;
    return true;
  }
  const auto vit2 = snapshot_versions_.find(session);
  if (vit2 == snapshot_versions_.end() || vit2->second != id.version) {
    *status = NeuralSelectStatus::kStale;
    return true;
  }

  if (action == 2) {
    if (c.reading.empty() || c.genuine_text.empty() ||
        SegmentQuery(session, "forget\t" + c.reading + "\t" + c.genuine_text) != "ok") {
      *status = NeuralSelectStatus::kUnavailable;
      return true;
    }
    snapshot_versions_.erase(session);
    if (RIME_PROVIDED(api_, set_option))
      api_->set_option(session, kLocalSegmentOption, False);
    *status = NeuralSelectStatus::kForgot;
    return true;
  }

  snapshot_versions_.erase(session);
  const Bool ok = api_->select_candidate(session, static_cast<size_t>(id.abs_index));
  *status = ok ? NeuralSelectStatus::kSelected : NeuralSelectStatus::kUnavailable;
  return true;
}

bool RimeEngine::SelectNeuralCandidate(
    uintptr_t session, uint8_t action, const autoime::NativeCandidateIdentity& id,
    autoime::NeuralSelectStatus* status) {
  if (!status) return false;
  if (remote_) {
    *status = autoime::NeuralSelectStatus::kUnavailable;
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected())
      return RemoteFailed("neural_select", "not connected");
    std::string error;
    if (!client_->NeuralSelect(static_cast<uint64_t>(session), action, id,
                               status, &error))
      return RemoteFailed("neural_select", error);
    return true;
  }
  return SelectNeuralCandidateLocal(session, action, id, status);
}

bool RimeEngine::VerifyNeuralPredictionPinyin(uintptr_t session,
                                              const std::string& code,
                                              const std::string& text_utf8,
                                              bool* match) {
  if (!match) return false;
  *match = false;
  if (!session || code.empty() || text_utf8.empty()) return true;
  if (remote_) {
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected()) return false;
    bool supported = false;
    std::string error;
    if (!client_->NeuralPinyinMatch(static_cast<uint64_t>(session), code, text_utf8,
                                    match, &supported, &error))
      return RemoteFailed("neural_pinyin", error);
    return supported;
  }
  if (!api_) return true;
  for (unsigned char ch : code) {
    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '\'' || ch == ' ')) {
      return true;
    }
  }
  for (unsigned char ch : text_utf8) {
    if (ch < 0x20 || ch == 0x7f) return true;
  }
  if (text_utf8.size() > 128) return true;
  *match = SegmentQuery(session, "pinyin_match:" + code + ":" + text_utf8) == "1";
  return true;
}

bool RimeEngine::NeuralRerankRequest(uintptr_t session, uint64_t version,
                                     uint64_t client_token,
                                     autoime::NeuralRerankStatus* status,
                                     uint64_t* job_id) {
  if (!status || !job_id) return false;
  *status = autoime::NeuralRerankStatus::kUnsupported;
  *job_id = 0;
  if (remote_) {
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected())
      return RemoteFailed("neural_request", "not connected");
    std::string error;
    if (!client_->NeuralRerankRequest(static_cast<uint64_t>(session), version,
                                      client_token, status, job_id, &error))
      return RemoteFailed("neural_request", error);
    return true;
  }
  return true;
}

bool RimeEngine::NeuralRerankPoll(uintptr_t session, uint64_t job_id,
                                  uint64_t expected_version,
                                  autoime::NeuralJobResult* out) {
  if (!out) return false;
  if (remote_) {
    if (!session) return false;
    std::lock_guard<std::mutex> guard(client_mutex_);
    if (!client_ || !client_->connected())
      return RemoteFailed("neural_poll", "not connected");
    std::string error;
    if (!client_->NeuralRerankPoll(static_cast<uint64_t>(session), job_id,
                                   expected_version, out, &error))
      return RemoteFailed("neural_poll", error);
    return true;
  }
  *out = autoime::NeuralJobResult{};
  out->status = autoime::NeuralRerankStatus::kUnsupported;
  return true;
}
