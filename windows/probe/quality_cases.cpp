#include "quality_cases.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <windows.h>
#include <psapi.h>
#include <set>
#include <vector>

#pragma comment(lib, "psapi.lib")

#include "json_mini.h"
#include "../engine/engine_client.h"
#include "../ime/deployment.h"
#include "../ime/edit_model.h"
#include "../ime/rime_engine.h"

namespace {
using json_mini::Value;
using Clock = std::chrono::steady_clock;
constexpr int kPageDown = 0xff56;
constexpr int kEscape = 0xff1b;
constexpr int kBackspace = 0xff08;
constexpr int kEnter = 0xff0d;
constexpr int kRankPages = 1200;
constexpr int kPlayPages = 5;

std::string Quote(const std::string& text) {
  std::string out = "\"";
  for (unsigned char ch : text) {
    if (ch == '"' || ch == '\\') out += '\\';
    if (ch < 0x20) {
      char escaped[7];
      std::snprintf(escaped, sizeof escaped, "\\u%04x", static_cast<unsigned>(ch));
      out += escaped;
    } else {
      out += static_cast<char>(ch);
    }
  }
  return out + '"';
}

bool HasArray(const Value* value) {
  return value && value->kind == Value::Kind::Array && !value->array.empty();
}

std::string Utf8(const std::wstring& text) {
  if (text.empty()) return {};
  const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(),
      static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
  std::string result(static_cast<size_t>(length), '\0');
  if (length) WideCharToMultiByte(CP_UTF8, 0, text.data(),
      static_cast<int>(text.size()), result.data(), length, nullptr, nullptr);
  return result;
}

struct Input {
  std::string keys;
  std::string target;
  std::string op = "candidate";
  std::string commit;
};

Input ReadInput(const Value& entry) {
  Input input;
  input.keys = entry.str_or("keys", "");
  input.target = entry.str_or("target", "");
  input.op = entry.str_or("op", "candidate");
  input.commit = entry.str_or("commit", input.op == "partial" ? "" : input.target);
  return input;
}

struct MenuMatch {
  RimeEngine::Snapshot page;
  std::vector<std::wstring> first_page;
  int rank = 0;
  int scanned = 0;
  int flips = 0;
  bool last = false;
  bool ok = true;
};

bool Type(RimeEngine& engine, uintptr_t session, const std::string& keys,
          bool consumed = true) {
  for (unsigned char ch : keys) {
    const int shift = ch >= 'A' && ch <= 'Z' ? 1 : 0;
    if (engine.ProcessKey(session, ch, shift) != consumed) return false;
  }
  return true;
}

MenuMatch Search(RimeEngine& engine, uintptr_t session, const Input& input,
                 bool selecting) {
  MenuMatch match;
  const std::wstring target = autoime::Utf8ToUtf16(input.target);
  const bool partial = input.op == "partial";
  int previous_page = -1;
  for (int pass = 0; pass < (selecting ? kPlayPages : kRankPages); ++pass) {
    if (!engine.GetContext(session, &match.page) || match.page.page_no <= previous_page) {
      match.ok = false;
      break;
    }
    previous_page = match.page.page_no;
    if (pass == 0) {
      match.first_page = match.page.candidates;
    }
    match.last = match.page.is_last_page;
    for (size_t index = 0; index < match.page.candidates.size(); ++index) {
      ++match.scanned;
      if (match.page.candidates[index] != target) continue;
      const bool matched = selecting
          ? engine.SelectCandidateOnPage(session, index, match.page.version, !partial)
          : engine.CandidateCoversInput(session, index) != partial;
      if (matched) {
        match.rank = match.scanned;
        return match;
      }
    }
    if (match.last || pass + 1 == (selecting ? kPlayPages : kRankPages)) break;
    if (!engine.ProcessKey(session, kPageDown, 0)) {
      match.ok = false;
      break;
    }
    ++match.flips;
  }
  return match;
}

void PrintMenu(const Input& input, const MenuMatch& match) {
  std::printf("{\"keys\":%s,\"target\":%s,\"op\":%s,\"rank\":%d,"
              "\"top5\":%s,\"scanned\":%d,\"status\":\"%s\",\"first_page\":[",
              Quote(input.keys).c_str(), Quote(input.target).c_str(),
              Quote(input.op).c_str(), match.rank,
              match.rank > 0 && match.rank <= 5 ? "true" : "false", match.scanned,
              !match.ok ? "error" : match.rank > 0 ? "found" :
              match.last ? "absent" : "not_scanned");
  for (size_t i = 0; i < match.first_page.size(); ++i) {
    if (i) std::putchar(',');
    std::printf("%s", Quote(Utf8(match.first_page[i])).c_str());
  }
  std::printf("]}");
}

bool SetDefaults(RimeEngine& engine, uintptr_t session) {
  return session && engine.SetOption(session, "ascii_mode", false) &&
      engine.SetOption(session, "simplification", true) &&
      engine.SetOption(session, "full_shape", false) &&
      engine.SetOption(session, "ascii_punct", false);
}

struct Playback {
  std::string text;
  int confirmations = 0;
  int flips = 0;
  int switches = 0;
  int literal_keys = 0;
  std::vector<std::string> commits;
  std::vector<std::pair<Input, MenuMatch>> selections;
  bool ok = true;
  bool missing = false;
};

bool Take(RimeEngine& engine, uintptr_t session, Playback& play,
          const std::string& expected) {
  bool has = false;
  uint64_t token = 0;
  const std::string text = engine.TakeCommit(session, &has, nullptr, &token);
  if (has) {
    play.commits.push_back(text);
    play.text += text;
    if (!engine.ConfirmCommit(session, token, text == expected))
      return false;
  }
  return has == !expected.empty() && text == expected;
}

bool Step(RimeEngine& engine, uintptr_t session, const Input& input,
          Playback& play) {
  if (input.op == "direct") {
    if (!engine.SetOption(session, "ascii_mode", true)) return false;
    ++play.switches;
    const bool typed = Type(engine, session, input.keys, false);
    const bool restored = engine.SetOption(session, "ascii_mode", false);
    if (restored) ++play.switches;
    if (!typed || !restored || !Take(engine, session, play, "")) return false;
    play.literal_keys += static_cast<int>(input.keys.size());
    play.text += input.keys;
    return input.keys == input.target;
  }
  if (!Type(engine, session, input.keys)) return false;
  if (input.op == "cancel") {
    RimeEngine::Snapshot snapshot;
    return engine.ProcessKey(session, kEscape, 0) &&
        engine.GetContext(session, &snapshot) && !snapshot.is_composing &&
        Take(engine, session, play, "");
  }
  if (input.op == "raw") {
    play.literal_keys += static_cast<int>(input.keys.size());
    return engine.ProcessKey(session, kEnter, 0) && Take(engine, session, play, input.target);
  }
  if (input.op != "candidate" && input.op != "partial") return false;
  auto match = Search(engine, session, input, true);
  play.flips += match.flips;
  if (!match.ok) return false;
  if (!match.rank) {
    play.missing = true;
    return false;
  }
  ++play.confirmations;
  play.selections.emplace_back(input, std::move(match));
  if (!Take(engine, session, play, input.commit)) return false;
  RimeEngine::Snapshot remaining;
  return engine.GetContext(session, &remaining) &&
      remaining.is_composing == (input.op == "partial") &&
      (input.op != "partial" || !remaining.preedit_utf8.empty());
}

bool PrintRank(RimeEngine& engine, uintptr_t session, const Value& entry) {
  const Input whole = ReadInput(entry);
  const Value* steps = entry.member("steps");
  bool ok = true;
  bool first = true;
  const auto rank = [&](const Input& input) {
    if (input.op != "candidate" || input.keys.empty()) return;
    if (!first) std::putchar(',');
    first = false;
    MenuMatch menu;
    if (Type(engine, session, input.keys)) menu = Search(engine, session, input, false);
    else menu.ok = false;
    PrintMenu(input, menu);
    ok = ok && menu.ok;
    engine.ClearComposition(session);
  };
  std::printf("\"menus\":[");
  rank(whole);
  if (HasArray(steps) && entry.str_or("form", "") != "partial") {
    for (const auto& step : steps->array) rank(ReadInput(*step));
  }
  std::putchar(']');
  return ok;
}

Playback Play(RimeEngine& engine, uintptr_t session, const Value& entry) {
  const Input whole = ReadInput(entry);
  const Value* steps = entry.member("steps");
  Playback play;
  if (!whole.keys.empty() && Step(engine, session, whole, play)) return play;
  if (whole.keys.empty() || (play.missing && HasArray(steps))) {
    engine.ClearComposition(session);
    play.missing = false;
    if (HasArray(steps)) {
      for (const auto& step : steps->array) {
        if (!Step(engine, session, ReadInput(*step), play)) {
          play.ok = false;
          break;
        }
      }
      return play;
    }
  }
  play.ok = false;
  return play;
}

void PrintPlayback(const Playback& play, const std::string& expected) {
  std::printf("{\"success\":%s,\"text\":%s,\"confirmations\":%d,"
              "\"flips\":%d,\"switches\":%d,\"literal_keys\":%d,\"commits\":[",
              play.ok && play.text == expected ? "true" : "false",
              Quote(play.text).c_str(), play.confirmations, play.flips,
              play.switches, play.literal_keys);
  for (size_t i = 0; i < play.commits.size(); ++i) {
    if (i) std::putchar(',');
    std::printf("%s", Quote(play.commits[i]).c_str());
  }
  std::printf("],\"selections\":[");
  for (size_t i = 0; i < play.selections.size(); ++i) {
    if (i) std::putchar(',');
    PrintMenu(play.selections[i].first, play.selections[i].second);
  }
  std::printf("]}");
}

std::vector<std::string> DrainCommits(RimeEngine& engine, uintptr_t session) {
  std::vector<std::string> out;
  for (int i = 0; i < 32; ++i) {
    bool has = false;
    uint64_t token = 0;
    const std::string text = engine.TakeCommit(session, &has, nullptr, &token);
    if (!has) break;
    out.push_back(text);
    engine.ConfirmCommit(session, token, false);
  }
  return out;
}

std::string JoinCommits(const std::vector<std::string>& items) {
  std::string joined;
  for (const auto& item : items) joined += item;
  return joined;
}

void PrintUtf8Array(const std::vector<std::string>& items) {
  std::putchar('[');
  for (size_t i = 0; i < items.size(); ++i) {
    if (i) std::putchar(',');
    std::printf("%s", Quote(items[i]).c_str());
  }
  std::putchar(']');
}

void PrintWideArray(const std::vector<std::wstring>& items, size_t limit) {
  std::putchar('[');
  const size_t n = (std::min)(items.size(), limit);
  for (size_t i = 0; i < n; ++i) {
    if (i) std::putchar(',');
    std::printf("%s", Quote(Utf8(items[i])).c_str());
  }
  std::putchar(']');
}

std::string Page1Top1(const RimeEngine::Snapshot& snap) {
  return snap.candidates.empty() ? "" : Utf8(snap.candidates[0]);
}

int WidePage1Rank(const RimeEngine::Snapshot& snap, const std::string& target) {
  if (target.empty()) return 0;
  const std::wstring want = autoime::Utf8ToUtf16(target);
  for (size_t i = 0; i < snap.candidates.size(); ++i) {
    if (snap.candidates[i] == want) return static_cast<int>(i + 1);
  }
  return 0;
}

int FirstCoverPageRank(RimeEngine& engine, uintptr_t session) {
  for (size_t i = 0; i < 5; ++i) {
    if (engine.CandidateCoversInput(session, i)) return static_cast<int>(i + 1);
  }
  return 0;
}

double PercentileOf(std::vector<double> values, double fraction) {
  if (values.empty()) return 0.0;
  std::sort(values.begin(), values.end());
  size_t index = static_cast<size_t>(fraction * values.size());
  if (index >= values.size()) index = values.size() - 1;
  return values[index];
}

bool TypeTimed(RimeEngine& engine, uintptr_t session, const std::string& keys,
               std::vector<double>* key_ms, std::vector<std::string>* commits,
               int* first_auto_commit_key) {
  for (size_t i = 0; i < keys.size(); ++i) {
    const unsigned char ch = static_cast<unsigned char>(keys[i]);
    const int shift = ch >= 'A' && ch <= 'Z' ? 1 : 0;
    const auto start = Clock::now();
    engine.ProcessKey(session, ch, shift);
    RimeEngine::Snapshot snap;
    const bool got = engine.GetContext(session, &snap);
    key_ms->push_back(
        std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    const size_t before = commits->size();
    const auto added = DrainCommits(engine, session);
    commits->insert(commits->end(), added.begin(), added.end());
    if (first_auto_commit_key && *first_auto_commit_key == 0 &&
        commits->size() > before) {
      *first_auto_commit_key = static_cast<int>(i + 1);
    }
    if (!got) return false;
  }
  return true;
}

bool PrintBoundary(RimeEngine& engine, uintptr_t session1,
                   const Value& entry) {
  const std::string keys = entry.str_or("keys", "");
  const std::string target = entry.str_or("target", "");
  const std::string segment_keys = entry.str_or("segment_keys", "");
  const Value* back = entry.member("backspace");
  int backspace = back && back->kind == Value::Kind::Number
                      ? static_cast<int>(back->number) : 1;
  if (backspace < 0 || backspace > static_cast<int>(keys.size())) return false;

  bool ok = session1 && SetDefaults(engine, session1);
  std::vector<double> key_ms1;
  std::vector<std::string> auto1;
  int first_auto_key = 0;
  ok = ok && TypeTimed(engine, session1, keys, &key_ms1, &auto1, &first_auto_key);
  RimeEngine::Snapshot straight;
  ok = ok && engine.GetContext(session1, &straight);
  const std::string straight_raw = engine.RawInput(session1);
  const std::string straight_preedit = straight.preedit_utf8;
  const std::string straight_top1 = Page1Top1(straight);
  const int cover_rank = engine.remote() ? 0 : FirstCoverPageRank(engine, session1);

  const auto session2 = engine.CreateSession();
  ok = ok && session2 && SetDefaults(engine, session2);
  std::vector<double> key_ms2;
  std::vector<std::string> auto2;
  int unused_first = 0;
  ok = ok && TypeTimed(engine, session2, keys, &key_ms2, &auto2, &unused_first);
  for (int i = 0; i < backspace; ++i) {
    engine.ProcessKey(session2, kBackspace, 0);
  }
  RimeEngine::Snapshot after_back;
  ok = ok && engine.GetContext(session2, &after_back);
  const std::string back_raw = engine.RawInput(session2);
  const auto back_commits = DrainCommits(engine, session2);
  std::string tail = backspace > 0 ? keys.substr(keys.size() - backspace) : "";
  std::vector<double> retype_ms;
  std::vector<std::string> retype_auto;
  ok = ok && TypeTimed(engine, session2, tail, &retype_ms, &retype_auto, nullptr);
  RimeEngine::Snapshot retyped;
  ok = ok && engine.GetContext(session2, &retyped);
  const std::string retype_raw = engine.RawInput(session2);
  const std::string retype_preedit = retyped.preedit_utf8;
  const std::string retype_top1 = Page1Top1(retyped);
  const bool retype_matches =
      retype_preedit == straight_preedit && retype_top1 == straight_top1 &&
      (engine.remote() || retype_raw == keys);
  ok = ok && engine.ProcessKey(session2, ' ', 0);
  const auto space_commits_vec = DrainCommits(engine, session2);
  RimeEngine::Snapshot after_space;
  ok = ok && engine.GetContext(session2, &after_space);
  const std::string space_text = JoinCommits(space_commits_vec);
  engine.DestroySession(session2);

  bool segment_ok = true;
  std::string segment_preedit;
  std::string segment_top1;
  bool segment_cancel_clean = true;
  if (!segment_keys.empty()) {
    const auto session3 = engine.CreateSession();
    segment_ok = SetDefaults(engine, session3);
    std::vector<double> seg_ms;
    std::vector<std::string> seg_auto;
    segment_ok = segment_ok &&
        TypeTimed(engine, session3, segment_keys, &seg_ms, &seg_auto, nullptr);
    RimeEngine::Snapshot seg_snap;
    segment_ok = segment_ok && engine.GetContext(session3, &seg_snap);
    segment_preedit = seg_snap.preedit_utf8;
    segment_top1 = Page1Top1(seg_snap);
    segment_ok = segment_ok && engine.ProcessKey(session3, kEscape, 0);
    RimeEngine::Snapshot after_esc;
    segment_ok = segment_ok && engine.GetContext(session3, &after_esc);
    const auto esc_commits = DrainCommits(engine, session3);
    segment_cancel_clean = !after_esc.is_composing && esc_commits.empty() &&
        JoinCommits(seg_auto).empty();
    engine.DestroySession(session3);
    ok = ok && segment_ok;
  }

  std::vector<double> warm_ms;
  for (size_t i = key_ms1.size() > 5 ? 5 : 0; i < key_ms1.size(); ++i)
    warm_ms.push_back(key_ms1[i]);

  std::printf("\"raw_input\":");
  if (engine.remote()) std::printf("null");
  else std::printf("%s", Quote(straight_raw).c_str());
  std::printf(",\"raw_matches_keys\":");
  if (engine.remote()) std::printf("null");
  else std::printf("%s", straight_raw == keys ? "true" : "false");
  std::printf(",\"expected_letters\":%d,\"preedit\":%s,\"is_composing\":%s,"
              "\"auto_commits\":",
              static_cast<int>(keys.size()), Quote(straight_preedit).c_str(),
              straight.is_composing ? "true" : "false");
  PrintUtf8Array(auto1);
  std::printf(",\"auto_commit_count\":%d,\"first_auto_commit_key\":%d,"
              "\"top1\":%s,\"page1\":",
              static_cast<int>(auto1.size()), first_auto_key,
              Quote(straight_top1).c_str());
  PrintWideArray(straight.candidates, 5);
  std::printf(",\"target_page1_rank\":%d,\"cover_rank_page1\":%d,"
              "\"backspace\":%d,\"after_backspace_raw\":",
              WidePage1Rank(straight, target), cover_rank, backspace);
  if (engine.remote()) std::printf("null");
  else std::printf("%s", Quote(back_raw).c_str());
  std::printf(",\"after_backspace_preedit\":%s,\"backspace_commits\":",
              Quote(after_back.preedit_utf8).c_str());
  PrintUtf8Array(back_commits);
  std::printf(",\"after_retype_raw\":");
  if (engine.remote()) std::printf("null");
  else std::printf("%s", Quote(retype_raw).c_str());
  std::printf(",\"after_retype_preedit\":%s,\"retype_top1\":%s,"
              "\"retype_matches_straight\":%s,\"space_text\":%s,"
              "\"space_commit_count\":%d,\"space_remaining_preedit\":%s,"
              "\"space_is_composing\":%s,\"segment_keys\":%s,"
              "\"segment_preedit\":%s,\"segment_top1\":%s,"
              "\"segment_cancel_clean\":%s,\"warm_key_samples\":%d,"
              "\"warm_key_p50_ms\":%.3f,\"warm_key_p95_ms\":%.3f",
              Quote(retype_preedit).c_str(), Quote(retype_top1).c_str(),
              retype_matches ? "true" : "false", Quote(space_text).c_str(),
              static_cast<int>(space_commits_vec.size()),
              Quote(after_space.preedit_utf8).c_str(),
              after_space.is_composing ? "true" : "false",
              Quote(segment_keys).c_str(), Quote(segment_preedit).c_str(),
              Quote(segment_top1).c_str(),
              segment_cancel_clean ? "true" : "false",
              static_cast<int>(warm_ms.size()), PercentileOf(warm_ms, 0.50),
              PercentileOf(warm_ms, 0.95));
  return ok;
}

bool PrintSentencePool(RimeEngine& engine, uintptr_t session,
                       const Value& entry) {
  const Input input = ReadInput(entry);
  const bool skipped = input.op != "candidate" || input.keys.empty();
  const bool input_ok = skipped || (session && SetDefaults(engine, session) &&
      Type(engine, session, input.keys));
  const Value* pages_value = entry.member("scan_pages");
  int max_pages = pages_value && pages_value->kind == Value::Kind::Number
                      ? static_cast<int>(pages_value->number) : 80;
  if (max_pages < 1 || max_pages > kRankPages) max_pages = 80;
  std::vector<std::string> alternatives;
  if (const Value* alt = entry.member("alternatives")) {
    if (alt->kind == Value::Kind::Array) {
      for (const auto& item : alt->array)
        alternatives.push_back(item->str_or("", ""));
    }
  }
  RimeEngine::Snapshot page;
  std::vector<std::wstring> first_page;
  std::vector<std::string> pool_texts;
  std::vector<std::string> pool_comments;
  std::vector<int> pool_ranks;
  uint64_t first_version = 0;
  int rank = 0, text_rank = 0, alt_rank = 0, scanned = 0, flips = 0;
  int pool_count = 0, pages_scanned = 0;
  bool last = skipped, ok = input_ok;
  int previous_page = -1;
  for (int pass = 0; !skipped && pass < max_pages; ++pass) {
    if (!engine.GetContext(session, &page) || page.page_no <= previous_page) {
      ok = false;
      break;
    }
    previous_page = page.page_no;
    ++pages_scanned;
    if (pass == 0) {
      first_page = page.candidates;
      first_version = page.version;
    }
    last = page.is_last_page;
    for (size_t index = 0; index < page.candidates.size(); ++index) {
      ++scanned;
      const bool covers = engine.CandidateCoversInput(session, index);
      const std::string text = Utf8(page.candidates[index]);
      if (covers) {
        ++pool_count;
        if (pool_texts.size() < 20) {
          pool_texts.push_back(text);
          pool_comments.push_back(index < page.comments.size()
                                      ? Utf8(page.comments[index]) : "");
          pool_ranks.push_back(scanned);
        }
      }
      if (!input.target.empty() && text == input.target) {
        if (text_rank == 0) text_rank = scanned;
        if (covers && rank == 0) rank = scanned;
      }
      if (alt_rank == 0 && covers &&
          std::find(alternatives.begin(), alternatives.end(), text) !=
              alternatives.end()) {
        alt_rank = scanned;
      }
    }
    if (last || rank > 0 || pass + 1 == max_pages) break;
    if (!engine.ProcessKey(session, kPageDown, 0)) {
      ok = false;
      break;
    }
    ++flips;
  }
  engine.ClearComposition(session);

  std::printf("\"keys\":%s,\"target\":%s,\"first\":%s,\"top5\":",
              Quote(input.keys).c_str(), Quote(input.target).c_str(),
              Quote(first_page.empty() ? "" : Utf8(first_page[0])).c_str());
  PrintWideArray(first_page, 5);
  std::printf(",\"rank\":%d,\"text_rank\":%d,\"alt_rank\":%d,"
              "\"top5_hit\":%s,\"status\":\"%s\",\"scanned\":%d,"
              "\"pages_scanned\":%d,\"flips\":%d,\"last\":%s,"
              "\"pool_count\":%d,\"snapshot_version\":%llu,\"pool\":[",
              rank, text_rank, alt_rank,
              rank > 0 && rank <= 5 ? "true" : "false",
              skipped ? "skipped" :
              !ok ? "error" : rank > 0 ? "found" : last ? "absent" : "not_scanned",
              scanned, pages_scanned, flips, last ? "true" : "false", pool_count,
              static_cast<unsigned long long>(first_version));
  for (size_t i = 0; i < pool_texts.size(); ++i) {
    if (i) std::putchar(',');
    std::printf("{\"rank\":%d,\"text\":%s,\"comment\":%s}", pool_ranks[i],
                Quote(pool_texts[i]).c_str(), Quote(pool_comments[i]).c_str());
  }
  std::putchar(']');
  return ok;
}

bool WaitForOwnerExit(const std::string& instance) {
  std::wstring mutex;
  if (!autoime::UserMutexName(instance, &mutex, nullptr)) return false;
  for (int attempt = 0; attempt < 300; ++attempt) {
    const HANDLE owner = OpenMutexW(SYNCHRONIZE, FALSE, mutex.c_str());
    if (!owner) return GetLastError() == ERROR_FILE_NOT_FOUND;
    CloseHandle(owner);
    Sleep(20);
  }
  return false;
}
}  // namespace

int RunQualityCases(const std::string& path, const std::string& only,
                    const std::string& phase, const std::string& resources,
                    const std::string& user_dir) {
  const bool remote = phase == "commit" || phase == "train" ||
                      phase == "boundary-remote";
  if (!remote && phase != "rank" && phase != "counts" && phase != "boundary" &&
      phase != "sentence") return 2;
  if (phase == "commit" && only.empty()) return 2;  // One writable copy per case.
  std::ifstream file(autoime::Utf8ToUtf16(path), std::ios::binary);
  const std::string payload{std::istreambuf_iterator<char>(file), {}};
  Value root;
  std::string error;
  if (!file || !json_mini::Parse(payload, &root, &error)) {
    std::printf("ERROR [quality-corpus] %s\n", error.c_str());
    return 2;
  }
  const Value* rows = root.member(
      phase == "train" ? "training" :
      phase == "counts" ? "learning_checks" :
      (phase == "boundary" || phase == "boundary-remote") ? "boundary_cases" :
      "cases");
  if (!HasArray(rows)) return 2;
  std::set<std::string> ids;
  for (const auto& row : rows->array) {
    const std::string id = row->str_or("id", "");
    if (id.empty() || !ids.insert(id).second) return 2;
  }

  std::string instance;
  const char* shared = std::getenv("AUTOIME_RIME_SHARED_DATA_DIR");
  if (!shared || !autoime::ProfileInstanceForUserDir(user_dir, &instance, &error) ||
      instance.empty() || !deployment::BuildStampMatches(user_dir, shared, "1.13.1")) {
    std::printf("ERROR [quality-prepare] use a prepared isolated 1.13.1 profile\n");
    return 4;
  }
  const auto setup = Clock::now();
  RimeEngine engine;
  engine.SetPaths(resources, user_dir);
  engine.SetRemote(remote);
  if (!engine.EnsureReady(&error) || engine.fallback() || engine.schema() != "autoime_pinyin") {
    std::printf("ERROR [quality-engine] %s\n", error.c_str());
    return 4;
  }
  std::printf("QUALITY_PREPARE ms=%.3f owner=%s\n",
              std::chrono::duration<double, std::milli>(Clock::now() - setup).count(),
              engine.deployment_detail().c_str());
  int executed = 0;
  bool ok = true;
  for (const auto& entry : rows->array) {
    const std::string id = entry->str_or("id", "");
    if (!only.empty() && id != only) continue;
    ++executed;
    const auto start = Clock::now();
    const auto session = engine.CreateSession();
    bool valid = SetDefaults(engine, session);
    std::printf("QUALITY_ROW {\"id\":%s,", Quote(id).c_str());
    if (!valid) {
      std::printf("\"error\":\"session or defaults unavailable\"");
    } else if (phase == "rank") {
      valid = PrintRank(engine, session, *entry);
    } else if (phase == "boundary" || phase == "boundary-remote") {
      valid = PrintBoundary(engine, session, *entry);
    } else if (phase == "sentence") {
      valid = PrintSentencePool(engine, session, *entry);
    } else if (phase == "counts") {
      const auto reading = entry->str_or("reading", "");
      const auto text = entry->str_or("target", "");
      valid = !reading.empty() && !text.empty();
      std::printf("\"reading\":%s,\"text\":%s,\"count\":%d", Quote(reading).c_str(),
                  Quote(text).c_str(), engine.LearnedCommitCount(session, reading, text));
    } else {
      const Value* repetitions = entry->member("times");
      const int repeat = phase == "commit" ? 1 :
          repetitions && repetitions->kind == Value::Kind::Number &&
          repetitions->number >= 1 && repetitions->number <= 20
              ? static_cast<int>(repetitions->number) : 0;
      valid = repeat != 0;
      const std::string expected = entry->str_or("target", "");
      std::printf("\"attempts\":[");
      for (int n = 0; n < repeat && valid; ++n) {
        if (n) std::putchar(',');
        const Playback play = Play(engine, session, *entry);
        PrintPlayback(play, expected);
        valid = (play.ok && play.text == expected) ||
            (phase == "commit" && play.missing && play.ok == false);
      }
      std::putchar(']');
    }
    if (session) engine.DestroySession(session);
    const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    PROCESS_MEMORY_COUNTERS pmc{};
    pmc.cb = sizeof(pmc);
    const bool have_mem = GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)) != 0;
    std::printf(",\"valid\":%s,\"ms\":%.3f,\"working_set_mb\":%.3f,\"peak_working_set_mb\":%.3f}\n",
                valid ? "true" : "false", elapsed,
                have_mem ? pmc.WorkingSetSize / 1048576.0 : 0.0,
                have_mem ? pmc.PeakWorkingSetSize / 1048576.0 : 0.0);
    ok = ok && valid;
  }
  const auto teardown_start = Clock::now();
  if (remote && (!engine.ShutdownOwner(&error) || !WaitForOwnerExit(instance))) {
    std::printf("ERROR [quality-shutdown] %s\n", error.c_str());
    ok = false;
  }
  engine.Shutdown();
  std::printf("QUALITY_TEARDOWN ms=%.3f\n",
              std::chrono::duration<double, std::milli>(Clock::now() - teardown_start).count());
  return executed > 0 && ok ? 0 : 5;
}
