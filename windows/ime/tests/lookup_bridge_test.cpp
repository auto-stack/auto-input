// PLAN-087 T-04 native fixture for production TSF lookup bridge: selection gate,
// UTF-8 conversion (incl. non-BMP), no-text-on-argv, discovery precedence.
#include "../../engine/lookup_bridge.h"

#include <cstdio>
#include <string>
#include <windows.h>

namespace {

struct BChecker {
  int* checks = nullptr;
  int failures = 0;
  void Check(bool ok, const char* label) {
    if (checks) ++(*checks);
    if (!ok) {
      ++failures;
      std::printf("FAIL [lookup_bridge] %s\n", label);
    }
  }
};

}  // namespace

int TestLookupBridgeFixture(int* checks) {
  BChecker c{checks, 0};
  const autoime::LookupBridgeConfig cfg{L"C:\\Prog Files\\Broker\\ql-broker.exe",
                                        L"C:\\Users\\Test User\\AppData\\install.json"};

  auto d1 = autoime::PrepareLookupBridge(L"bank", false, cfg);
  c.Check(d1.status == autoime::LookupStatus::kOk && d1.text_utf8 == "bank",
          "ASCII selection passes with exact UTF-8");

  auto d2 = autoime::PrepareLookupBridge(L"中", false, cfg);
  c.Check(d2.status == autoime::LookupStatus::kOk && d2.text_utf8 == std::string("\xE4\xB8\xAD", 3),
          "BMP CJK converts to exact 3-byte UTF-8");
  // Explicit 4-byte UTF-8 of U+20BB7 is F0 A0 AE B7.
  auto d2b = autoime::PrepareLookupBridge(L"\U00020BB7", false, cfg);
  c.Check(d2b.status == autoime::LookupStatus::kOk &&
              d2b.text_utf8 == std::string("\xF0\xA0\xAE\xB7", 4),
          "non-BMP U+20BB7 alone encodes as 4-byte UTF-8 F0 A0 AE B7");

  auto dr = autoime::PrepareLookupBridge(L"super-secret-pw", true, cfg);
  c.Check(dr.status == autoime::LookupStatus::kRestrictedTarget && dr.text_utf8.empty(),
          "restricted target rejects with zero selection payload");

  auto d3 = autoime::PrepareLookupBridge(L"", false, cfg);
  auto d4 = autoime::PrepareLookupBridge(L"  \u3000\u00A0 ", false, cfg);
  c.Check(d3.status == autoime::LookupStatus::kEmptySelection &&
              d4.status == autoime::LookupStatus::kEmptySelection,
          "empty and Unicode whitespace selection never emit body");

  std::wstring cjk170(170, L'\u4E2D');
  std::wstring cjk171(171, L'\u4E2D');
  auto d5 = autoime::PrepareLookupBridge(cjk170, false, cfg);
  auto d6 = autoime::PrepareLookupBridge(cjk171, false, cfg);
  c.Check(d5.status == autoime::LookupStatus::kOk && d5.text_utf8.size() == 510 &&
              d6.status == autoime::LookupStatus::kTooLarge,
          "510-byte CJK passes and 513-byte CJK exceeds 512 UTF-8 limit");

  std::wstring bad_surrogate;
  bad_surrogate.push_back(static_cast<wchar_t>(0xD800));
  auto d7 = autoime::PrepareLookupBridge(bad_surrogate, false, cfg);
  c.Check(d7.status == autoime::LookupStatus::kInvalidRequest,
          "unpaired surrogate refused before transport");

  auto d8 = autoime::PrepareLookupBridge(L"bank", false, {L"", cfg.install_json});
  c.Check(d8.status == autoime::LookupStatus::kSourceUnavailable && d8.text_utf8.empty(),
          "missing broker path fails closed without handoff");

  const auto argv = autoime::BuildLookupBrokerArgv(cfg, 123456ULL, 1798000000000ULL);
  const std::wstring cmdline = autoime::BuildLookupBrokerCommandLine(argv);
  c.Check(cmdline.find(L"--caller auto-input") != std::wstring::npos &&
              cmdline.find(L"--stdin") != std::wstring::npos &&
              cmdline.find(L"123456") != std::wstring::npos &&
              cmdline.find(L"ql-broker.exe") != std::wstring::npos,
          "broker argv binds caller auto-input and stdin transport");
  const std::wstring d9_text = L"bank 学而时习之";
  auto d9 = autoime::PrepareLookupBridge(d9_text, false, cfg);
  c.Check(d9.status == autoime::LookupStatus::kOk &&
              cmdline.find(L"bank") == std::wstring::npos &&
              cmdline.find(L"auto-reader") == std::wstring::npos,
          "command line never carries query text and TSF caller is fixed literal");

  const std::wstring prev_b = autoime::LookupEnvString(L"QL_BROKER_EXE");
  const std::wstring prev_i = autoime::LookupEnvString(L"QL_LOOKUP_INSTALL");
  SetEnvironmentVariableW(L"QL_BROKER_EXE", L"C:\\custom\\ql-broker.exe");
  SetEnvironmentVariableW(L"QL_LOOKUP_INSTALL", L"C:\\custom\\install.json");
  auto resolved = autoime::ResolveLookupBridgeConfig();
  c.Check(resolved.broker_exe == L"C:\\custom\\ql-broker.exe" &&
              resolved.install_json == L"C:\\custom\\install.json",
          "env discovery overrides resolve broker and install paths");
  SetEnvironmentVariableW(L"QL_BROKER_EXE", prev_b.empty() ? nullptr : prev_b.c_str());
  SetEnvironmentVariableW(L"QL_LOOKUP_INSTALL", prev_i.empty() ? nullptr : prev_i.c_str());

  const auto defaults = autoime::ApplyLookupInstallDefaults({}, L"C:\\Test User");
  c.Check(defaults.install_json == L"C:\\Test User\\auto-lookup\\install.json" &&
              defaults.broker_exe == L"C:\\Test User\\auto-lookup\\bin\\ql-broker.exe" &&
              autoime::PrepareLookupBridge(L"bank", false, defaults).status ==
                  autoime::LookupStatus::kOk,
          "APPDATA alone supplies the broker and manifest for standalone lookup");
  const auto custom = autoime::ApplyLookupInstallDefaults(
      {L"", L"D:/custom/install.json"}, L"C:\\Test User");
  c.Check(custom.install_json == L"D:/custom/install.json" &&
              custom.broker_exe == L"D:\\custom\\bin\\ql-broker.exe",
          "known install root takes precedence over APPDATA");
  const auto explicit_broker = autoime::ApplyLookupInstallDefaults(
      {cfg.broker_exe, L""}, L"C:\\Test User");
  c.Check(explicit_broker.install_json == defaults.install_json &&
              explicit_broker.broker_exe == cfg.broker_exe,
          "an explicit broker survives default manifest discovery");
  const auto missing = autoime::ApplyLookupInstallDefaults({}, L"");
  c.Check(missing.install_json.empty() && missing.broker_exe.empty() &&
              autoime::PrepareLookupBridge(L"bank", false, missing).status ==
                  autoime::LookupStatus::kSourceUnavailable,
          "missing roots cannot dispatch a relative broker");

  c.Check(autoime::IsLookupShortcutChord(0x4C, true, true, false, false, false) &&
              !autoime::IsLookupShortcutChord(0x4C, true, true, true, false, false) &&
              !autoime::IsLookupShortcutChord(0x4C, true, true, false, false, true),
          "shortcut chord gate accepts Ctrl+Shift+L only, refuses AltGr and repeat");

  std::printf("LOOKUP_BRIDGE_NATIVE checks_done\n");
  return c.failures;
}
