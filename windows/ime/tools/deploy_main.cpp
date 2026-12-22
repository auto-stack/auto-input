// AutoIME deployment CLI (PLAN-070 T-04; phrase transactions PLAN-072 T-03).
//
// Two modes:
//  1. Plain maintenance (historical): synchronously deploys the shipped Rime
//     resources into AutoIME's private user dir, compiles them, validates the
//     effective schema (last known-good rollback, Luna fallback), measures
//     first-deploy and ready-state latency, prints one JSON line.
//     Exit codes: 0 ready, 2 rime.dll unavailable, 3 engine disabled,
//     5 Luna fallback, 6 bad usage.
//  2. `phrases apply --request <file>`: the phrase transaction. The manager
//     stages a complete custom_phrase.txt and the exact source bytes it read;
//     this mode re-checks the source under the deployment lock, publishes the
//     staged file, runs maintenance, verifies the expected candidate in a NEW
//     Rime session, and rolls back on any failure. Exit codes: 0 ok, 4 io,
//     5 conflict (re-read and retry), 6 deploy/verification failure (previous
//     version restored), 7 busy (retry).
//
// Diagnostics are payload-free: no phrase text or codes are printed.
#include "../deployment.h"
#include "../diag.h"
#include "../../engine/engine_client.h"
#include "../../engine/profile_backup.h"
#include "../user_settings.h"
#include "../rime_engine.h"

#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// The library calls ImeLog for structural diagnostics; this CLI writes them to
// stderr only (payload-free by contract).
void ImeLog(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  std::vfprintf(stderr, fmt, args);
  va_end(args);
  std::fputc('\n', stderr);
}

namespace {

std::string Utf8Of(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  std::string out(static_cast<size_t>(n), '\0');
  if (n > 0)
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                        static_cast<int>(wide.size()), &out[0], n, nullptr,
                        nullptr);
  return out;
}

std::string ExeDir() {
  wchar_t path[32768]{};
  const DWORD n = GetModuleFileNameW(nullptr, path, 32768);
  std::string dir = Utf8Of(std::wstring(path, n));
  const size_t slash = dir.find_last_of("\\/");
  if (slash != std::string::npos) dir.resize(slash);
  return dir;
}

long long NowUs() {
  static LARGE_INTEGER freq{};
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return freq.QuadPart ? now.QuadPart * 1000000 / freq.QuadPart : 0;
}

struct Latency {
  int samples = 0;
  long long median_us = 0;
  long long p95_us = 0;
  long long max_us = 0;
};

// Time from the first key of "nihao" to a non-empty candidate page, on a
// warmed engine (first two iterations are warm-up only).
Latency MeasureLatency(RimeEngine* engine, uintptr_t session, int samples) {
  Latency result;
  if (!session || samples <= 0) return result;
  std::vector<long long> times;
  for (int i = 0; i < samples + 2; ++i) {
    engine->ClearComposition(session);
    const long long start = NowUs();
    const char keys[] = "nihao";
    for (const char* p = keys; *p; ++p) {
      engine->ProcessKey(session, *p, 0);
    }
    RimeEngine::Snapshot snap;
    bool have = false;
    if (engine->GetContext(session, &snap) && !snap.candidates.empty())
      have = true;
    const long long elapsed = NowUs() - start;
    if (have && i >= 2) times.push_back(elapsed);
    engine->ClearComposition(session);
  }
  engine->ClearComposition(session);
  if (times.empty()) return result;
  std::sort(times.begin(), times.end());
  result.samples = static_cast<int>(times.size());
  result.median_us = times[times.size() / 2];
  const size_t p95_index =
      static_cast<size_t>(0.95 * (times.size() - 1));
  result.p95_us = times[p95_index];
  result.max_us = times.back();
  return result;
}

std::string JsonEscape(const std::string& s) {
  std::string out;
  for (char c : s) {
    if (c == '"' || c == '\\') {
      out.push_back('\\');
      out.push_back(c);
    } else if (c == '\n' || c == '\r' || c == '\t') {
      out.push_back(' ');
    } else {
      out.push_back(c);
    }
  }
  return out;
}

[[noreturn]] void ExitPhraseApply(const deployment::PhraseResult& result) {
  std::printf(
      "{\"phrase_apply\": {\"code\": %d, \"conflict\": %d, \"busy\": %d, "
      "\"rolled_back\": %d, \"recovered\": %d, \"before\": \"%s\", "
      "\"after\": \"%s\", \"detail\": \"%s\"}}\n",
      result.code, result.conflict ? 1 : 0, result.busy ? 1 : 0,
      result.rolled_back ? 1 : 0, result.recovered ? 1 : 0,
      JsonEscape(result.before_version).c_str(),
      JsonEscape(result.after_version).c_str(),
      JsonEscape(result.detail).c_str());
  std::fflush(stdout);
  std::_Exit(result.code);
}

[[noreturn]] void FailPhraseApply(int code, const std::string& detail) {
  deployment::PhraseResult result;
  result.code = code;
  result.busy = code == 7;
  result.detail = detail;
  ExitPhraseApply(result);
}

int RunDictionaryApply(const std::string& path, bool terms) {
  const std::string request_path = autoime::AbsoluteProfilePath(path);
  deployment::PhraseRequest req;
  std::string error;
  if (!deployment::ReadPhraseRequest(request_path, &req, &error))
    FailPhraseApply(4, error);
  if (terms != (req.dictionary == deployment::DictionarySource::kTerms))
    FailPhraseApply(4, "request dictionary does not match the command");
  req.user_dir = autoime::AbsoluteProfilePath(req.user_dir);
  if (req.user_dir.empty()) FailPhraseApply(4, "cannot resolve the profile path");

  std::string instance;
  std::wstring pipe_name, mutex_name;
  if (!autoime::ProfileInstanceForUserDir(req.user_dir, &instance, &error) ||
      !autoime::UserPipeName(instance, &pipe_name, &error) ||
      !autoime::UserMutexName(instance, &mutex_name, &error))
    FailPhraseApply(4, error);
  autoime::EngineClient owner;
  if (owner.Connect(&error, 200, pipe_name)) {
    deployment::PhraseResult result;
    if (!owner.Hello(&error)) FailPhraseApply(7, error);
    if (!autoime::SameProfilePath(owner.user_data_dir(), req.user_dir))
      FailPhraseApply(4, "owner serves a different user data directory");
    if (!owner.ApplyPhrases(request_path, req.user_dir, terms || req.check_only,
                            &result, &error))
      FailPhraseApply(7, error);
    ExitPhraseApply(result);
  }

  // Claim the same profile identity before using a local engine. If its owner
  // is still starting or the pipe is busy, leave the source unchanged.
  HANDLE profile = CreateMutexW(nullptr, FALSE, mutex_name.c_str());
  if (!profile) FailPhraseApply(4, "cannot acquire the input engine identity");
  if (GetLastError() == ERROR_ALREADY_EXISTS)
    FailPhraseApply(7, "input engine is busy; retry");
  if (!autoime::RecoverProfileJournal(
          req.user_dir, {req.user_dir, autoime::DefaultSettingsPath()}, &error))
    FailPhraseApply(4, error);
  const std::string module_dir = ExeDir();
  const std::string resources_dir = deployment::ResolveResourcesDir(module_dir);
  deployment::PhraseResult result = deployment::ApplyPhraseFile(
      req, [&](std::string* maintain_error) -> bool {
        RimeEngine engine;
        engine.SetModuleDir(module_dir);
        engine.SetPaths(resources_dir, req.user_dir);
        std::string ready_error;
        if (!engine.EnsureReady(&ready_error)) {
          *maintain_error = ready_error.empty() ? "engine not ready" : ready_error;
          engine.Shutdown();
          return false;
        }
        if (engine.fallback() || engine.disabled() || !engine.ready()) {
          *maintain_error = "engine not in the primary ready state";
          engine.Shutdown();
          return false;
        }
        const bool verified = req.verify_file.empty() ||
                              engine.VerifyPhrases(req.verify_file, maintain_error, terms);
        engine.Shutdown();
        return verified;
      });
  CloseHandle(profile);
  ExitPhraseApply(result);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc > 2 && (std::strcmp(argv[1], "phrases") == 0 ||
                   std::strcmp(argv[1], "terms") == 0)) {
    if (std::strcmp(argv[2], "apply") == 0) {
      if (argc != 5 || std::strcmp(argv[3], "--request") != 0) {
        std::fprintf(stderr,
                     "usage: autoime_deploy %s apply --request <file>\n", argv[1]);
        return 6;
      }
      return RunDictionaryApply(argv[4], std::strcmp(argv[1], "terms") == 0);
    }
    std::fprintf(stderr, "unknown %s command: %s\n", argv[1], argv[2]);
    return 6;
  }

  std::string resources_dir;
  std::string user_dir;
  int latency_samples = 0;
  bool cleanup_legacy = false;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    auto value = [&]() -> const char* {
      if (i + 1 >= argc) return nullptr;
      return argv[++i];
    };
    if (arg == "--resources-dir") {
      const char* v = value();
      if (!v) return 6;
      resources_dir = v;
    } else if (arg == "--user-data-dir") {
      const char* v = value();
      if (!v) return 6;
      user_dir = v;
    } else if (arg == "--latency") {
      const char* v = value();
      if (!v) return 6;
      latency_samples = std::atoi(v);
    } else if (arg == "--cleanup-legacy-log") {
      cleanup_legacy = true;
    } else {
      std::fprintf(stderr, "unknown argument: %s\n", arg.c_str());
      return 6;
    }
  }

  if (cleanup_legacy) {
    std::string path;
    const bool removed = deployment::CleanupLegacyLog(&path);
    std::printf("{\"legacy_log\": \"%s\", \"removed\": %d}\n",
                JsonEscape(path).c_str(), removed ? 1 : 0);
    return 0;
  }

  const std::string module_dir = ExeDir();
  if (resources_dir.empty())
    resources_dir = deployment::ResolveResourcesDir(module_dir);
  if (user_dir.empty()) user_dir = deployment::DefaultUserDir();

  // PLAN-078 T-03: when the per-user owner is already serving this data root it
  // holds the writable dictionary and has the compiled files mapped, so a
  // second process must not replace them. Ask the owner to redeploy instead.
  {
    autoime::EngineClient owner;
    std::string owner_error;
    // Match the owner that serves THIS data root (the default profile has the
    // un-suffixed owner; alternate roots use a profile-specific instance).
    std::string instance;
    std::wstring pipe_name;
    const bool serve_by_owner =
        autoime::ProfileInstanceForUserDir(user_dir, &instance, nullptr) &&
        autoime::UserPipeName(instance, &pipe_name, &owner_error) &&
        owner.Connect(&owner_error, 200, pipe_name) &&
        owner.Hello(&owner_error) && !user_dir.empty() &&
        autoime::SameProfilePath(owner.user_data_dir(), user_dir);
    if (serve_by_owner) {
      autoime::EngineClient::DeployResult result;
      std::string deploy_error;
      const long long owner_start = NowUs();
      if (owner.Deploy(resources_dir, user_dir, &result, &deploy_error)) {
        const long long deploy_ms = (NowUs() - owner_start) / 1000;
        const std::string error = result.error + deploy_error;
        std::printf(
            "{\"deploy_ms\": %lld, \"ready\": %d, \"fallback\": %d, "
            "\"disabled\": %d, \"schema\": \"%s\", \"resources_dir\": \"%s\", "
            "\"user_data_dir\": \"%s\", \"resources_version\": \"%s\", "
            "\"detail\": \"%s\", \"latency_n\": 0, \"median_us\": 0, "
            "\"p95_us\": 0, \"max_us\": 0, \"via\": \"owner\", "
            "\"error\": \"%s\"}\n",
            deploy_ms, result.ok ? 1 : 0, result.fallback ? 1 : 0,
            result.disabled ? 1 : 0, JsonEscape(result.schema).c_str(),
            JsonEscape(resources_dir).c_str(), JsonEscape(user_dir).c_str(),
            JsonEscape(result.version).c_str(),
            JsonEscape(result.detail).c_str(), JsonEscape(error).c_str());
        std::fflush(stdout);
        const int owner_code =
            !result.ok ? (result.disabled ? 3 : 2) : (result.fallback ? 5 : 0);
        std::_Exit(owner_code);
      }
    }
  }

  RimeEngine engine;
  engine.SetModuleDir(module_dir);
  engine.SetPaths(resources_dir, user_dir);

  // Settle any phrase transaction a dead process left pending before the
  // engine opens the user data dir.
  std::string recovery_detail;
  const auto recovered = deployment::RecoverPendingPhrase(user_dir, &recovery_detail);
  if (recovered == deployment::PhraseRecovery::kBlocked) {
    std::printf("{\"ready\":0,\"fallback\":0,\"disabled\":1,\"error\":\"%s\"}\n",
                JsonEscape(recovery_detail).c_str());
    return 6;
  }
  if (recovered == deployment::PhraseRecovery::kRestored) {
    std::fprintf(stderr, "phrase recovery: %s\n", recovery_detail.c_str());
  }
  const long long deploy_start = NowUs();
  std::string error;
  const bool ok = engine.EnsureReady(&error);
  const long long deploy_ms = (NowUs() - deploy_start) / 1000;

  Latency latency;
  if (ok) {
    const uintptr_t session = engine.CreateSession();
    if (session) {
      latency = MeasureLatency(&engine, session, latency_samples);
      engine.DestroySession(session);
    }
  }

  const bool fallback = engine.fallback();
  std::printf(
      "{\"deploy_ms\": %lld, \"ready\": %d, \"fallback\": %d, "
      "\"disabled\": %d, \"schema\": \"%s\", \"resources_dir\": \"%s\", "
      "\"user_data_dir\": \"%s\", \"resources_version\": \"%s\", "
      "\"detail\": \"%s\", \"latency_n\": %d, \"median_us\": %lld, "
      "\"p95_us\": %lld, \"max_us\": %lld, \"grammar_state\": \"%s\", "
      "\"grammar_detail\": \"%s\", \"error\": \"%s\"}\n",
      deploy_ms, ok ? 1 : 0, fallback ? 1 : 0, engine.disabled() ? 1 : 0,
      JsonEscape(engine.schema()).c_str(), JsonEscape(resources_dir).c_str(),
      JsonEscape(user_dir).c_str(),
      JsonEscape(engine.deployment_version()).c_str(),
      JsonEscape(engine.deployment_detail()).c_str(), latency.samples,
      latency.median_us, latency.p95_us, latency.max_us,
      engine.grammar_state().c_str(), engine.grammar_detail().c_str(),
      JsonEscape(error).c_str());
  const int code = !ok ? (engine.disabled() ? 3 : 2) : (fallback ? 5 : 0);
  engine.Shutdown();
  std::fflush(stdout);
  // rime.dll keeps background state whose CRT teardown is unreliable; the
  // engine has been finalized above, so exit directly.
  std::_Exit(code);
}
