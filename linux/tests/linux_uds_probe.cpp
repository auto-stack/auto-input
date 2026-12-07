// AutoInput Linux - dual-process UDS shared-owner probe (PLAN-021 V-03).
#include <algorithm>
#include <chrono>
#include <cstdio>

#define REQUIRE(cond)                                                          \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "REQUIRE failed at %s:%d: %s\n", __FILE__,          \
                   __LINE__, #cond);                                           \
      std::abort();                                                            \
    }                                                                          \
  } while (0)
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include <signal.h>

#include "engine_client.h"
#include "linux_deployment.h"
#include "uds_transport.h"

namespace fs = std::filesystem;
namespace linux_engine = autoime::linux_engine;

namespace {

struct EngineProc {
  pid_t pid = -1;
  ~EngineProc() { Stop(); }
  void Stop() {
    if (pid > 0) {
      ::kill(pid, SIGTERM);
      int st = 0;
      ::waitpid(pid, &st, 0);
      pid = -1;
    }
  }
};

pid_t SpawnEngine(const std::string& runtime_dir, const std::string& user_dir,
                  const std::string& settings_file, const std::string& diag_log,
                  const std::string& instance) {
  const pid_t pid = ::fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    std::vector<std::string> args = {
        AUTOIME_TEST_ENGINE_BIN,
        "--serve",
        "--runtime-dir",
        runtime_dir,
        "--user-data-dir",
        user_dir,
        "--resources-dir",
        AUTOIME_TEST_RESOURCES_DIR,
        "--settings-file",
        settings_file,
        "--diag-log",
        diag_log,
        "--idle-exit-ms",
        "0",
    };
    const std::string shared_dir = autoime::linux_deploy::ResolveSharedDataDir();
    if (!shared_dir.empty()) {
      args.push_back("--shared-data-dir");
      args.push_back(shared_dir);
    }
    if (!instance.empty()) {
      args.push_back("--instance");
      args.push_back(instance);
    }
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    ::execv(AUTOIME_TEST_ENGINE_BIN, argv.data());
    _exit(127);
  }
  return pid;
}

bool WaitConnect(linux_engine::UdsEngineClient* client, int timeout_ms = 8000) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  std::string err;
  while (std::chrono::steady_clock::now() < deadline) {
    if (client->Connect(&err)) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
  }
  return false;
}

int FindRank(const linux_engine::Utf8Snapshot& snap, const std::string& text) {
  for (size_t i = 0; i < snap.candidates.size(); ++i) {
    if (snap.candidates[i] == text) return static_cast<int>(i);
  }
  return -1;
}

std::string ReadAll(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

}  // namespace

int main() {
  const std::string base =
      "/tmp/autoinput-uds-probe-" + std::to_string(::getpid());
  fs::remove_all(base);
  const std::string rt = base + "/rt";
  const std::string user_a = base + "/user-a";
  const std::string user_b = base + "/user-b";
  const std::string settings_a = base + "/settings-a.ini";
  const std::string settings_b = base + "/settings-b.ini";
  const std::string diag_log = base + "/diag.log";

  EngineProc owner;
  owner.pid = SpawnEngine(rt, user_a, settings_a, diag_log, "");

  linux_engine::UdsEngineClient c1;
  c1.SetRuntimeDir(rt);
  REQUIRE(WaitConnect(&c1));

  // Verify 0700 runtime dir and 0600 socket permissions.
  struct stat st_rt{};
  REQUIRE(::stat(rt.c_str(), &st_rt) == 0);
  REQUIRE((st_rt.st_mode & 0777) == 0700);
  const std::string sock = autoime::linux_ipc::SocketPath(rt, "");
  struct stat st_sock{};
  REQUIRE(::stat(sock.c_str(), &st_sock) == 0);
  REQUIRE((st_sock.st_mode & 0777) == 0600);

  // Second owner on same instance must exit with code 8.
  const pid_t dup_pid = SpawnEngine(rt, user_a, settings_a, diag_log, "");
  int dup_status = 0;
  REQUIRE(::waitpid(dup_pid, &dup_status, 0) == dup_pid);
  REQUIRE(WIFEXITED(dup_status) && WEXITSTATUS(dup_status) == 8);

  // Connect Client B simultaneously.
  linux_engine::UdsEngineClient c2;
  c2.SetRuntimeDir(rt);
  std::string err;
  REQUIRE(c2.Connect(&err));

  uint64_t s1 = 0, s2 = 0;
  REQUIRE(c1.CreateSession(&s1, &err));
  REQUIRE(c2.CreateSession(&s2, &err));

  // Type "nh" on Client A and promote a non-first candidate (index 1).
  bool consumed = false;
  REQUIRE(c1.ProcessKey(s1, 'n', 0, &consumed, &err) && consumed);
  REQUIRE(c1.ProcessKey(s1, 'h', 0, &consumed, &err) && consumed);
  linux_engine::Utf8Snapshot snap1;
  bool sess_ok = false;
  REQUIRE(c1.GetContext(s1, &snap1, &sess_ok, &err) && sess_ok);
  REQUIRE(snap1.candidates.size() >= 2);
  const std::string target = snap1.candidates[1];
  bool sel_ok = false;
  REQUIRE(c1.Select(s1, 1, snap1.version, false, &sel_ok, &err) && sel_ok);
  bool has_commit = false;
  std::string commit_text;
  uint64_t commit_tok = 0;
  REQUIRE(c1.Commit(s1, &has_commit, &commit_text, &commit_tok, &err) &&
          has_commit && commit_text == target);
  REQUIRE(c1.Confirm(s1, commit_tok, true, &err));

  // Client B must immediately see `target` promoted to rank 0.
  REQUIRE(c2.ProcessKey(s2, 'n', 0, &consumed, &err) && consumed);
  REQUIRE(c2.ProcessKey(s2, 'h', 0, &consumed, &err) && consumed);
  linux_engine::Utf8Snapshot snap2;
  REQUIRE(c2.GetContext(s2, &snap2, &sess_ok, &err) && sess_ok);
  REQUIRE(!snap2.candidates.empty() && snap2.candidates[0] == target);

  // Cancel on Client B must not learn anything.
  REQUIRE(c2.Clear(s2, &err));

  // Measure warm key->context latency (P95 < 10 ms over 50 iterations).
  std::vector<double> latencies_ms;
  latencies_ms.reserve(50);
  for (int i = 0; i < 50; ++i) {
    const auto t0 = std::chrono::steady_clock::now();
    REQUIRE(c2.ProcessKey(s2, 'n', 0, &consumed, &err));
    REQUIRE(c2.ProcessKey(s2, 'i', 0, &consumed, &err));
    REQUIRE(c2.GetContext(s2, &snap2, &sess_ok, &err));
    const auto t1 = std::chrono::steady_clock::now();
    latencies_ms.push_back(
        std::chrono::duration<double, std::milli>(t1 - t0).count());
    REQUIRE(c2.Clear(s2, &err));
  }
  std::sort(latencies_ms.begin(), latencies_ms.end());
  const double p95 = latencies_ms[47];
  std::printf("[INFO] V-03 warm 2-key+context P95 = %.3f ms\n", p95);
  REQUIRE(p95 < 10.0);

  // Separate instance + separate user dir must NOT share learnings.
  EngineProc isolated;
  isolated.pid = SpawnEngine(rt, user_b, settings_b, diag_log, "iso");
  linux_engine::UdsEngineClient c_iso;
  c_iso.SetRuntimeDir(rt);
  c_iso.SetInstance("iso");
  REQUIRE(WaitConnect(&c_iso));
  uint64_t s_iso = 0;
  REQUIRE(c_iso.CreateSession(&s_iso, &err));
  REQUIRE(c_iso.ProcessKey(s_iso, 'n', 0, &consumed, &err));
  REQUIRE(c_iso.ProcessKey(s_iso, 'h', 0, &consumed, &err));
  linux_engine::Utf8Snapshot snap_iso;
  REQUIRE(c_iso.GetContext(s_iso, &snap_iso, &sess_ok, &err));
  REQUIRE(!snap_iso.candidates.empty() && snap_iso.candidates[0] != target);
  REQUIRE(c_iso.Shutdown(&err));
  isolated.pid = -1;

  // SIGKILL owner -> client fails cleanly without crash, then reconnects.
  ::kill(owner.pid, SIGKILL);
  int st = 0;
  ::waitpid(owner.pid, &st, 0);
  owner.pid = -1;
  REQUIRE(!c1.ProcessKey(s1, 'a', 0, &consumed, &err));

  owner.pid = SpawnEngine(rt, user_a, settings_a, diag_log, "");
  REQUIRE(WaitConnect(&c1));
  REQUIRE(c1.Shutdown(&err));
  owner.pid = -1;

  // Restart owner cleanly and verify finalized learning persists.
  owner.pid = SpawnEngine(rt, user_a, settings_a, diag_log, "");
  REQUIRE(WaitConnect(&c1));
  REQUIRE(c1.CreateSession(&s1, &err));
  REQUIRE(c1.ProcessKey(s1, 'n', 0, &consumed, &err));
  REQUIRE(c1.ProcessKey(s1, 'h', 0, &consumed, &err));
  REQUIRE(c1.GetContext(s1, &snap1, &sess_ok, &err));
  REQUIRE(!snap1.candidates.empty() && snap1.candidates[0] == target);
  REQUIRE(c1.Shutdown(&err));
  owner.pid = -1;

  // Diag log must never contain user input or committed text.
  const std::string diag_text = ReadAll(diag_log);
  REQUIRE(diag_text.find(target) == std::string::npos);
  REQUIRE(diag_text.find("nihao") == std::string::npos);

  fs::remove_all(base);
  std::printf("[PASS] V-03 Linux UDS Dual-Process Probe\n");
  return 0;
}
