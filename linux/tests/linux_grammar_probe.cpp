// PLAN-024 Linux grammar A/B probe; PLAN-025 adds optional --phase pool|neural
// fixed-pool and local neural rerank phases while keeping default output intact.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <unistd.h>

#include "linux_deployment.h"
#include "linux_rime_engine.h"
#include "neural_ort.h"
#include "neural_rank.h"

namespace linux_engine = autoime::linux_engine;
using json = nlohmann::json;

namespace {

std::string ReadText(const std::string& path) {
  std::ifstream in(path);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string FindGramMapping() {
  const std::string maps = ReadText("/proc/self/maps");
  std::istringstream in(maps);
  std::string line;
  while (std::getline(in, line)) {
    if (line.find(".gram") != std::string::npos) {
      const size_t last = line.find_last_of(' ');
      return last == std::string::npos ? line : line.substr(last + 1);
    }
  }
  return "";
}

double ReadMemMb(const char* field) {
  const std::string status = ReadText("/proc/self/status");
  const std::string key = std::string(field) + ":";
  const size_t at = status.find(key);
  if (at == std::string::npos) return 0.0;
  return std::atof(status.c_str() + at + key.size()) / 1024.0;
}

int FindTextRank(const std::vector<std::string>& cands, const std::string& target) {
  if (target.empty()) return 0;
  for (size_t i = 0; i < cands.size(); ++i) {
    if (cands[i] == target) return static_cast<int>(i + 1);
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::string resources, user_dir, shared_dir, corpus_path, only, phase;
  std::string model_path, ort_lib, timeout_s;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto val = [&]() -> std::string {
      return i + 1 < argc ? argv[++i] : "";
    };
    if (a == "--resources-dir") resources = val();
    else if (a == "--user-dir") user_dir = val();
    else if (a == "--shared-dir") shared_dir = val();
    else if (a == "--corpus") corpus_path = val();
    else if (a == "--case") only = val();
    else if (a == "--phase") phase = val();
    else if (a == "--model") model_path = val();
    else if (a == "--ort-lib") ort_lib = val();
    else if (a == "--timeout-ms") timeout_s = val();
    else return 2;
  }
  if (resources.empty() || user_dir.empty() || corpus_path.empty()) return 2;
  std::filesystem::create_directories(std::filesystem::u8path(user_dir));

  std::ifstream cf(corpus_path);
  json doc;
  cf >> doc;

  std::string err;
  const auto t0 = std::chrono::steady_clock::now();
  linux_engine::LinuxRimeEngine engine;
  engine.SetPaths(resources, user_dir, shared_dir, user_dir);
  engine.SetSettingsPath(user_dir + "/settings.ini");
  if (!engine.EnsureReady(&err) || engine.schema() != "autoime_pinyin") {
    std::fprintf(stderr, "engine not ready: %s schema=%s\n", err.c_str(),
                 engine.schema().c_str());
    return 4;
  }
  const double setup_ms = std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now() - t0).count();
  const uintptr_t session = engine.CreateSession();
  if (!session) return 4;

  const std::string compiled_schema = ReadText(
      user_dir + "/build/autoime_pinyin.schema.yaml");
  bool compiled_has_language =
      compiled_schema.find("language:") != std::string::npos &&
      compiled_schema.find("wanxiang-lts") != std::string::npos;

  std::printf("LINUX_GRAMMAR_PREPARE %s\n", json({
      {"setup_ms", setup_ms},
      {"schema", engine.schema()},
      {"compiled_language", compiled_has_language}
  }).dump().c_str());

  int executed = 0;

  if (phase == "pool" || phase == "neural") {
    std::unique_ptr<autoime::OnnxNeuralScorer> scorer;
    bool scorer_ready = false;
    std::string model_status = "disabled", model_sha, model_id, inspect_detail;
    uintmax_t model_bytes = 0;
    uint32_t timeout_ms = autoime::kNeuralInferTimeoutMs;
    double model_load_ms = 0.0;
    if (phase == "neural") {
      if (model_path.empty()) {
        const char* me = std::getenv("AUTOIME_NEURAL_MODEL");
        model_path = me ? me : "";
      }
      if (ort_lib.empty()) {
        const char* oe = std::getenv("AUTOIME_NEURAL_ORT_LIB");
        ort_lib = oe ? oe : "";
      }
      if (!timeout_s.empty()) timeout_ms = static_cast<uint32_t>(std::atoi(timeout_s.c_str()));
      else if (const char* te = std::getenv("AUTOIME_NEURAL_TIMEOUT_MS"))
        timeout_ms = static_cast<uint32_t>(std::atoi(te));
      const auto mt0 = std::chrono::steady_clock::now();
      autoime::NeuralModelSpec spec;
      const char* mfe = std::getenv("AUTOIME_NEURAL_MANIFEST");
      const std::string mpath = (mfe && *mfe) ? mfe : (resources + "/neural-model.json");
      const auto ins = autoime::InspectNeuralModel(mpath,
                                                  model_path, &spec, &inspect_detail);
      model_load_ms = std::chrono::duration<double, std::milli>(
          std::chrono::steady_clock::now() - mt0).count();
      if (ins == autoime::NeuralModelInspect::kReady) {
        model_id = spec.model_id;
        autoime::Sha256FileHex(spec.model_path, &model_bytes, &model_sha, nullptr);
        scorer = std::make_unique<autoime::OnnxNeuralScorer>(spec, ort_lib);
        scorer_ready = scorer->Initialize(&model_status);
        if (scorer_ready) model_status = "ready";
      } else {
        model_status = ins == autoime::NeuralModelInspect::kMissing ? "missing" :
                       ins == autoime::NeuralModelInspect::kDisabled ? "disabled" : "corrupt";
      }
    }
    std::printf("LINUX_NEURAL_MODEL %s\n", json({
        {"status", model_status}, {"model_id", model_id}, {"bytes", model_bytes},
        {"sha256", model_sha}, {"load_ms", model_load_ms}, {"detail", inspect_detail}
    }).dump().c_str());

    int valid_count = 0;
    for (const auto& tc : doc.at("cases")) {
      const std::string id = tc.value("id", std::string());
      if (!only.empty() && id != only) continue;
      const std::string form = tc.value("form", std::string("full"));
      if (form == "raw" || form == "segmented" || form == "cancel") continue;
      ++executed;
      const auto c0 = std::chrono::steady_clock::now();
      engine.Clear(session);
      const std::string keys = tc.value("keys", std::string());
      const std::string target = tc.value("target", std::string());
      const std::string ctx = tc.value("context", std::string());
      for (unsigned char c : keys) {
        const int mods = (c >= 'A' && c <= 'Z') ? 1 : 0;
        engine.ProcessKey(session, static_cast<int>(c), mods);
      }
      if (!ctx.empty()) engine.NeuralSetContext(session, false, ctx);
      linux_engine::Utf8Snapshot pre, post;
      engine.GetContext(session, &pre);
      autoime::NeuralPool pool;
      engine.EnumerateNeuralPool(session, &pool);
      engine.GetContext(session, &post);
      const bool page_preserved =
          pool.status != autoime::NeuralPoolStatus::kOk ? true :
          (pre.version == post.version && pre.page_no == post.page_no &&
           pre.highlighted == post.highlighted && pre.candidates == post.candidates &&
           pre.preedit == post.preedit);
      const auto tm = autoime::ComputeTargetPoolMetrics(pool, target);

      autoime::NeuralPool view_pool = pool;
      std::string nstatus = "native_pool";
      double score_ms = 0.0;
      bool order_changed = false;
      if (phase == "neural" && pool.status == autoime::NeuralPoolStatus::kOk) {
        if (!scorer_ready) {
          nstatus = model_status;
        } else if (!pool.rerankable()) {
          nstatus = "not_rerankable";
        } else {
          std::vector<std::string> mt;
          std::vector<size_t> slots;
          for (size_t i = 0; i < pool.pool.size(); ++i) {
            if (pool.pool[i].movable) { slots.push_back(i); mt.push_back(pool.pool[i].text); }
          }
          std::vector<double> ms, full(pool.pool.size(), 0.0);
          std::string scode;
          if (!scorer->Score(mt, ctx, timeout_ms, &score_ms, &ms, &scode)) {
            nstatus = scode.empty() ? "failed" : scode;
          } else {
            for (size_t k = 0; k < slots.size(); ++k) full[slots[k]] = ms[k];
            const std::vector<size_t> ord = autoime::RerankedPoolOrder(pool, full, 0.0);
            std::vector<autoime::PoolCandidate> ordered;
            for (size_t idx : ord) ordered.push_back(pool.pool[idx]);
            view_pool.pool = ordered;
            nstatus = "ok";
          }
        }
      }
      for (size_t i = 0; i < pool.pool.size() && i < view_pool.pool.size(); ++i)
        if (pool.pool[i].abs_index != view_pool.pool[i].abs_index) order_changed = true;

      std::vector<std::string> view_texts;
      for (const auto& c : view_pool.pool) view_texts.push_back(c.text);
      const int view_rank = FindTextRank(view_texts, target);
      const int page_text_rank = FindTextRank(pre.candidates, target);
      std::string first_page_first = pre.candidates.empty() ? "" : pre.candidates[0];
      std::vector<std::string> top5;
      for (size_t i = 0; i < pre.candidates.size() && i < 5; ++i) top5.push_back(pre.candidates[i]);
      const double ms = std::chrono::duration<double, std::milli>(
          std::chrono::steady_clock::now() - c0).count();
      const bool valid = pool.status == autoime::NeuralPoolStatus::kOk && page_preserved;
      if (valid) ++valid_count;
      std::string target_pool_text = tm.pool_index >= 0 ? pool.pool[tm.pool_index].text : "";
      json pool_arr = json::array();
      for (size_t i = 0; i < pool.pool.size(); ++i) {
        const auto& c = pool.pool[i];
        pool_arr.push_back({
            {"rank", i + 1}, {"abs_index", c.abs_index}, {"text", c.text},
            {"type", c.genuine_type}, {"movable", c.movable}, {"reason", c.protect_reason},
            {"reading", c.reading}
        });
      }
      std::printf("LINUX_NEURAL_ROW %s\n", json({
          {"id", id}, {"group", tc.value("group", std::string())},
          {"status", pool.status == autoime::NeuralPoolStatus::kOk ? "ok" : "error"},
          {"valid", valid}, {"text_rank", page_text_rank == 0 ? tm.text_rank : page_text_rank},
          {"obs_text_rank", tm.text_rank}, {"rank", tm.rank},
          {"cover_rank", tm.rank}, {"view_rank", view_rank}, {"view_cover_rank", view_rank},
          {"top5_hit", page_text_rank > 0 && page_text_rank <= 5},
          {"view_top5_text", view_rank > 0 && view_rank <= 5},
          {"view_top5_cover", view_rank > 0 && view_rank <= 5},
          {"pool_index", tm.pool_index}, {"target_group", tm.group},
          {"first", first_page_first}, {"top5", top5}, {"native_first", first_page_first},
          {"view_first", view_texts.empty() ? "" : view_texts[0]},
          {"view_first_target", !target.empty() && !view_texts.empty() && view_texts[0] == target},
          {"native_pool_top1_target", !pool.pool.empty() && pool.pool[0].text == target},
          {"pool_count", pool.pool.size()}, {"movable_count", pool.movable_count},
          {"leader_trusted", pool.leader_trusted}, {"rerankable", pool.rerankable()},
          {"pool", pool_arr},
          {"termination", pool.termination}, {"raw_scanned", pool.raw_scanned},
          {"page_preserved", page_preserved}, {"neural_status", nstatus},
          {"score_ms", score_ms}, {"order_changed", order_changed},
          {"pool_text_match_independent", target_pool_text},
          {"ms", ms}, {"mapped_gram", FindGramMapping()},
          {"rss_mb", ReadMemMb("VmRSS")}, {"peak_rss_mb", ReadMemMb("VmHWM")}
      }).dump().c_str());
      engine.NeuralSetContext(session, true, "");
      engine.Clear(session);
    }
    engine.DestroySession(session);
    engine.Finalize();
    return (executed > 0 && valid_count == executed) ? 0 : 5;
  }

  for (const auto& tc : doc.at("cases")) {
    const std::string id = tc.value("id", std::string());
    if (!only.empty() && id != only) continue;
    const std::string form = tc.value("form", std::string("full"));
    if (form == "raw" || form == "segmented" || form == "cancel") continue;
    ++executed;
    const auto c0 = std::chrono::steady_clock::now();
    engine.Clear(session);
    const std::string keys = tc.value("keys", std::string());
    const std::string target = tc.value("target", std::string());
    for (unsigned char c : keys) {
      const int mods = (c >= 'A' && c <= 'Z') ? 1 : 0;
      engine.ProcessKey(session, static_cast<int>(c), mods);
    }
    std::vector<std::string> cands;
    linux_engine::Utf8Snapshot snap;
    engine.GetContext(session, &snap);
    cands = snap.candidates;
    int pages = 1;
    const int max_pages = tc.value("scan_pages", 60);
    while (!snap.is_last_page && pages < max_pages && cands.size() < 500) {
      if (!engine.ProcessKey(session, 0xff56, 0)) break;
      if (!engine.GetContext(session, &snap)) break;
      ++pages;
      for (const auto& c : snap.candidates) cands.push_back(c);
    }
    const int rank = FindTextRank(cands, target);
    std::string first = cands.empty() ? "" : cands[0];
    std::vector<std::string> top5;
    for (size_t i = 0; i < cands.size() && i < 5; ++i) top5.push_back(cands[i]);
    const double ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - c0).count();
    const std::string mapped = FindGramMapping();
    engine.Clear(session);
    std::printf("LINUX_GRAMMAR_ROW %s\n", json({
        {"id", id},
        {"group", tc.value("group", std::string())},
        {"target", target},
        {"text_rank", rank},
        {"top5_hit", rank > 0 && rank <= 5},
        {"first", first},
        {"top5", top5},
        {"scanned", cands.size()},
        {"ms", ms},
        {"mapped_gram", mapped},
        {"rss_mb", ReadMemMb("VmRSS")},
        {"peak_rss_mb", ReadMemMb("VmHWM")}
    }).dump().c_str());
  }
  engine.DestroySession(session);
  engine.Finalize();
  return executed > 0 ? 0 : 5;
}
