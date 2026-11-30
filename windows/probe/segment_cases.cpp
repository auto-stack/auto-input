#include "segment_cases.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>

#include "json_mini.h"
#include "../ime/edit_model.h"
#include "../ime/rime_engine.h"

// The console probe reports its own structured evidence.
void ImeLog(const char*, ...) {}

namespace {
using json_mini::Value;
using Clock = std::chrono::steady_clock;

double ElapsedMs(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

bool PlayEvent(RimeEngine& engine, uintptr_t session, uint64_t& token,
               const Value& event) {
  const std::string op = event.str_or("op", "");
  const std::string text = event.str_or("text", "");
  if (op == "input") {
    for (const unsigned char ch : text)
      if (!engine.ProcessKey(session, ch, 0)) return false;
    return !text.empty();
  }
  if (op == "key") {
    int key = 0;
    int mods = 0;
    if (text == "Tab") key = 0xff09;
    else if (text == "Shift+Tab") { key = 0xff09; mods = 1; }
    else if (text == "Space") key = ' ';
    else if (text == "Home") key = 0xff50;
    else if (text == "Backspace") key = 0xff08;
    else if (text == "Escape") key = 0xff1b;
    else if (text == "Enter") key = 0xff0d;
    else if (text == "|") { key = '|'; mods = 1; }
    if (!key) return false;
    const Value* eaten = event.member("eaten");
    return engine.ProcessKey(session, key, mods) == (!eaten || eaten->boolean);
  }
  if (op == "toggle") return engine.ToggleSegment(session);
  if (op == "commit") {
    bool has = false;
    uint64_t found = 0;
    const std::string actual = engine.TakeCommit(session, &has, nullptr, &found);
    if (found) token = found;
    return has == !text.empty() && actual == text;
  }
  if (op == "ack" || op == "duplicate_ack") {
    if (!token || (text != "yes" && text != "no")) return false;
    return engine.ConfirmCommit(session, token, text == "yes") == (op == "ack");
  }
  if (op == "count") {
    const Value* expected = event.member("value");
    return expected && expected->kind == Value::Kind::Number &&
        engine.LearnedCommitCount(session, event.str_or("reading", ""), text) == expected->number;
  }

  RimeEngine::Snapshot snapshot;
  if (!engine.GetContext(session, &snapshot)) return false;
  if (op == "check") {
    const Value* local = event.member("local");
    const Value* available = event.member("available");
    const Value* prefix = event.member("prefix");
    const Value* preedit = event.member("preedit");
    const Value* first = event.member("first");
    return (!local || local->boolean == snapshot.segment_local) &&
        (!available || available->boolean == snapshot.segment_available) &&
        (!prefix || prefix->number == snapshot.segment_prefix_end) &&
        (!preedit || preedit->string == snapshot.preedit_utf8) &&
        (!first || (!snapshot.candidates.empty() &&
                    autoime::Utf8ToUtf16(first->string) == snapshot.candidates.front()));
  }
  if (op != "select" && op != "candidate" && op != "forget" && op != "rank") return false;
  const auto expected = autoime::Utf8ToUtf16(text);
  size_t skipped = 0;
  do {
    const auto candidate = std::find(snapshot.candidates.begin(), snapshot.candidates.end(), expected);
    if (candidate != snapshot.candidates.end()) {
      const auto index = static_cast<size_t>(candidate - snapshot.candidates.begin());
      if (op == "rank") {
        const auto* rank = event.member("value");
        std::printf("SEGMENT_RANK %s position=%zu\n", text.c_str(), skipped + index + 1);
        return rank && rank->kind == Value::Kind::Number && rank->number == skipped + index + 1;
      }
      if (op == "forget") return engine.ForgetLearnedCandidate(session, index, snapshot.version);
      return op == "candidate" || engine.SelectCandidateOnPage(session, index, snapshot.version);
    }
    skipped += snapshot.candidates.size();
    if (snapshot.is_last_page || !engine.ProcessKey(session, 0xff56, 0)) break;
  } while (engine.GetContext(session, &snapshot));
  return false;
}
}  // namespace

int RunSegmentCases(const std::string& path, const std::string& only,
                    const std::string& resources, const std::string& user_dir) {
  std::ifstream file(path, std::ios::binary);
  const std::string payload{std::istreambuf_iterator<char>(file), {}};
  Value root;
  std::string error;
  if (!file || !json_mini::Parse(payload, &root, &error)) {
    std::printf("ERROR [segment-cases] cannot read cases: %s\n", error.c_str());
    return 2;
  }
  const Value* cases = root.member("cases");
  if (!cases || cases->kind != Value::Kind::Array) return 2;

  const auto preparation = Clock::now();
  RimeEngine engine;
  engine.SetPaths(resources, user_dir);
  if (!engine.EnsureReady(&error) || engine.schema() != "autoime_pinyin" || engine.fallback()) {
    std::printf("ERROR [segment-prepare] %s\n", error.c_str());
    return 4;
  }
  std::printf("SEGMENT_PREPARE ms=%.3f\n", ElapsedMs(preparation));
  int matched = 0;
  int failures = 0;
  for (const auto& entry : cases->array) {
    const auto id = entry->str_or("id", "");
    const Value* events = entry->member("events");
    if (id.empty() || !events || events->kind != Value::Kind::Array || events->array.empty()) return 2;
    if (!only.empty() && id != only) continue;
    ++matched;
    const auto start = Clock::now();
    const auto session = engine.CreateSession();
    uint64_t token = 0;
    bool valid = session && engine.SetOption(session, "simplification", true);
    size_t position = 0;
    for (const auto& event : events->array) {
      if (!valid) break;
      ++position;
      valid = PlayEvent(engine, session, token, *event);
    }
    if (session) engine.DestroySession(session);
    const double ms = ElapsedMs(start);
    if (!valid || ms > 10000) ++failures;
    std::printf("SEGMENT_CASE %s events=%zu ms=%.3f %s\n", id.c_str(), position, ms,
                valid && ms <= 10000 ? "pass" : "fail");
  }
  std::printf("SEGMENT_RESULT cases=%d failures=%d\n", matched, failures);
  engine.Shutdown();
  return matched == 0 || failures ? 5 : 0;
}
