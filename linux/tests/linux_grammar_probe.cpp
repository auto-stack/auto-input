// PLAN-024 Linux grammar A/B probe: replays frozen long-sentences corpus cases
// against a prepared LinuxRimeEngine and records candidate ranks plus OS-level
// evidence that the .gram file is mapped into this process.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <unistd.h>

#include "linux_deployment.h"
#include "linux_rime_engine.h"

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
  std::string resources, user_dir, shared_dir, corpus_path, only;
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
