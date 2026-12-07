// AutoInput Linux - Fcitx 5 router + UDS engine integration test (PLAN-022 V-02).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <signal.h>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "engine_client.h"
#include "linux_deployment.h"
#include "xkb_key_router.h"

#define REQUIRE(cond)                                                          \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "REQUIRE failed at %s:%d: %s\n", __FILE__,          \
                   __LINE__, #cond);                                           \
      std::abort();                                                            \
    }                                                                          \
  } while (0)

namespace fs = std::filesystem;
namespace linux_engine = autoime::linux_engine;
using autoime::linux_fcitx5::RouteAction;
using autoime::linux_fcitx5::RouteDecision;
using autoime::linux_fcitx5::RouteInput;
using autoime::linux_fcitx5::XkbKeyRouter;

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

pid_t SpawnEngine(const std::string& rt, const std::string& user_dir,
                  const std::string& settings_file) {
  const pid_t pid = ::fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    const std::string shared_dir = autoime::linux_deploy::ResolveSharedDataDir();
    std::vector<std::string> args = {
        AUTOIME_TEST_ENGINE_BIN,
        "--serve",
        "--runtime-dir",
        rt,
        "--user-data-dir",
        user_dir,
        "--resources-dir",
        AUTOIME_TEST_RESOURCES_DIR,
        "--settings-file",
        settings_file,
        "--idle-exit-ms",
        "0",
    };
    if (!shared_dir.empty()) {
      args.push_back("--shared-data-dir");
      args.push_back(shared_dir);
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

struct SimContext {
  uint64_t session = 0;
  uint64_t version = 0;
  int cand_count = 0;
  bool composing = false;
  bool ascii_mode = false;
  XkbKeyRouter router;
  std::string committed;

  void SendKey(linux_engine::UdsEngineClient* client, uint32_t keysym,
               bool shift = false, bool is_release = false,
               bool programmer_mode = true, bool sensitive = false) {
    RouteInput in{};
    in.keysym = keysym;
    in.is_release = is_release;
    in.shift = shift;
    in.composing = composing;
    in.ascii_mode = ascii_mode;
    in.sensitive = sensitive;
    in.engine_ready = client->connected();
    in.programmer_mode = programmer_mode;
    in.has_candidates = cand_count > 0;
    in.candidate_count = cand_count;

    const RouteDecision dec = router.Route(in);
    std::string err;
    if (dec.action == RouteAction::kPassThrough) {
      if (!is_release && !sensitive && keysym > ' ' && keysym <= '~') {
        committed.push_back(static_cast<char>(keysym));
      }
      return;
    }
    if (dec.action == RouteAction::kToggleAsciiMode) {
      ascii_mode = !ascii_mode;
      if (composing) {
        client->Clear(session, &err);
        composing = false;
        cand_count = 0;
      }
      client->SetOption(session, "ascii_mode", ascii_mode, &err);
      return;
    }
    bool ok = false;
    if (dec.action == RouteAction::kSelectCandidate) {
      if (!client->Select(session, dec.candidate_index, version, false, &ok,
                          &err)) {
        composing = false;
        cand_count = 0;
        return;
      }
    } else if (dec.action == RouteAction::kToggleSegment) {
      if (!client->ToggleSegment(session, version, &ok, &err)) return;
    } else if (dec.action == RouteAction::kForwardToEngine) {
      if (!client->ProcessKey(session, dec.keysym, dec.rime_modifiers, &ok,
                              &err)) {
        composing = false;
        cand_count = 0;
        return;
      }
    }
    if (!ok) return;
    bool has_commit = false;
    std::string text;
    uint64_t tok = 0;
    if (client->Commit(session, &has_commit, &text, &tok, &err) && has_commit) {
      committed += text;
      if (tok) client->Confirm(session, tok, true, &err);
    }
    linux_engine::Utf8Snapshot snap;
    bool sess_ok = false;
    if (client->GetContext(session, &snap, &sess_ok, &err) && sess_ok) {
      composing = snap.is_composing;
      cand_count = static_cast<int>(snap.candidates.size());
      version = snap.version;
    } else {
      composing = false;
      cand_count = 0;
    }
  }
};

}  // namespace

int main() {
  const std::string base =
      "/tmp/autoinput-fcitx5-int-" + std::to_string(::getpid());
  fs::remove_all(base);
  const std::string rt = base + "/rt";
  const std::string user_dir = base + "/user";
  const std::string settings = base + "/settings.ini";

  EngineProc owner;
  owner.pid = SpawnEngine(rt, user_dir, settings);

  linux_engine::UdsEngineClient c1, c2;
  c1.SetRuntimeDir(rt);
  c2.SetRuntimeDir(rt);
  REQUIRE(WaitConnect(&c1));
  std::string err;
  REQUIRE(c2.Connect(&err));

  SimContext ctx1, ctx2;
  REQUIRE(c1.CreateSession(&ctx1.session, &err));
  REQUIRE(c2.CreateSession(&ctx2.session, &err));

  // 1. Programmer mode literal '/' and 'auto/shell'.
  ctx1.SendKey(&c1, '/');
  REQUIRE(ctx1.committed == "/");
  ctx1.committed.clear();
  const char auto_shell[] = "auto/shell";
  for (size_t i = 0; auto_shell[i]; ++i) {
    ctx1.SendKey(&c1, static_cast<unsigned char>(auto_shell[i]));
  }
  REQUIRE(ctx1.composing);
  ctx1.SendKey(&c1, ' ');
  REQUIRE(ctx1.committed == "auto/shell");
  REQUIRE(!ctx1.composing);
  ctx1.committed.clear();

  // 2. Visible-page digit select prevents SQ+1 merge: SQ + '1' -> SQLite.
  ctx1.SendKey(&c1, 'S', true);
  ctx1.SendKey(&c1, 'Q', true);
  REQUIRE(ctx1.composing && ctx1.cand_count >= 1);
  ctx1.SendKey(&c1, '1');
  REQUIRE(ctx1.committed == "SQLite");
  REQUIRE(!ctx1.composing);
  ctx1.committed.clear();

  // 3. Shift tap toggles ASCII mode on and off.
  ctx1.SendKey(&c1, 0xffe1, false, false);
  ctx1.SendKey(&c1, 0xffe1, false, true);
  REQUIRE(ctx1.ascii_mode == true);
  ctx1.SendKey(&c1, 'a');
  REQUIRE(ctx1.committed == "a");
  ctx1.committed.clear();
  ctx1.SendKey(&c1, 0xffe1, false, false);
  ctx1.SendKey(&c1, 0xffe1, false, true);
  REQUIRE(ctx1.ascii_mode == false);

  // 4. Cross-context learning + cancel no learning.
  ctx1.SendKey(&c1, 'n');
  ctx1.SendKey(&c1, 'h');
  linux_engine::Utf8Snapshot snap1;
  bool sess_ok = false;
  REQUIRE(c1.GetContext(ctx1.session, &snap1, &sess_ok, &err) &&
          snap1.candidates.size() >= 2);
  const std::string promoted = snap1.candidates[1];
  ctx1.SendKey(&c1, '2');  // Select 2nd candidate (index 1).
  REQUIRE(ctx1.committed == promoted);

  ctx2.SendKey(&c2, 'n');
  ctx2.SendKey(&c2, 'h');
  linux_engine::Utf8Snapshot snap2;
  REQUIRE(c2.GetContext(ctx2.session, &snap2, &sess_ok, &err));
  REQUIRE(!snap2.candidates.empty() && snap2.candidates[0] == promoted);
  REQUIRE(c2.Clear(ctx2.session, &err));
  ctx2.composing = false;
  ctx2.cand_count = 0;

  // 5. SIGKILL owner -> pass-through without crash, then reconnect cleanly.
  ::kill(owner.pid, SIGKILL);
  int st = 0;
  ::waitpid(owner.pid, &st, 0);
  owner.pid = -1;
  ctx1.committed.clear();
  ctx1.SendKey(&c1, 'a');  // fails UDS, clears composing without crashing
  c1.Disconnect();
  owner.pid = SpawnEngine(rt, user_dir, settings);
  REQUIRE(WaitConnect(&c1));
  REQUIRE(c1.CreateSession(&ctx1.session, &err));
  ctx1.SendKey(&c1, 'n');
  ctx1.SendKey(&c1, 'h');
  REQUIRE(c1.GetContext(ctx1.session, &snap1, &sess_ok, &err));
  REQUIRE(!snap1.candidates.empty() && snap1.candidates[0] == promoted);

  REQUIRE(c1.Shutdown(&err));
  owner.pid = -1;
  fs::remove_all(base);
  std::printf("[PASS] V-02 Fcitx 5 Router + UDS Integration\n");
  return 0;
}
