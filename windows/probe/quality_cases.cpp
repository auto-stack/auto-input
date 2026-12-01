#include "quality_cases.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>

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

bool WaitForOwnerExit(const std::string& instance) {
  std::wstring mutex;
  if (!autoime::UserMutexName(instance, &mutex, nullptr)) return false;
  for (int attempt = 0; attempt < 100; ++attempt) {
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
  const bool remote = phase == "commit" || phase == "train";
  if (!remote && phase != "rank" && phase != "counts") return 2;
  if (phase == "commit" && only.empty()) return 2;  // One writable copy per case.
  std::ifstream file(autoime::Utf8ToUtf16(path), std::ios::binary);
  const std::string payload{std::istreambuf_iterator<char>(file), {}};
  Value root;
  std::string error;
  if (!file || !json_mini::Parse(payload, &root, &error)) {
    std::printf("ERROR [quality-corpus] %s\n", error.c_str());
    return 2;
  }
  const Value* rows = root.member(phase == "train" ? "training" :
                                   phase == "counts" ? "learning_checks" : "cases");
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
    std::printf(",\"valid\":%s,\"ms\":%.3f}\n", valid ? "true" : "false", elapsed);
    ok = ok && valid;
  }
  if (remote && (!engine.ShutdownOwner(&error) || !WaitForOwnerExit(instance))) {
    std::printf("ERROR [quality-shutdown] %s\n", error.c_str());
    ok = false;
  }
  engine.Shutdown();
  return executed > 0 && ok ? 0 : 5;
}
