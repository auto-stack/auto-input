// AutoInput Linux - per-user UDS shared engine owner (PLAN-021).
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include <unistd.h>

#include "diag.h"
#include "../../core/neural_ipc.h"
#include "../../core/neural_job.h"
#include "linux_deployment.h"
#include "linux_rime_engine.h"
#include "protocol.h"
#include "uds_transport.h"
#include "user_settings.h"

namespace ipc = autoime::ipc;
namespace linux_engine = autoime::linux_engine;
namespace linux_deploy = autoime::linux_deploy;
namespace linux_ipc = autoime::linux_ipc;

namespace {

constexpr const char* kEngineVersion = "autoime-engine-linux 0.3.18/config1";

std::atomic<bool> g_stop{false};

void OnSignal(int) { g_stop.store(true); }

struct Options {
  bool serve = false;
  bool help = false;
  bool settings_get = false;
  std::string settings_set;
  std::string instance;
  std::string resources_dir;
  std::string user_data_dir;
  std::string shared_data_dir;
  std::string runtime_dir;
  std::string settings_file;
  std::string diag_log;
  int idle_exit_ms = 600000;
};

bool ParseArgs(int argc, char** argv, Options* out) {
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&](std::string* dst) -> bool {
      if (i + 1 >= argc) return false;
      *dst = argv[++i];
      return true;
    };
    if (a == "--serve") out->serve = true;
    else if (a == "--help" || a == "-h") out->help = true;
    else if (a == "--settings-get") out->settings_get = true;
    else if (a == "--settings-set") {
      if (!next(&out->settings_set)) return false;
    } else if (a == "--instance") {
      if (!next(&out->instance)) return false;
    } else if (a == "--resources-dir") {
      if (!next(&out->resources_dir)) return false;
    } else if (a == "--user-data-dir") {
      if (!next(&out->user_data_dir)) return false;
    } else if (a == "--shared-data-dir") {
      if (!next(&out->shared_data_dir)) return false;
    } else if (a == "--runtime-dir") {
      if (!next(&out->runtime_dir)) return false;
    } else if (a == "--settings-file") {
      if (!next(&out->settings_file)) return false;
    } else if (a == "--diag-log") {
      if (!next(&out->diag_log)) return false;
    } else if (a == "--idle-exit-ms") {
      std::string v;
      if (!next(&v)) return false;
      out->idle_exit_ms = std::atoi(v.c_str());
    } else {
      std::fprintf(stderr, "unknown option: %s\n", a.c_str());
      return false;
    }
  }
  return true;
}

uint64_t NowMs() {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

std::string ExeDir(const char* argv0) {
  std::error_code ec;
  const auto p = std::filesystem::canonical("/proc/self/exe", ec);
  if (!ec && p.has_parent_path()) return p.parent_path().u8string();
  if (argv0) {
    const auto a = std::filesystem::u8path(argv0);
    if (a.has_parent_path()) return a.parent_path().u8string();
  }
  return {};
}

bool ApplySettingsAssignment(const std::string& kv,
                             autoime::UserSettings* s) {
  size_t pos = 0;
  while (pos <= kv.size()) {
    const size_t comma = kv.find(',', pos);
    const std::string part =
        kv.substr(pos, comma == std::string::npos ? std::string::npos
                                                  : comma - pos);
    pos = comma == std::string::npos ? kv.size() + 1 : comma + 1;
    if (part.empty()) continue;
    const size_t eq = part.find('=');
    if (eq == std::string::npos) return false;
    const std::string k = part.substr(0, eq);
    const std::string v = part.substr(eq + 1);
    const bool b = (v == "1" || v == "true" || v == "on");
    if (v != "1" && v != "0" && v != "true" && v != "false" && v != "on" &&
        v != "off")
      return false;
    if (k == "traditional") s->traditional = b;
    else if (k == "full_width") s->full_width = b;
    else if (k == "ascii_punct") s->ascii_punct = b;
    else if (k == "programmer_mode") s->programmer_mode = b;
    else if (k == "english_candidates") s->english_candidates = b;
    else return false;
  }
  return true;
}

struct ServerState {
  linux_engine::LinuxRimeEngine engine;
  autoime::NeuralJobCenter neural_jobs;
  std::mutex neural_cfg_mu;
  std::string neural_cfg_key;

  void SyncNeuralConfig() {
    auto env_s = [](const char* k) {
      const char* v = std::getenv(k);
      return v ? std::string(v) : std::string();
    };
    const std::string model = env_s("AUTOIME_NEURAL_MODEL");
    const std::string enable = env_s("AUTOIME_NEURAL_ENABLE");
    const std::string ort = env_s("AUTOIME_NEURAL_ORT_LIB");
    const std::string tmo = env_s("AUTOIME_NEURAL_TIMEOUT_MS");
    const std::string key = enable + "|" + model + "|" + ort + "|" + tmo;
    std::lock_guard<std::mutex> lk(neural_cfg_mu);
    if (key == neural_cfg_key) return;
    neural_cfg_key = key;
    uint32_t tms = autoime::kNeuralInferTimeoutMs;
    if (!tmo.empty()) { int v = std::atoi(tmo.c_str()); if (v >= 0 && v <= 60000) tms = static_cast<uint32_t>(v); }
    std::string rort = ort;
    if (rort.empty()) rort = ExeDir(nullptr) + "/libonnxruntime.so.1";
    const std::string manifest = !env_s("AUTOIME_NEURAL_MANIFEST").empty() ? env_s("AUTOIME_NEURAL_MANIFEST") : (engine.resources_dir() + "/neural-model.json");
    neural_jobs.Configure(manifest, enable == "1" ? model : std::string(), rort, tms);
  }
  std::string settings_path;
  std::atomic<uint64_t> last_activity_ms{0};
  std::atomic<int> active_clients{0};
  std::mutex sessions_mu;
  std::unordered_set<uint64_t> sessions;

  void Touch() { last_activity_ms.store(NowMs()); }
};

void HandleClient(int client_fd, ServerState* state) {
  state->active_clients.fetch_add(1);
  state->Touch();
  std::unordered_set<uint64_t> client_sessions;

  auto send_reply = [&](ipc::Op op, uint64_t session, const std::string& data) {
    ipc::Header h{};
    h.op = static_cast<uint16_t>(op);
    h.session = session;
    return linux_ipc::SendFrame(client_fd, h, data);
  };

  ipc::Header req{};
  std::string payload;
  while (!g_stop.load() && linux_ipc::RecvFrame(client_fd, &req, &payload)) {
    state->Touch();
    const auto op = static_cast<ipc::Op>(req.op);
    ipc::Reader r(payload.data(), payload.size());

    if (op == ipc::Op::kBye) {
      break;
    } else if (op == ipc::Op::kHello) {
      ipc::Writer w;
      w.I32(1);
      w.Str(kEngineVersion);
      w.Str(state->engine.resources_version());
      w.U32(ipc::kCapabilityOfflineLookup | ipc::kCapabilityNeuralRank);
      if (!send_reply(ipc::Op::kHelloReply, 0, w.take())) break;
    } else if (op == ipc::Op::kPing) {
      ipc::Writer w;
      w.U64(NowMs());
      if (!send_reply(ipc::Op::kPing, 0, w.take())) break;
    } else if (op == ipc::Op::kShutdown) {
      send_reply(ipc::Op::kShutdown, 0, "");
      g_stop.store(true);
      break;
    } else if (op == ipc::Op::kCreateSession) {
      const uintptr_t s = state->engine.CreateSession();
      if (s) {
        std::lock_guard<std::mutex> g(state->sessions_mu);
        state->sessions.insert(static_cast<uint64_t>(s));
        client_sessions.insert(static_cast<uint64_t>(s));
      }
      ipc::Writer w;
      w.I32(s ? 1 : 0);
      w.U64(static_cast<uint64_t>(s));
      if (!send_reply(ipc::Op::kCreateSessionReply, 0, w.take())) break;
    } else if (op == ipc::Op::kDestroySession) {
      {
        std::lock_guard<std::mutex> g(state->sessions_mu);
        state->sessions.erase(req.session);
      }
      client_sessions.erase(req.session);
      state->engine.DestroySession(static_cast<uintptr_t>(req.session));
      if (!send_reply(ipc::Op::kDestroySession, req.session, "")) break;
    } else if (op == ipc::Op::kKey) {
      int32_t keysym = 0, mods = 0;
      const bool ok = r.I32(&keysym) && r.I32(&mods) &&
                      state->engine.ProcessKey(static_cast<uintptr_t>(req.session),
                                               keysym, mods);
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      if (!send_reply(ipc::Op::kKey, req.session, w.take())) break;
    } else if (op == ipc::Op::kContext) {
      linux_engine::Utf8Snapshot snap;
      const bool session_ok =
          state->engine.HasSession(static_cast<uintptr_t>(req.session));
      if (session_ok) {
        state->engine.GetContext(static_cast<uintptr_t>(req.session), &snap);
      }
      uint8_t flags = 0;
      if (session_ok) flags |= ipc::kSnapSessionOk;
      if (snap.is_composing) flags |= ipc::kSnapComposing;
      if (snap.is_last_page) flags |= ipc::kSnapLastPage;
      if (snap.segment_available) flags |= ipc::kSnapSegmentAvailable;
      if (snap.segment_local) flags |= ipc::kSnapSegmentLocal;
      if (snap.can_forget_highlighted) flags |= ipc::kSnapCanForget;
      ipc::Writer w;
      w.U8(flags);
      w.Str(snap.preedit);
      w.I32(snap.preedit_cursor);
      w.I32(snap.preedit_sel_start);
      w.I32(snap.preedit_sel_end);
      w.I32(snap.highlighted);
      w.I32(snap.page_no);
      w.Str(snap.select_keys);
      w.U64(snap.version);
      w.Str(snap.commit_preview);
      w.I32(snap.segment_prefix_end);
      w.U32(static_cast<uint32_t>(snap.candidates.size()));
      for (size_t i = 0; i < snap.candidates.size(); ++i) {
        w.Str(snap.candidates[i]);
        w.Str(i < snap.labels.size() ? snap.labels[i] : "");
        w.Str(i < snap.comments.size() ? snap.comments[i] : "");
      }
      if (!send_reply(ipc::Op::kContext, req.session, w.take())) break;
    } else if (op == ipc::Op::kStatus) {
      const auto st =
          state->engine.GetStatus(static_cast<uintptr_t>(req.session));
      ipc::Writer w;
      w.I32(st.ascii_mode ? 1 : 0);
      w.I32(st.disabled ? 1 : 0);
      if (!send_reply(ipc::Op::kStatus, req.session, w.take())) break;
    } else if (op == ipc::Op::kSetOption) {
      std::string name;
      int32_t value = 0;
      if (r.Str(&name) && r.I32(&value)) {
        state->engine.SetOption(static_cast<uintptr_t>(req.session),
                                name.c_str(), value != 0);
      }
      if (!send_reply(ipc::Op::kSetOption, req.session, "")) break;
    } else if (op == ipc::Op::kSelect ||
               op == ipc::Op::kSelectCompleteCandidate) {
      int32_t page_index = -1;
      uint64_t version = 0;
      const bool req_complete = (op == ipc::Op::kSelectCompleteCandidate);
      const bool ok =
          r.I32(&page_index) && r.U64(&version) && page_index >= 0 &&
          state->engine.SelectCandidateOnPage(
              static_cast<uintptr_t>(req.session),
              static_cast<size_t>(page_index), version, req_complete);
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      if (!send_reply(op, req.session, w.take())) break;
    } else if (op == ipc::Op::kCommit) {
      std::string text;
      uint64_t token = 0;
      const bool has = state->engine.ConsumeCommit(
          static_cast<uintptr_t>(req.session), &text, &token);
      ipc::Writer w;
      w.I32(has ? 1 : 0);
      w.Str(text);
      w.U64(token);
      if (!send_reply(ipc::Op::kCommit, req.session, w.take())) break;
    } else if (op == ipc::Op::kClear) {
      state->engine.Clear(static_cast<uintptr_t>(req.session));
      if (!send_reply(ipc::Op::kClear, req.session, "")) break;
    } else if (op == ipc::Op::kConfirm) {
      uint64_t token = 0;
      uint8_t accepted = 0;
      const bool ok = r.U64(&token) && r.U8(&accepted) &&
                      state->engine.ConfirmCommit(
                          static_cast<uintptr_t>(req.session), token,
                          accepted != 0);
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      if (!send_reply(ipc::Op::kConfirm, req.session, w.take())) break;
    } else if (op == ipc::Op::kForget) {
      std::string code, text;
      const bool ok =
          r.Str(&code) && r.Str(&text) &&
          state->engine.ForgetCommit(static_cast<uintptr_t>(req.session), text);
      (void)code;
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      if (!send_reply(ipc::Op::kForget, req.session, w.take())) break;
    } else if (op == ipc::Op::kToggleSegment) {
      uint64_t version = 0;
      const bool toggled = r.U64(&version) &&
                           state->engine.ToggleSegment(
                               static_cast<uintptr_t>(req.session), version);
      ipc::Writer w;
      w.I32(toggled ? 1 : 0);
      if (!send_reply(ipc::Op::kToggleSegment, req.session, w.take())) break;
    } else if (op == ipc::Op::kForgetLearnedCandidate) {
      uint64_t version = 0;
      int32_t index = -1;
      const bool ok =
          r.U64(&version) && r.I32(&index) && index >= 0 &&
          state->engine.ForgetLearnedCandidate(
              static_cast<uintptr_t>(req.session), static_cast<size_t>(index),
              version);
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      if (!send_reply(ipc::Op::kForgetLearnedCandidate, req.session, w.take()))
        break;
    } else if (op == ipc::Op::kDeploy) {
      std::string res_dir, user_dir;
      r.Str(&res_dir);
      r.Str(&user_dir);
      if (!res_dir.empty() || !user_dir.empty()) {
        state->engine.SetPaths(
            res_dir.empty() ? state->engine.user_data_dir() : res_dir,
            user_dir.empty() ? state->engine.user_data_dir() : user_dir,
            state->engine.shared_data_dir());
      }
      std::string err;
      const bool ok = state->engine.Redeploy(&err);
      {
        std::lock_guard<std::mutex> g(state->sessions_mu);
        state->sessions.clear();
      }
      client_sessions.clear();
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      w.I32(state->engine.fallback() ? 1 : 0);
      w.I32(state->engine.disabled() ? 1 : 0);
      w.Str(state->engine.schema());
      w.Str(state->engine.resources_version());
      w.Str(ok ? "redeployed" : "failed");
      w.Str(err);
      if (!send_reply(ipc::Op::kDeploy, 0, w.take())) break;
    } else if (op == ipc::Op::kOpenUi) {
      ipc::Writer w;
      w.I32(0);  // Linux Phase L1 has no engine-hosted GUI dialogs.
      if (!send_reply(ipc::Op::kOpenUi, 0, w.take())) break;
    } else if (op == ipc::Op::kSettingsGet) {
      autoime::UserSettings s;
      std::string err;
      const bool ok = autoime::LoadUserSettings(state->settings_path, &s, &err);
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      w.I32(s.traditional ? 1 : 0);
      w.I32(s.full_width ? 1 : 0);
      w.I32(s.ascii_punct ? 1 : 0);
      w.I32(s.programmer_mode ? 1 : 0);
      w.U32(s.generation);
      if (!send_reply(ipc::Op::kSettingsGet, 0, w.take())) break;
    } else if (op == ipc::Op::kSettingsSet) {
      autoime::UserSettings s;
      std::string err;
      autoime::LoadUserSettings(state->settings_path, &s, &err);
      int32_t trad = 0, full = 0, punct = 0, prog = 1;
      bool ok = r.I32(&trad) && r.I32(&full) && r.I32(&punct) && r.I32(&prog);
      if (ok) {
        s.traditional = trad != 0;
        s.full_width = full != 0;
        s.ascii_punct = punct != 0;
        s.programmer_mode = prog != 0;
        ok = autoime::SaveUserSettings(state->settings_path, &s, &err);
      }
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      w.Str(ok ? "saved" : err);
      w.U32(s.generation);
      if (!send_reply(ipc::Op::kSettingsSet, 0, w.take())) break;
    } else if (op == ipc::Op::kToggleProgrammerMode) {
      autoime::UserSettings s;
      std::string err;
      bool ok = autoime::LoadUserSettings(state->settings_path, &s, &err);
      if (ok) {
        s.programmer_mode = !s.programmer_mode;
        ok = autoime::SaveUserSettings(state->settings_path, &s, &err);
      }
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      if (!send_reply(ipc::Op::kToggleProgrammerMode, 0, w.take())) break;
    } else if (op == ipc::Op::kLookupOffline) {
      uint8_t kind = 0;
      std::string code;
      uint32_t page = 0;
      bool ok = false;
      bool more = false;
      std::vector<std::string> items;
      if (r.U8(&kind) && r.Str(&code) && r.U32(&page) &&
          kind == static_cast<uint8_t>(autoime::LookupKind::kSymbol)) {
        ok = state->engine.LookupOffline(autoime::LookupKind::kSymbol, code,
                                         page, &items, &more);
      }
      ipc::Writer w;
      w.U8(ok ? 1 : 0);
      w.U8(more ? 1 : 0);
      w.U32(static_cast<uint32_t>(items.size()));
      for (const auto& item : items) w.Str(item);
      if (!send_reply(ipc::Op::kLookupOffline, 0, w.take())) break;
    } else if (op == ipc::Op::kNeuralContext) {
      uint8_t clear = 0;
      std::string text;
      bool ok = false;
      if (r.U8(&clear) && clear <= 1 && r.Str(&text) && text.size() <= 4096 && r.remaining() == 0 &&
          state->engine.HasSession(static_cast<uintptr_t>(req.session))) {
        ok = state->engine.NeuralSetContext(static_cast<uintptr_t>(req.session),
                                           clear != 0, text);
      }
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      if (!send_reply(ipc::Op::kNeuralContext, req.session, w.take())) break;
    } else if (op == ipc::Op::kNeuralPool) {
      autoime::NeuralPool pool;
      pool.status = state->engine.HasSession(static_cast<uintptr_t>(req.session))
                        ? autoime::NeuralPoolStatus::kUnavailable
                        : autoime::NeuralPoolStatus::kUnsupported;
      if (state->engine.HasSession(static_cast<uintptr_t>(req.session)))
        state->engine.EnumerateNeuralPool(static_cast<uintptr_t>(req.session), &pool);
      ipc::Writer w;
      autoime::neural_ipc::WritePoolReply(&w, pool);
      if (!send_reply(ipc::Op::kNeuralPool, req.session, w.take())) break;
    } else if (op == ipc::Op::kNeuralSelect) {
      uint8_t action = 0;
      autoime::NativeCandidateIdentity id;
      int32_t abs_i = -1, end_p = -1;
      autoime::NeuralSelectStatus status = autoime::NeuralSelectStatus::kUnavailable;
      if (r.U8(&action) && action >= 1 && action <= 2 && r.U64(&id.version) &&
          r.I32(&abs_i) && r.I32(&end_p) && r.Str(&id.text) && r.Str(&id.reading) &&
          r.Str(&id.genuine_text) && r.remaining() == 0 &&
          state->engine.HasSession(static_cast<uintptr_t>(req.session))) {
        id.abs_index = abs_i;
        id.end_pos = end_p;
        state->engine.SelectNeuralCandidate(static_cast<uintptr_t>(req.session),
                                           action, id, &status);
      }
      ipc::Writer w;
      w.I32(static_cast<int32_t>(status));
      if (!send_reply(ipc::Op::kNeuralSelect, req.session, w.take())) break;
    } else if (op == ipc::Op::kNeuralPinyinMatch) {
      std::string code, text;
      bool ok = false, match = false;
      if (r.Str(&code) && r.Str(&text) && r.remaining() == 0 &&
          state->engine.HasSession(static_cast<uintptr_t>(req.session))) {
        ok = state->engine.VerifyNeuralPredictionPinyin(
            static_cast<uintptr_t>(req.session), code, text, &match);
      }
      ipc::Writer w;
      w.I32(ok ? 1 : 0);
      w.I32(match ? 1 : 0);
      if (!send_reply(ipc::Op::kNeuralPinyinMatch, req.session, w.take())) break;
    } else if (op == ipc::Op::kNeuralRerankRequest) {
      uint64_t version = 0, token = 0, job_id = 0;
      autoime::NeuralRerankStatus status = autoime::NeuralRerankStatus::kDisabled;
      if (r.U64(&version) && r.U64(&token) && r.remaining() == 0 && version != 0) {
        state->SyncNeuralConfig();
        const uintptr_t sess = static_cast<uintptr_t>(req.session);
        if (!state->engine.HasSession(sess)) {
          status = autoime::NeuralRerankStatus::kStale;
        } else if (!state->neural_jobs.configured()) {
          status = autoime::NeuralRerankStatus::kDisabled;
        } else {
          linux_engine::Utf8Snapshot snap;
          if (!state->engine.GetContext(sess, &snap) || snap.version != version) {
            status = autoime::NeuralRerankStatus::kStale;
          } else {
            autoime::NeuralPool pool;
            if (state->engine.EnumerateNeuralPool(sess, &pool) &&
                pool.status == autoime::NeuralPoolStatus::kOk && pool.rerankable()) {
              job_id = state->neural_jobs.Submit(req.session, token, pool,
                                                state->engine.NeuralContextText(sess));
              status = job_id ? autoime::NeuralRerankStatus::kPending
                              : autoime::NeuralRerankStatus::kDisabled;
            } else {
              status = autoime::NeuralRerankStatus::kNotRerankable;
            }
          }
        }
      }
      ipc::Writer w;
      w.I32(static_cast<int32_t>(status));
      w.U64(job_id);
      if (!send_reply(ipc::Op::kNeuralRerankRequest, req.session, w.take())) break;
    } else if (op == ipc::Op::kNeuralRerankPoll) {
      uint64_t job_id = 0, expected_version = 0;
      autoime::NeuralJobResult res;
      if (r.U64(&job_id) && r.U64(&expected_version) && r.remaining() == 0) {
        state->neural_jobs.PollForSession(job_id, req.session, expected_version, &res);
        res.job_id = job_id;
        if (res.status == autoime::NeuralRerankStatus::kReady) {
          const uintptr_t sess = static_cast<uintptr_t>(req.session);
          linux_engine::Utf8Snapshot snap;
          const bool ok = state->engine.HasSession(sess) && state->engine.GetContext(sess, &snap);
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
      ipc::Writer w;
      w.I32(static_cast<int32_t>(res.status));
      w.Double(res.job_ms);
      w.Double(res.score_ms);
      w.Str(res.detail.substr(0, 128));
      w.U32(static_cast<uint32_t>(res.view.size()));
      for (const auto& v : res.view) autoime::neural_ipc::WriteViewItem(&w, v);
      w.U8(res.has_suggestion ? 1 : 0);
      if (res.has_suggestion) autoime::neural_ipc::WriteViewItem(&w, res.suggestion);
      if (!send_reply(ipc::Op::kNeuralRerankPoll, req.session, w.take())) break;
    } else {
      break;
    }
  }

  for (uint64_t sid : client_sessions) {
    {
      std::lock_guard<std::mutex> g(state->sessions_mu);
      state->sessions.erase(sid);
    }
    state->engine.DestroySession(static_cast<uintptr_t>(sid));
  }
  ::close(client_fd);
  state->active_clients.fetch_sub(1);
}

}  // namespace

int main(int argc, char** argv) {
  Options opts;
  if (!ParseArgs(argc, argv, &opts) || opts.help) {
    std::fprintf(stderr,
                 "usage: autoime-engine [--serve] [--instance TAG] "
                 "[--user-data-dir DIR] [--resources-dir DIR] "
                 "[--shared-data-dir DIR] [--runtime-dir DIR] "
                 "[--settings-file FILE] [--idle-exit-ms MS] "
                 "[--settings-get] [--settings-set k=v,...]\n");
    return opts.help ? 0 : 2;
  }

  const std::string settings_path =
      opts.settings_file.empty() ? autoime::DefaultSettingsPath()
                                 : opts.settings_file;

  if (opts.settings_get) {
    autoime::UserSettings s;
    std::string err;
    if (!autoime::LoadUserSettings(settings_path, &s, &err)) {
      std::fprintf(stderr, "settings-get failed: %s\n", err.c_str());
      return 1;
    }
    std::printf(
        "{\"traditional\":%s,\"full_width\":%s,\"ascii_punct\":%s,"
        "\"programmer_mode\":%s,\"english_candidates\":%s,\"generation\":%u}\n",
        s.traditional ? "true" : "false", s.full_width ? "true" : "false",
        s.ascii_punct ? "true" : "false",
        s.programmer_mode ? "true" : "false",
        s.english_candidates ? "true" : "false", s.generation);
    return 0;
  }

  if (!opts.settings_set.empty()) {
    autoime::UserSettings s;
    std::string err;
    if (!autoime::LoadUserSettings(settings_path, &s, &err) ||
        !ApplySettingsAssignment(opts.settings_set, &s) ||
        !autoime::SaveUserSettings(settings_path, &s, &err)) {
      std::fprintf(stderr, "settings-set failed: %s\n", err.c_str());
      return 1;
    }
    std::printf("{\"ok\":true,\"generation\":%u}\n", s.generation);
    return 0;
  }

  if (!opts.serve) {
    std::fprintf(stderr, "specify --serve, --settings-get, or --settings-set\n");
    return 2;
  }

  if (!opts.diag_log.empty()) diag::Init(opts.diag_log);
  diag::Event("engine", "start");

  const std::string runtime_dir =
      opts.runtime_dir.empty() ? linux_deploy::DefaultRuntimeDir()
                               : opts.runtime_dir;
  if (!linux_ipc::EnsureRuntimeDir(runtime_dir)) {
    std::fprintf(stderr, "cannot prepare runtime dir: %s\n",
                 runtime_dir.c_str());
    return 1;
  }

  linux_ipc::InstanceLock instance_lock;
  bool busy = false;
  if (!instance_lock.Acquire(linux_ipc::LockPath(runtime_dir, opts.instance),
                             &busy)) {
    if (busy) {
      diag::Event("engine", "already_running");
      return 8;
    }
    std::fprintf(stderr, "cannot acquire instance lock in %s\n",
                 runtime_dir.c_str());
    return 1;
  }

  std::signal(SIGINT, OnSignal);
  std::signal(SIGTERM, OnSignal);

  ServerState state;
  state.settings_path = settings_path;
  state.engine.SetExeDir(ExeDir(argv[0]));
  state.engine.SetPaths(opts.resources_dir, opts.user_data_dir,
                        opts.shared_data_dir, runtime_dir);
  state.engine.SetSettingsPath(settings_path);
  state.Touch();

  std::string err;
  if (!state.engine.EnsureReady(&err)) {
    diag::Event("engine", "init_failed");
    std::fprintf(stderr, "engine init warning: %s\n", err.c_str());
  }

  linux_ipc::UdsServer server;
  const std::string sock = linux_ipc::SocketPath(runtime_dir, opts.instance);
  if (!server.Bind(sock)) {
    std::fprintf(stderr, "cannot bind socket: %s\n", sock.c_str());
    return 1;
  }

  diag::Event("engine", "serving");
  std::vector<std::thread> workers;
  server.ServeLoop(
      &g_stop, 200,
      [&]() -> bool {
        if (opts.idle_exit_ms <= 0) return false;
        if (state.active_clients.load() > 0) return false;
        return NowMs() - state.last_activity_ms.load() >=
               static_cast<uint64_t>(opts.idle_exit_ms);
      },
      [&](int client_fd) {
        workers.emplace_back(HandleClient, client_fd, &state);
      });

  g_stop.store(true);
  server.Close();
  for (auto& t : workers) {
    if (t.joinable()) t.join();
  }
  state.engine.Finalize();
  diag::Event("engine", "exit");
  diag::Shutdown();
  return 0;
}
