#include "lookup_bridge.h"

#include <process.h>

#include <iterator>
#include <memory>

namespace autoime {
namespace {

std::string WideToUtf8Strict(const std::wstring& w, bool* ok) {
  *ok = false;
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w.data(),
                              static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  if (n <= 0) return {};
  std::string out(static_cast<size_t>(n), '\0');
  int n2 = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, w.data(),
                               static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
  if (n2 != n) return {};
  *ok = true;
  return out;
}

std::wstring ReadHkcuString(const wchar_t* value_name) {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\AutoOS\\QuickLookup", 0,
                    KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
    return {};
  }
  wchar_t buf[2048]{};
  DWORD cb = sizeof(buf);
  DWORD type = 0;
  LONG rc = RegQueryValueExW(key, value_name, nullptr, &type,
                             reinterpret_cast<LPBYTE>(buf), &cb);
  RegCloseKey(key);
  if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || cb < 2) {
    return {};
  }
  return std::wstring(buf);
}

std::wstring QuoteArg(const std::wstring& arg) {
  if (!arg.empty() && arg.find_first_of(L" 	") == std::wstring::npos) return arg;
  std::wstring out = L"\"";
  for (wchar_t c : arg) {
    if (c == L'"') continue;
    out.push_back(c);
  }
  out.push_back(L'"');
  return out;
}

struct HandoffJob {
  std::string text_utf8;
  HWND origin_hwnd = nullptr;
  LookupBridgeConfig cfg;
  uint64_t t0_ms = 0;
};

unsigned __stdcall WorkerProc(void* param) {
  std::unique_ptr<HandoffJob> job(static_cast<HandoffJob*>(param));
  if (!job || job->text_utf8.empty() || job->cfg.broker_exe.empty() ||
      job->cfg.install_json.empty()) {
    return 0;
  }
  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  HANDLE read_pipe = nullptr;
  HANDLE write_pipe = nullptr;
  if (!CreatePipe(&read_pipe, &write_pipe, &sa, 65536)) {
    return 0;
  }
  SetHandleInformation(write_pipe, HANDLE_FLAG_INHERIT, 0);
  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);

  std::vector<std::wstring> argv = BuildLookupBrokerArgv(
      job->cfg, reinterpret_cast<unsigned long long>(job->origin_hwnd), job->t0_ms);
  std::wstring cmdline = BuildLookupBrokerCommandLine(argv);
  std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
  mutable_cmd.push_back(L'\0');

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = read_pipe;
  si.hStdOutput = nul;
  si.hStdError = nul;
  PROCESS_INFORMATION pi{};
  const BOOL created = CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr,
                                      TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                      &si, &pi);
  CloseHandle(read_pipe);
  if (created) {
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    size_t written_total = 0;
    while (written_total < job->text_utf8.size()) {
      DWORD wrote = 0;
      const size_t remaining = job->text_utf8.size() - written_total;
      const DWORD chunk = static_cast<DWORD>(remaining > 4096 ? 4096 : remaining);
      if (!WriteFile(write_pipe, job->text_utf8.data() + written_total, chunk, &wrote, nullptr) ||
          wrote == 0) {
        break;
      }
      written_total += wrote;
    }
  }
  CloseHandle(write_pipe);
  if (nul && nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
  return created ? 0 : 1;
}

}  // namespace

LookupBridgeDecision PrepareLookupBridge(const std::wstring& selection_utf16,
                                         bool restricted_target,
                                         const LookupBridgeConfig& cfg) {
  LookupBridgeDecision out;
  // Never touch selection text on restricted fields (password/PIN/read-only/disabled).
  out.status = EvaluateDirectSelection(restricted_target ? L"" : selection_utf16,
                                       restricted_target);
  if (out.status != LookupStatus::kOk) return out;
  if (cfg.broker_exe.empty() || cfg.install_json.empty()) {
    out.status = LookupStatus::kSourceUnavailable;
    return out;
  }
  bool ok = false;
  std::string utf8 = WideToUtf8Strict(selection_utf16, &ok);
  if (!ok) {
    out.status = LookupStatus::kInvalidRequest;
    return out;
  }
  out.text_utf8 = std::move(utf8);
  return out;
}

std::vector<std::wstring> BuildLookupBrokerArgv(const LookupBridgeConfig& cfg,
                                                unsigned long long origin_hwnd,
                                                unsigned long long t0_ms) {
  std::vector<std::wstring> argv;
  argv.push_back(cfg.broker_exe);
  argv.push_back(L"open");
  argv.push_back(L"--caller");
  argv.push_back(L"auto-input");
  argv.push_back(L"--stdin");
  argv.push_back(L"--origin-hwnd");
  argv.push_back(std::to_wstring(origin_hwnd));
  argv.push_back(L"--install");
  argv.push_back(cfg.install_json);
  argv.push_back(L"--t0-ms");
  argv.push_back(std::to_wstring(t0_ms));
  return argv;
}

std::wstring BuildLookupBrokerCommandLine(const std::vector<std::wstring>& argv) {
  std::wstring out;
  for (size_t i = 0; i < argv.size(); ++i) {
    if (i != 0) out.push_back(L' ');
    out += QuoteArg(argv[i]);
  }
  return out;
}

std::wstring LookupEnvString(const wchar_t* name) {
  wchar_t buf[2048]{};
  DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
  if (n == 0 || n >= std::size(buf)) return {};
  return std::wstring(buf, n);
}

LookupBridgeConfig ResolveLookupBridgeConfig() {
  LookupBridgeConfig cfg;
  cfg.broker_exe = LookupEnvString(L"QL_BROKER_EXE");
  if (cfg.broker_exe.empty()) cfg.broker_exe = ReadHkcuString(L"BrokerPath");

  cfg.install_json = LookupEnvString(L"QL_LOOKUP_INSTALL");
  if (cfg.install_json.empty()) cfg.install_json = ReadHkcuString(L"InstallJson");

  return ApplyLookupInstallDefaults(cfg, LookupEnvString(L"APPDATA"));
}

LookupBridgeConfig ApplyLookupInstallDefaults(LookupBridgeConfig cfg,
                                              const std::wstring& appdata) {
  if (cfg.install_json.empty() && !appdata.empty()) {
    cfg.install_json = appdata + L"\\auto-lookup\\install.json";
  }
  // Always derive the broker from the final install root, including APPDATA.
  if (cfg.broker_exe.empty() && !cfg.install_json.empty()) {
    std::wstring normalized = cfg.install_json;
    for (auto& ch : normalized) if (ch == L'/') ch = L'\\';
    const size_t slash = normalized.find_last_of(L'\\');
    if (slash != std::wstring::npos) {
      cfg.broker_exe = normalized.substr(0, slash) + L"\\bin\\ql-broker.exe";
    }
  }
  return cfg;
}

uint64_t LookupEpochMsNow() {
  FILETIME ft{};
  GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER u{};
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  return (u.QuadPart - 116444736000000000ULL) / 10000ULL;
}

bool LaunchLookupBridgeAsync(const std::string& text_utf8, HWND origin_hwnd,
                             const LookupBridgeConfig& cfg, uint64_t t0_ms) {
  if (text_utf8.empty() || cfg.broker_exe.empty() || cfg.install_json.empty()) {
    return false;
  }
  auto* job = new (std::nothrow) HandoffJob{text_utf8, origin_hwnd, cfg, t0_ms};
  if (!job) return false;
  const uintptr_t th = _beginthreadex(nullptr, 0, &WorkerProc, job, 0, nullptr);
  if (th == 0) {
    delete job;
    return false;
  }
  CloseHandle(reinterpret_cast<HANDLE>(th));
  return true;
}

}  // namespace autoime
