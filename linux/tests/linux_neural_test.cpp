// PLAN-025 Linux neural pool, identity selection, view mapping and fault tests.
// Explicit profile Prepare once outside timed cases; each case uses an isolated
// profile copy and asserts its own wall time < 10s including cleanup.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <unistd.h>

#include "linux_deployment.h"
#include "linux_rime_engine.h"
#include "engine_client.h"
#include "neural_job.h"
#include "neural_rank.h"

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace {
int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const std::string& what) {
  ++g_checks;
  if (!ok) {
    ++g_failures;
    std::fprintf(stderr, "FAIL %s\n", what.c_str());
  }
}

double NowMs() {
  return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
}

std::string TempDir(const std::string& tag) {
  const fs::path p = fs::temp_directory_path() /
      ("autoime-neural-" + tag + "-" + std::to_string(::getpid()));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p);
  return p.u8string();
}

std::string SharedDir() {
  const char* s = std::getenv("AUTOIME_RIME_SHARED_DATA_DIR");
  return s ? s : std::string();
}


struct PreparedBase {
  std::string root;
  std::string user_dir;
};

PreparedBase PrepareBase(const std::string& res_dir) {
  PreparedBase b;
  b.root = TempDir("base");
  b.user_dir = b.root + "/user";
  fs::create_directories(b.user_dir);
  std::string err;
  autoime::linux_engine::LinuxRimeEngine engine;
  engine.SetPaths(res_dir, b.user_dir, SharedDir(), b.root);
  engine.SetSettingsPath(b.user_dir + "/settings.ini");
  const bool ready = engine.EnsureReady(&err) && engine.schema() == "autoime_pinyin";
  Check(ready, "PrepareBase engine ready: " + err);
  engine.Finalize();
  return b;
}

void CopyUser(const PreparedBase& base, const std::string& dst) {
  fs::copy(fs::u8path(base.user_dir), fs::u8path(dst),
           fs::copy_options::recursive | fs::copy_options::overwrite_existing);
}

class FakeScorer : public autoime::NeuralScorer {
 public:
  bool Score(const std::vector<std::string>& texts, const std::string&,
             uint32_t, double* elapsed_ms, std::vector<double>* scores,
             std::string* code) override {
    if (mode_ == "timeout") {
      if (elapsed_ms) *elapsed_ms = 51.0;
      *code = "timeout";
      return false;
    }
    if (delay_ms_ > 0) ::usleep(static_cast<useconds_t>(delay_ms_ * 1000));
    scores->assign(texts.size(), 0.0);
    for (size_t i = 0; i < texts.size(); ++i) (*scores)[i] = static_cast<double>(i);
    if (reverse_) std::reverse(scores->begin(), scores->end());
    if (elapsed_ms) *elapsed_ms = delay_ms_;
    *code = "ok";
    return true;
  }
  std::string mode_ = "ok";
  int delay_ms_ = 0;
  bool reverse_ = false;
};

autoime::NeuralPool MakeSyntheticPool() {
  autoime::NeuralPool p;
  p.status = autoime::NeuralPoolStatus::kOk;
  p.version = 100;
  p.input_len = 7;
  p.termination = "exhausted";
  p.has_leader = true;
  auto mk = [](int idx, const char* text, const char* reading) {
    autoime::PoolCandidate c;
    c.abs_index = idx;
    c.end_pos = 7;
    c.text = text;
    c.genuine_text = text;
    c.reading = reading;
    c.genuine_type = "phrase";
    c.outer_type = "phrase";
    c.learned_count = -1;
    return c;
  };
  autoime::PoolCandidate l = mk(0, "公式", "gong shi");
  l.movable = true;
  p.leader = l;
  p.pool.push_back(l);
  autoime::PoolCandidate s = mk(1, "公示", "gong shi");
  s.movable = true;
  p.pool.push_back(s);
  autoime::PoolCandidate c = mk(2, "公司", "gong shi");
  c.movable = true;
  p.pool.push_back(c);
  p.movable_count = 3;
  p.leader_trusted = false;
  return p;
}

int CaseCoreLogic() {
  using namespace autoime;
  const std::string before_checks_fail = "";
  (void)before_checks_fail;
  PoolCandidate c;
  c.text = "公式"; c.genuine_text = "公式"; c.reading = "gong shi";
  c.genuine_type = "phrase"; c.outer_type = "phrase"; c.end_pos = 7; c.learned_count = -1;
  ClassifyPoolCandidate(&c, "gongshi", true);
  Check(c.movable && c.covers_input, "exact gongshi movable");

  c.learned_count = 3;
  ClassifyPoolCandidate(&c, "gongshi", true);
  Check(!c.movable && c.protect_reason == "learned_personal", "learned personal anchored");
  c.learned_count = -1; c.genuine_type = "autoime_personal/phrase";
  ClassifyPoolCandidate(&c, "gongshi", true);
  Check(!c.movable && c.protect_reason == "personal", "personal namespace anchored");
  c.genuine_type = "phrase"; c.reading = "ni hui"; c.text = "你会"; c.end_pos = 2;
  ClassifyPoolCandidate(&c, "nh", true);
  Check(!c.movable && c.protect_reason == "non_exact_code", "jianpin protected non_exact_code");

  NeuralPool sp = MakeSyntheticPool();
  std::vector<double> scores = {0.1, 0.9, 0.5};
  std::vector<size_t> ord = RerankedPoolOrder(sp, scores, 0.0);
  Check(ord == std::vector<size_t>({1, 2, 0}), "rerank order sorts movable by score desc");

  sp.pool[0].movable = false;
  sp.leader.movable = false;
  sp.leader_trusted = true;
  ord = RerankedPoolOrder(sp, scores, 0.0);
  Check(ord == std::vector<size_t>({0, 1, 2}), "leader_trusted keeps native order");

  // View model: swap slot 0 and slot 2 with same-text different-source entries.
  NeuralViewModel view;
  std::vector<NeuralViewItem> base_items(3);
  base_items[0].id = {100, 0, 7, "公式", "gong shi", "公式"};
  base_items[1].id = {100, 1, 7, "同形", "gong shi", "同形"};
  base_items[2].id = {100, 2, 7, "公式", "gong shi", "公式"};  // same display text, different native abs_index
  std::vector<NeuralViewItem> swapped = {base_items[2], base_items[1], base_items[0]};
  view.BeginRequest(11, 100, 7, 3, 5, 0, 0);
  ViewApplyResult ar = view.Complete(11, 100, 5, 100, 7, 3, 0, 0, swapped, nullptr, false);
  Check(ar == ViewApplyResult::kAppliedView && view.active(), "view applied on clean context");
  const NeuralViewItem* click0 = view.MapSlot(0, 100, 7);
  const NeuralViewItem* space_hi = view.MapSlot(view.highlight(), 100, 7);
  const NeuralViewItem* digit3 = view.MapSlot(2, 100, 7);
  Check(click0 && click0->id.abs_index == 2, "click slot 0 maps to native abs_index 2");
  Check(space_hi && space_hi->id.abs_index == 2, "space highlight maps to native abs_index 2");
  Check(digit3 && digit3->id.abs_index == 0, "digit 3 maps to native abs_index 0");
  Check(view.MapSlot(0, 101, 7) == nullptr, "stale version MapSlot refuses selection");
  Check(view.MapSlot(0, 100, 8) == nullptr, "changed focus generation MapSlot refuses selection");
  Check(view.MapSlot(3, 100, 7) == nullptr, "out-of-range MapSlot refuses selection");

  // Late result after typing input (input_epoch advanced) must not reorder visible keys.
  view.Invalidate();
  view.BeginRequest(12, 100, 7, 10, 5, 0, 0);
  NeuralViewCandidate tmp_sug;
  ar = view.Complete(12, 100, 5, 100, 7, 11, 0, 0, swapped, nullptr, false);
  Check(ar == ViewApplyResult::kDiscardStale && !view.active(), "late after input change discarded");

  // Context epoch change discards pending result.
  view.BeginRequest(13, 100, 7, 20, 5, 0, 0);
  ar = view.Complete(13, 100, 6, 100, 7, 20, 0, 0, swapped, nullptr, false);
  Check(ar == ViewApplyResult::kDiscardStale, "context epoch change discards result");

  // Prediction eligibility and hygiene.
  Check(IsCleanPredictionText("公式", 2), "clean prediction text ok");
  Check(!IsCleanPredictionText("公式a", 2), "prediction rejects ASCII");
  Check(!IsCleanPredictionText("公式，", 2), "prediction rejects punctuation");
  Check(!IsCleanPredictionText("式", 2), "prediction rejects <2 chars");
  Check(!PredictionEligible(false, true, false, 500, "计算面积", "gongshi", true, true), "protocol no cap blocks prediction");
  Check(!PredictionEligible(true, true, false, 100, "计算面积", "gongshi", true, true), "pause below 300ms blocks prediction");
  Check(!PredictionEligible(true, true, false, 500, "", "gongshi", true, true), "short input without context blocks prediction");
  Check(!PredictionEligible(true, true, false, 500, "计算面积", "gongshi", false, true), "pinyin mismatch blocks prediction");
  Check(PredictionEligible(true, true, false, 500, "计算面积要用", "gongshi", true, true), "valid context prediction eligible");

  NeuralPool pool = MakeSyntheticPool();
  Check(IsPredictionDuplicate("公式", "公式", pool), "dedup finds existing pool text");
  Check(!IsPredictionDuplicate("恭逢", "恭逢", pool), "new distinct text not duplicate");
  {
    NeuralPool obs_pool = pool;
    ObservedCandidate oc;
    oc.abs_index = 30; oc.text = "池外扫描词";
    obs_pool.observed.push_back(oc);
    Check(!IsPredictionDuplicate("池外扫描词", "池外扫描词", obs_pool),
          "dedup scope is collected pool_width pool rather than raw scan window");
  }
  {
    NeuralContextStore cs;
    const std::string big(4 * 1024 * 1024, 'a');
    cs.Append(7, big);
    Check(cs.Get(7).size() == 128 && cs.Get(7) == std::string(128, 'a') && cs.Epoch(7) == 1,
          "NeuralContextStore bounds multi-megabyte append to last 128 chars without blowup");
  }

  // Model manifest fault classes.
  const std::string res = AUTOIME_TEST_RESOURCES_DIR;
  NeuralModelSpec spec;
  std::string detail;
  Check(InspectNeuralModel(res + "/neural-model.json", "", &spec, &detail) == NeuralModelInspect::kDisabled, "empty model disabled");
  const std::string mdir = TempDir("model-fault");
  Check(InspectNeuralModel(res + "/neural-model.json", mdir + "/none.ort", &spec, &detail) == NeuralModelInspect::kMissing, "missing model file -> missing");
  { std::ofstream f(mdir + "/bad.ort", std::ios::binary); f << "corrupted-model-content"; }
  Check(InspectNeuralModel(res + "/neural-model.json", mdir + "/bad.ort", &spec, &detail) == NeuralModelInspect::kCorrupt, "bad model bytes -> corrupt");
  Check(InspectNeuralModel(mdir + "/no-manifest.json", mdir + "/bad.ort", &spec, &detail) == NeuralModelInspect::kManifestMissing, "missing manifest -> manifest missing");
  std::error_code ec; fs::remove_all(mdir, ec);
  return 0;
}

int CaseNeuralJobCenter() {
  using namespace autoime;
  auto jc = std::make_unique<NeuralJobCenter>();
  auto fake = std::make_shared<FakeScorer>();
  jc->SetScorerFactoryForTests([fake](std::string*) { return std::unique_ptr<NeuralScorer>(new FakeScorer(*fake)); });
  NeuralPool sp = MakeSyntheticPool();
  uint64_t j1 = jc->Submit(1, 1, sp, "");
  NeuralJobResult res;
  // Wait up to 2s for first job.
  for (int i = 0; i < 200 && res.status == NeuralRerankStatus::kPending; ++i) {
    ::usleep(5000);
    res.status = NeuralRerankStatus::kPending;
    jc->Poll(j1, &res);
  }
  Check(j1 != 0 && res.status == NeuralRerankStatus::kReady, "job center completes fake scorer job");
  jc->Shutdown();
  Check(jc->ActiveWorkerCount() == 0, "job center drained after Shutdown");

  // Timeout path through fake factory returning timeout code.
  auto jc2 = std::make_unique<NeuralJobCenter>();
  jc2->SetScorerFactoryForTests([](std::string*) {
    auto s = std::make_unique<FakeScorer>();
    s->mode_ = "timeout";
    return std::unique_ptr<NeuralScorer>(std::move(s));
  });
  uint64_t jt = jc2->Submit(2, 2, sp, "");
  NeuralJobResult r2;
  r2.status = NeuralRerankStatus::kPending;
  for (int i = 0; i < 200 && r2.status == NeuralRerankStatus::kPending; ++i) {
    ::usleep(5000);
    jc2->Poll(jt, &r2);
  }
  Check(r2.status == NeuralRerankStatus::kTimeout && r2.view.empty(), "timeout job returns no view (caller keeps original)");
  jc2->Shutdown();

  // Supersede stale queued job before run.
  auto jc3 = std::make_unique<NeuralJobCenter>();
  jc3->SetScorerFactoryForTests([](std::string*) {
    auto s = std::make_unique<FakeScorer>();
    s->delay_ms_ = 150;
    return std::unique_ptr<NeuralScorer>(std::move(s));
  });
  uint64_t js1 = jc3->Submit(3, 1, sp, "");
  uint64_t js2 = jc3->Submit(3, 2, sp, "");
  NeuralJobResult rs1, rs2;
  rs2.status = NeuralRerankStatus::kPending;
  for (int i = 0; i < 300 && rs2.status == NeuralRerankStatus::kPending; ++i) {
    ::usleep(5000);
    jc3->Poll(js1, &rs1);
    jc3->Poll(js2, &rs2);
  }
  Check(rs1.status == NeuralRerankStatus::kStale && rs2.status == NeuralRerankStatus::kReady, "superseded job stale, latest ready");
  jc3->Shutdown();

  // Session- and source-version-bound PollForSession contract.
  auto jc4 = std::make_unique<NeuralJobCenter>();
  jc4->SetScorerFactoryForTests([](std::string*) {
    auto s = std::make_unique<FakeScorer>();
    return std::unique_ptr<NeuralScorer>(std::move(s));
  });
  NeuralPool vp = sp;
  vp.version = 77;
  const uint64_t j4 = jc4->Submit(123, 1, vp, "");
  NeuralJobResult r4;
  r4.status = NeuralRerankStatus::kPending;
  for (int i = 0; i < 200 && r4.status == NeuralRerankStatus::kPending; ++i) {
    ::usleep(5000);
    jc4->PollForSession(j4, 123, 77, &r4);
  }
  Check(r4.status == NeuralRerankStatus::kReady, "PollForSession matching session and version returns ready");
  NeuralJobResult wrong_sess, wrong_ver;
  jc4->PollForSession(j4, 999, 77, &wrong_sess);
  jc4->PollForSession(j4, 123, 78, &wrong_ver);
  Check(wrong_sess.status == NeuralRerankStatus::kStale && wrong_sess.view.empty() &&
            wrong_ver.status == NeuralRerankStatus::kStale && wrong_ver.view.empty(),
        "PollForSession rejects foreign session and wrong expected_version with empty view");
  jc4->Shutdown();
  return 0;
}

int CaseEnginePoolAndSelect(const PreparedBase& base, const std::string& res_dir) {
  using namespace autoime::linux_engine;
  using namespace autoime;
  const std::string root = TempDir("eng-local");
  const std::string user = root + "/user";
  CopyUser(base, user);
  int fail_before = g_failures;
  LinuxRimeEngine engine;
  engine.SetPaths(res_dir, user, SharedDir(), root);
  engine.SetSettingsPath(user + "/settings.ini");
  std::string err;
  Check(engine.EnsureReady(&err) && engine.schema() == "autoime_pinyin", "local engine ready: " + err);
  const uintptr_t sess = engine.CreateSession();
  for (char ch : std::string("gongshi")) engine.ProcessKey(sess, ch, 0);
  Utf8Snapshot s1, s2;
  engine.GetContext(sess, &s1);
  NeuralPool pool;
  Check(engine.EnumerateNeuralPool(sess, &pool) && pool.status == NeuralPoolStatus::kOk, "pool enum local ok");
  engine.GetContext(sess, &s2);
  Check(s1.version == s2.version && s1.page_no == s2.page_no && s1.highlighted == s2.highlighted &&
        s1.candidates == s2.candidates && s1.preedit == s2.preedit, "pool read preserves page/highlight/version/preedit");
  Check(!pool.pool.empty() && pool.pool.size() <= kNeuralPoolWidth, "pool covers collected within width");

  // Flip to page 2 (Page_Down) and enumerate without page change.
  engine.ProcessKey(sess, 0xff56, 0);
  Utf8Snapshot p2a, p2b;
  engine.GetContext(sess, &p2a);
  NeuralPool pool_p2;
  engine.EnumerateNeuralPool(sess, &pool_p2);
  engine.GetContext(sess, &p2b);
  Check(p2a.page_no == p2b.page_no && p2a.page_no > 0 && p2a.version == p2b.version && p2a.candidates == p2b.candidates,
        "cross-page pool read from page 2 preserves page_no and highlight");

  // Select a non-first pool item by identity (action 1) via local engine.
  engine.Clear(sess);
  for (char ch : std::string("gongshi")) engine.ProcessKey(sess, ch, 0);
  NeuralPool gp;
  engine.EnumerateNeuralPool(sess, &gp);
  Check(gp.pool.size() >= 2, "gongshi pool >=2 for identity selection");
  const PoolCandidate& chosen = gp.pool[1];
  NativeCandidateIdentity id{gp.version, chosen.abs_index, chosen.end_pos, chosen.text, chosen.reading, chosen.genuine_text};
  NeuralSelectStatus st = NeuralSelectStatus::kUnavailable;
  // Wrong text must be rejected without changing page/version.
  NativeCandidateIdentity bad = id;
  bad.text = "错误身份";
  engine.SelectNeuralCandidate(sess, 1, bad, &st);
  Check(st == NeuralSelectStatus::kIdentityMismatch, "wrong text identity rejected");
  // Select the verified candidate by native identity (no intervening version-bumping calls).
  {
    bool pm_ok1 = false, pm_bad1 = false;
    const uintptr_t ps2 = engine.CreateSession();
    for (const char ch : std::string("gong'shi")) engine.ProcessKey(ps2, ch, 0);
    const bool pm_ok_a = engine.VerifyNeuralPredictionPinyin(ps2, "gongshi", "公式", &pm_ok1);
    const bool pm_ok_b = engine.VerifyNeuralPredictionPinyin(ps2, "shishi", "公式", &pm_bad1);
    Check(pm_ok_a && pm_ok1, "Linux pinyin_match apostrophe input exact pinyin true");
    Check(pm_ok_b && !pm_bad1, "Linux pinyin_match mismatched pm_code rejected");
    engine.DestroySession(ps2);
    engine.Clear(sess);
    for (const char ch : std::string("gongshi")) engine.ProcessKey(sess, ch, 0);
    NeuralPool gp_after;
    engine.EnumerateNeuralPool(sess, &gp_after);
    id = NativeCandidateIdentity{gp_after.version, gp_after.pool[1].abs_index, gp_after.pool[1].end_pos,
                                 gp_after.pool[1].text, gp_after.pool[1].reading, gp_after.pool[1].genuine_text};
  }
  engine.SelectNeuralCandidate(sess, 1, id, &st);
  Check(st == NeuralSelectStatus::kSelected, "native identity select succeeds");
  std::string commit;
  uint64_t token = 0;
  bool has_commit = engine.ConsumeCommit(sess, &commit, &token);
  Check(has_commit && commit == chosen.text, "commit text equals chosen native candidate text");

  // Cross-page identity selection: pick item with abs_index >= page_size while on page 1,
  // and later pick abs_index < page_size item while current page_no > 0.
  for (int mode = 0; mode < 2; ++mode) {
    engine.Clear(sess);
    for (char ch : std::string("gongshi")) engine.ProcessKey(sess, ch, 0);
    if (mode == 1) engine.ProcessKey(sess, 0xff56, 0);
    NeuralPool cp;
    engine.EnumerateNeuralPool(sess, &cp);
    Utf8Snapshot csnap;
    engine.GetContext(sess, &csnap);
    const PoolCandidate* target = nullptr;
    for (const auto& pc : cp.pool) {
      if (pc.end_pos != cp.input_len) continue;
      if (mode == 0 && pc.abs_index >= cp.page_size) { target = &pc; break; }
      if (mode == 1 && pc.abs_index < cp.page_size) { target = &pc; break; }
    }
    Check(target != nullptr, mode == 0 ? "found off-page abs_index >= page_size candidate" : "found page-1 abs_index item while on page 2");
    if (target) {
      NativeCandidateIdentity cid{cp.version, target->abs_index, target->end_pos, target->text, target->reading, target->genuine_text};
      NeuralSelectStatus cst = NeuralSelectStatus::kUnavailable;
      engine.SelectNeuralCandidate(sess, 1, cid, &cst);
      std::string ccommit; uint64_t ctok = 0;
      const bool chas = engine.ConsumeCommit(sess, &ccommit, &ctok);
      Check(cst == NeuralSelectStatus::kSelected && chas && ccommit == target->text && (mode == 1 ? csnap.page_no > 0 : csnap.page_no == 0),
            mode == 0 ? "local off-page abs_index>=page_size commits exact candidate" : "local page-2 selection of page-1 global index commits exact candidate");
    }
  }
  // Old version cannot select again (stale rejected).
  engine.SelectNeuralCandidate(sess, 1, id, &st);
  Check(st == NeuralSelectStatus::kStale, "post-commit old version rejected stale");

  // Context store + pinyin verification via Lua.
  engine.NeuralSetContext(sess, true, "");
  engine.NeuralSetContext(sess, false, "计算面积要用");
  Check(engine.NeuralContextText(sess) == "计算面积要用" && engine.NeuralContextEpoch(sess) > 0, "context append stored in memory");
  // Re-type gongshi because earlier selection committed and cleared composition.
  engine.Clear(sess);
  for (char ch : std::string("gongshi")) engine.ProcessKey(sess, ch, 0);
  bool pm = false;
  Check(engine.VerifyNeuralPredictionPinyin(sess, "gongshi", "公式", &pm) && pm, "pinyin_match gongshi -> 公式 true");
  Check(engine.VerifyNeuralPredictionPinyin(sess, "gongshi", "公司", &pm) && !pm, "pinyin_match gongshi -> 公司 false");
  engine.Clear(sess);
  engine.NeuralSetContext(sess, true, "");
  Check(engine.NeuralContextText(sess).empty(), "context clear empties store");

  // Segment local state protects pool and identity select.
  engine.Clear(sess);
  for (char ch : std::string("nihao")) engine.ProcessKey(sess, ch, 0);
  Utf8Snapshot ns;
  engine.GetContext(sess, &ns);
  if (ns.segment_available || engine.ToggleSegment(sess, ns.version)) {
    engine.ToggleSegment(sess, 0);
    Utf8Snapshot s_before;
    engine.GetContext(sess, &s_before);
    if (s_before.segment_local || s_before.segment_prefix_end > 0) {
      NeuralPool lp;
      engine.EnumerateNeuralPool(sess, &lp);
      Check(lp.status == NeuralPoolStatus::kProtectedLocal, "segment local pool protected");
      NativeCandidateIdentity sid = id;
      engine.SelectNeuralCandidate(sess, 1, sid, &st);
      Check(st != NeuralSelectStatus::kSelected, "segment local identity select rejected");
    }
  }
  engine.ProcessKey(sess, 0xff1b, 0);
  engine.Clear(sess);
  engine.DestroySession(sess);
  Check(engine.NeuralContextText(sess).empty(), "DestroySession clears session context");
  engine.Finalize();
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::remove_all(root, ec);
  Check(!fs::exists(root, ec), "local engine temp dir removed");
  (void)fail_before;
  return 0;
}

int CaseUdsOwner(const PreparedBase& base, const std::string& res_dir) {
  using namespace autoime::linux_engine;
  using namespace autoime;
  const std::string root = TempDir("eng-uds");
  const std::string user = root + "/user";
  const std::string rt = root + "/rt";
  fs::create_directories(rt);
  CopyUser(base, user);
  UdsEngineClient client;
  client.SetEngineExe(AUTOIME_TEST_ENGINE_BIN);
  client.SetInstance("nl" + std::to_string(::getpid()));
  client.SetRuntimeDir(rt);
  std::string err;
  const bool connected = client.ConnectOrSpawn({"--resources-dir", res_dir, "--user-data-dir", user, "--shared-data-dir", SharedDir(), "--settings-file", user + "/settings.ini"}, &err);
  Check(connected, "UDS connect/spawn owner: " + err);
  if (!connected) { std::error_code ec; fs::remove_all(root, ec); return 1; }
  Check((client.capabilities() & autoime::ipc::kCapabilityNeuralRank) != 0, "owner advertises kCapabilityNeuralRank");
  uint64_t session = 0;
  Check(client.CreateSession(&session, &err) && session != 0, "UDS CreateSession");
  for (char ch : std::string("gongshi")) { bool consumed_k = false; client.ProcessKey(session, ch, 0, &consumed_k, &err); }
  bool sess_ok = false;
  Utf8Snapshot before, after;
  client.GetContext(session, &before, &sess_ok, &err);
  autoime::NeuralPool pool;
  Check(client.ReadNeuralPool(session, &pool, &err) && pool.status == autoime::NeuralPoolStatus::kOk, "UDS ReadNeuralPool ok");
  Check(pool.observed.size() == pool.raw_scanned && pool.raw_scanned > 0 &&
            !pool.observed.empty() && pool.observed[0].abs_index == 0 &&
            !pool.pool.empty() && pool.pool[0].abs_index >= 0,
        "UDS ReadNeuralPool roundtrips observed scan list and aligned pool items");
  client.GetContext(session, &after, &sess_ok, &err);
  Check(before.version == after.version && before.candidates == after.candidates, "UDS pool read preserves native page");

  autoime::NeuralSelectStatus st = autoime::NeuralSelectStatus::kUnavailable;
  const auto& chosen = pool.pool[1];
  autoime::NativeCandidateIdentity id{pool.version, chosen.abs_index, chosen.end_pos, chosen.text, chosen.reading, chosen.genuine_text};
  Check(client.NeuralSelect(session, 1, id, &st, &err) && st == autoime::NeuralSelectStatus::kSelected, "UDS identity select chosen native");
  bool has_commit = false;
  std::string text;
  uint64_t token = 0;
  client.Commit(session, &has_commit, &text, &token, &err);
  Check(has_commit && text == chosen.text, "UDS committed text matches chosen native candidate");
  client.Confirm(session, token, true, &err);
  client.NeuralSelect(session, 1, id, &st, &err);
  Check(st == autoime::NeuralSelectStatus::kStale, "UDS replay old identity rejected stale");

  client.Clear(session, &err);
  for (char ch : std::string("gongshi")) { bool ck = false; client.ProcessKey(session, ch, 0, &ck, &err); }
  bool ctx_ok = false;
  Check(client.NeuralContext(session, 0, "计算面积要用", &ctx_ok, &err) && ctx_ok, "UDS context append");
  bool pm = false, supported = false;
  client.NeuralPinyinMatch(session, "gongshi", "公示", &pm, &supported, &err);
  Check(supported && pm, "UDS pinyin match gongshi -> 公示 true");
  client.NeuralContext(session, 1, "", &ctx_ok, &err);
  Check(ctx_ok, "UDS context clear");

  // Background rerank over UDS with real model env if configured.
  client.Clear(session, &err);
  client.NeuralContext(session, 1, "", &ctx_ok, &err);
  client.NeuralContext(session, 0, "拟录用名单正在", &ctx_ok, &err);
  std::string best_keys;
  for (const char* cand_keys : {"gongshi", "shishi", "jishi", "gongsi", "xishi"}) {
    client.Clear(session, &err);
    for (const char* p = cand_keys; *p; ++p) {
      bool ck = false;
      client.ProcessKey(session, static_cast<int>(static_cast<unsigned char>(*p)), 0, &ck, &err);
    }
    autoime::NeuralPool cp;
    client.ReadNeuralPool(session, &cp, &err);
    if (cp.status == autoime::NeuralPoolStatus::kOk && cp.rerankable()) {
      best_keys = cand_keys;
      break;
    }
  }
  linux_engine::Utf8Snapshot rsnap;
  client.GetContext(session, &rsnap, &sess_ok, &err);
  uint64_t job_id = 0;
  autoime::NeuralRerankStatus rst = autoime::NeuralRerankStatus::kDisabled;
  bool req_call_ok = client.NeuralRerankRequest(session, rsnap.version, 1, &rst, &job_id, &err);
  Check(req_call_ok, "UDS NeuralRerankRequest transport ok");
  if (std::getenv("AUTOIME_NEURAL_MODEL") && !best_keys.empty()) {
    bool any_ok_outcome = false;
    int final_status = -1;
    for (int attempt = 0; attempt < 2 && !any_ok_outcome; ++attempt) {
      if (attempt == 1) {
        client.Clear(session, &err);
        for (const char* p = best_keys.c_str(); *p; ++p) {
          bool ck = false;
          client.ProcessKey(session, static_cast<int>(static_cast<unsigned char>(*p)), 0, &ck, &err);
        }
        client.GetContext(session, &rsnap, &sess_ok, &err);
        client.NeuralRerankRequest(session, rsnap.version, 2, &rst, &job_id, &err);
      }
      if (job_id == 0) continue;
      if (attempt == 0) {
        uint64_t other_session = 0;
        if (client.CreateSession(&other_session, &err) && other_session != 0) {
          autoime::NeuralJobResult wrong_jr;
          Check(client.NeuralRerankPoll(other_session, job_id, rsnap.version, &wrong_jr, &err) &&
                    wrong_jr.status == autoime::NeuralRerankStatus::kStale && wrong_jr.view.empty(),
                "UDS poll of another session job_id returns kStale without leaking view");
          client.DestroySession(other_session, &err);
        }
      }
      autoime::NeuralJobResult jr;
      jr.status = autoime::NeuralRerankStatus::kPending;
      const auto rdl = std::chrono::steady_clock::now() + std::chrono::seconds(4);
      while (std::chrono::steady_clock::now() < rdl && jr.status == autoime::NeuralRerankStatus::kPending) {
        client.NeuralRerankPoll(session, job_id, rsnap.version, &jr, &err);
        if (jr.status == autoime::NeuralRerankStatus::kPending) ::usleep(5000);
      }
      final_status = static_cast<int>(jr.status);
      if (jr.status == autoime::NeuralRerankStatus::kReady ||
          jr.status == autoime::NeuralRerankStatus::kSuggestionOnly) {
        any_ok_outcome = true;
        linux_engine::Utf8Snapshot cur_snap;
        client.GetContext(session, &cur_snap, &sess_ok, &err);
        Check(cur_snap.version == rsnap.version, "UDS background job kept native version");
        if (jr.status == autoime::NeuralRerankStatus::kReady && !jr.view.empty()) {
          const auto& v0 = jr.view[0];
          autoime::NativeCandidateIdentity vid{rsnap.version, v0.id.abs_index, v0.id.end_pos,
                                               v0.id.text, v0.id.reading, v0.id.genuine_text};
          autoime::NeuralSelectStatus vst = autoime::NeuralSelectStatus::kUnavailable;
          Check(client.NeuralSelect(session, 1, vid, &vst, &err) && vst == autoime::NeuralSelectStatus::kSelected,
                "select first item of reranked view by native identity over UDS");
          bool vhas = false; std::string vtext; uint64_t vtok = 0;
          client.Commit(session, &vhas, &vtext, &vtok, &err);
          Check(vhas && vtext == v0.id.text, "reranked view first item commits exact native text once");
          if (vtok) client.Confirm(session, vtok, true, &err);
        }
      }
    }
    std::printf("UDS_RERANK_OUTCOME any_ok=%d final_status=%d\n", any_ok_outcome ? 1 : 0, final_status);
    Check(any_ok_outcome, "UDS real model background job reaches ready/suggestion outcome");
  } else if (std::getenv("AUTOIME_NEURAL_MODEL")) {
    Check(rst == autoime::NeuralRerankStatus::kNotRerankable || rst == autoime::NeuralRerankStatus::kDisabled,
          "non-rerankable pool rejected cleanly at owner");
  } else {
    Check(rst == autoime::NeuralRerankStatus::kDisabled || rst == autoime::NeuralRerankStatus::kNotRerankable,
          "UDS rerank without model env returns disabled (or pool non-rerankable)");
  }

  client.DestroySession(session, &err);
  client.Shutdown(&err);
  client.Disconnect();
  // Wait for socket/owner exit before removing root.
  for (int i = 0; i < 50; ++i) {
    std::error_code ec;
    if (!fs::exists(rt)) break;
    ::usleep(20000);
  }
  std::error_code ec;
  fs::remove_all(root, ec);
  Check(!fs::exists(root, ec), "UDS temp root removed after owner shutdown");
  return 0;
}

}  // namespace

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  const char* res_env = std::getenv("AUTOIME_TEST_RESOURCES_DIR");
  const std::string res_dir = (res_env && *res_env) ? res_env : std::string(AUTOIME_TEST_RESOURCES_DIR);
  if (res_dir.empty()) return 2;

  const double prep_t0 = NowMs();
  PreparedBase base = PrepareBase(res_dir);
  const double prep_ms = NowMs() - prep_t0;
  std::printf("NEURAL_PREPARE ms=%.3f failures=%d\n", prep_ms, g_failures);

  struct C { const char* name; int kind; };
  const C cases[] = {
      {"neural_core_logic", 0},
      {"neural_job_faults", 1},
      {"neural_engine_local", 2},
      {"neural_uds_owner", 3},
  };
  for (const C& c : cases) {
    const int f0 = g_failures;
    const double t0 = NowMs();
    if (c.kind == 0) CaseCoreLogic();
    else if (c.kind == 1) CaseNeuralJobCenter();
    else if (c.kind == 2) CaseEnginePoolAndSelect(base, res_dir);
    else CaseUdsOwner(base, res_dir);
    const double wall_ms = NowMs() - t0;
    std::printf("CASE %s ms=%.3f failures=%d\n", c.name, wall_ms, g_failures - f0);
    if (wall_ms > 10000.0) {
      std::fprintf(stderr, "FAIL case exceeded 10s budget: %s %.3fms\n", c.name, wall_ms);
      ++g_failures;
    }
  }
  std::error_code ec;
  fs::remove_all(base.root, ec);
  std::printf("SUMMARY {\"cases\":4,\"checks\":%d,\"failures\":%d}\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 5;
}
