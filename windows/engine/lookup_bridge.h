// PLAN-087 T-04 production consumer bridge for Windows TSF quick lookup.
// Pure selection gate + config discovery + detached stdin handoff. Never blocks
// the TSF input thread on network or child process completion.
#ifndef AUTOIME_ENGINE_LOOKUP_BRIDGE_H_
#define AUTOIME_ENGINE_LOOKUP_BRIDGE_H_

#include "lookup_contract.h"

#include <string>
#include <vector>
#include <windows.h>

namespace autoime {

struct LookupBridgeConfig {
  std::wstring broker_exe;
  std::wstring install_json;
};

struct LookupBridgeDecision {
  LookupStatus status = LookupStatus::kInvalidRequest;
  std::string text_utf8;
};

LookupBridgeDecision PrepareLookupBridge(const std::wstring& selection_utf16,
                                         bool restricted_target,
                                         const LookupBridgeConfig& cfg);

std::vector<std::wstring> BuildLookupBrokerArgv(const LookupBridgeConfig& cfg,
                                                unsigned long long origin_hwnd,
                                                unsigned long long t0_ms);

std::wstring BuildLookupBrokerCommandLine(const std::vector<std::wstring>& argv);

std::wstring LookupEnvString(const wchar_t* name);

// Fill only fields still missing after environment and HKCU discovery.
LookupBridgeConfig ApplyLookupInstallDefaults(LookupBridgeConfig cfg,
                                              const std::wstring& appdata);

LookupBridgeConfig ResolveLookupBridgeConfig();

uint64_t LookupEpochMsNow();

// Spawns a worker thread that creates ql-broker.exe (no console window) and
// writes UTF-8 selection to its stdin pipe. Returns true once the worker
// thread is started. Never puts selection text on the command line.
bool LaunchLookupBridgeAsync(const std::string& text_utf8, HWND origin_hwnd,
                             const LookupBridgeConfig& cfg, uint64_t t0_ms);

}  // namespace autoime

#endif
