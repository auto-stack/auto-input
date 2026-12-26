#include "programming_vocabulary_test.h"

#include "../../../core/programming_vocabulary.h"
#include "../../engine/programming_vocabulary_store.h"
#include "../../probe/json_mini.h"
#include "../vocabulary_learning.h"

#include <windows.h>

#include <cstdio>
#include <algorithm>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

bool TestVocabularyRejection(const std::string& operation);

namespace {

using json_mini::Value;

std::string StringField(const Value& object, const char* key) {
  const Value* value = object.member(key);
  return value && value->kind == Value::Kind::String ? value->string
                                                     : std::string();
}

std::string Join(const std::vector<std::string>& values) {
  std::string out;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i) out += "|";
    out += values[i];
  }
  return out;
}

}  // namespace

void RunProgrammingVocabularyContract(const std::string& corpus_path,
                                      int* checks, int* failures) {
  auto check = [&](bool condition, const std::string& label) {
    ++*checks;
    if (!condition) {
      ++*failures;
      std::printf("FAIL programming_vocabulary: %s\n", label.c_str());
    }
  };
  std::ifstream input(corpus_path, std::ios::binary);
  std::ostringstream buffer;
  buffer << input.rdbuf();
  check(input.good() || input.eof(), "corpus opens");
  Value root;
  std::string error;
  const bool parsed_corpus = json_mini::Parse(buffer.str(), &root, &error);
  check(parsed_corpus, "corpus parses: " + error);
  if (!parsed_corpus) return;
  check(StringField(root, "schema") ==
            "autoinput-programming-vocabulary-contract/v1",
        "frozen corpus schema");

  const Value* limits = root.member("limits");
  check(limits && limits->kind == Value::Kind::Object, "limits object");
  if (limits) {
    auto number = [&](const char* key) {
      const Value* v = limits->member(key);
      return v && v->kind == Value::Kind::Number ? v->number : -1.0;
    };
    check(number("max_utf8_bytes") ==
              static_cast<double>(autoime::kProgrammingVocabularyMaxBytes),
          "frozen max word bytes");
    check(number("min_prefix_alnum") ==
              static_cast<double>(autoime::kProgrammingVocabularyMinPrefix),
          "frozen minimum prefix");
    check(number("page_size") ==
              static_cast<double>(autoime::kProgrammingVocabularyPageSize),
          "frozen page size");
    check(number("max_stored_words") ==
              static_cast<double>(autoime::kProgrammingVocabularyMaxStored),
          "frozen stored capacity");
    check(number("max_pending_words") ==
              static_cast<double>(autoime::kProgrammingVocabularyMaxPending),
          "frozen pending capacity");
    check(number("pending_ttl_ms") ==
              static_cast<double>(autoime::kProgrammingVocabularyPendingTtlMs),
          "frozen pending TTL");
    check(number("format_version") ==
              static_cast<double>(autoime::kProgrammingVocabularyFormatVersion),
          "frozen format version");
  }

  const Value* words_json = root.member("word_cases");
  check(words_json && words_json->kind == Value::Kind::Array, "word cases array");
  if (words_json) {
    for (const auto& item : words_json->array) {
      const std::string id = StringField(*item, "id");
      const std::string text = StringField(*item, "text");
      const bool expected_valid = item->member("valid") &&
                                  item->member("valid")->boolean;
      const bool expected_sensitive = item->member("sensitive") &&
                                      item->member("sensitive")->boolean;
      const bool valid = autoime::IsProgrammingVocabularyWord(text);
      check(valid == expected_valid, "word validity " + id);
      if (valid) {
        check(autoime::IsSuspectedSensitiveProgrammingWord(text) ==
                  expected_sensitive,
              "word sensitivity " + id);
      }
    }
  }

  const Value* prefixes = root.member("prefix_cases");
  check(prefixes && prefixes->kind == Value::Kind::Array, "prefix cases array");
  if (prefixes) {
    for (const auto& item : prefixes->array) {
      const std::string id = StringField(*item, "id");
      const std::string prefix = StringField(*item, "prefix");
      const bool expected = item->member("valid") && item->member("valid")->boolean;
      check(autoime::IsProgrammingVocabularyPrefix(prefix) == expected,
            "prefix validity " + id);
    }
  }

  std::vector<autoime::ProgrammingVocabularyWord> seed;
  const Value* seed_json = root.member("rank_seed");
  check(seed_json && seed_json->kind == Value::Kind::Array, "rank seed array");
  if (seed_json) {
    for (const auto& item : seed_json->array) {
      autoime::ProgrammingVocabularyWord word;
      word.text = StringField(*item, "text");
      word.typed = static_cast<uint32_t>(item->member("typed")->number);
      word.selected = static_cast<uint32_t>(item->member("selected")->number);
      seed.push_back(std::move(word));
    }
  }
  const Value* ranks = root.member("rank_cases");
  check(ranks && ranks->kind == Value::Kind::Array, "rank cases array");
  if (ranks) {
    for (const auto& item : ranks->array) {
      const std::string id = StringField(*item, "id");
      const std::string prefix = StringField(*item, "prefix");
      const size_t page = static_cast<size_t>(item->member("page")->number);
      const bool expected_more = item->member("more")->boolean;
      bool more = false;
      const auto got =
          autoime::MatchProgrammingVocabulary(prefix, seed, page, &more);
      std::vector<std::string> texts;
      std::vector<bool> literal;
      for (const auto& candidate : got) {
        texts.push_back(candidate.text);
        literal.push_back(candidate.literal);
        check(candidate.score ==
                  static_cast<uint64_t>(candidate.typed) +
                      2ull * candidate.selected,
              "score formula " + id);
      }
      std::vector<std::string> expected_texts, expected_literal;
      for (const auto& value : item->member("texts")->array)
        expected_texts.push_back(value->string);
      for (const auto& value : item->member("literal")->array)
        expected_literal.push_back(value->boolean ? "1" : "0");
      std::vector<std::string> got_literal;
      for (bool value : literal) got_literal.push_back(value ? "1" : "0");
      check(texts == expected_texts,
            "ranking " + id + " expected=" + Join(expected_texts) +
                " got=" + Join(texts));
      check(got_literal == expected_literal, "literal group " + id);
      check(more == expected_more, "more flag " + id);
    }
  }

  const std::string serialized = autoime::SerializeProgrammingVocabulary(seed);
  std::vector<autoime::ProgrammingVocabularyWord> parsed;
  check(autoime::ParseProgrammingVocabulary(serialized, &parsed, &error),
        "serialized vocabulary parses");
  check(parsed.size() == seed.size(), "round-trip count");
  if (parsed.size() == seed.size()) {
    for (const auto& original : seed) {
      bool found = false;
      for (const auto& row : parsed) {
        if (row.text == original.text) {
          found = row.typed == original.typed &&
                  row.selected == original.selected;
          break;
        }
      }
      check(found, "round-trip row " + original.text);
    }
  }
  check(!autoime::ParseProgrammingVocabulary("version=2\n", &parsed, &error),
        "unsupported version refused");
  check(!autoime::ParseProgrammingVocabulary(
            "version=1\nauto-lang\t1\t0\n", &parsed, &error),
        "typed count below two refused");
  check(autoime::ParseProgrammingVocabulary(
            "version=1\nauto-lang\t4294967295\t4294967295\n", &parsed, &error) &&
            parsed.size() == 1 &&
            parsed.front().typed == (std::numeric_limits<uint32_t>::max)() &&
            parsed.front().selected == (std::numeric_limits<uint32_t>::max)(),
        "saturated uint32 counters survive durable round-trip");
  check(!autoime::ParseProgrammingVocabulary(
            "version=1\nauto-lang\t4294967296\t0\n", &parsed, &error),
        "counter above uint32 refused");
  check(!autoime::ParseProgrammingVocabulary(
            "version=1\nauto-lang\t2\t0\nauto-lang\t2\t0\n", &parsed, &error),
        "duplicate spelling refused");
  check(!autoime::ParseProgrammingVocabulary(
            "version=1\nsk-live-abc\t2\t0\n", &parsed, &error),
        "sensitive stored word refused");
  std::vector<autoime::ProgrammingVocabularyWord> oversized;
  for (int i = 0; i <= 1024; ++i) {
    char text[24];
    std::snprintf(text, sizeof(text), "word%04d", i);
    oversized.push_back({text, 2, 0});
  }
  check(!autoime::ParseProgrammingVocabulary(
            autoime::SerializeProgrammingVocabulary(oversized), &parsed, &error),
        "stored capacity boundary refused");

  const Value* baseline = root.member("key_baseline");
  check(baseline && baseline->kind == Value::Kind::Object, "key baseline object");
  if (baseline) {
    const int full = static_cast<int>(baseline->member("full_spelling_total_keys")->number);
    const int completion = static_cast<int>(baseline->member("completion_total_keys")->number);
    const int prefix = static_cast<int>(baseline->member("prefix_printable_keys")->number);
    const int shortcut = static_cast<int>(
        baseline->member("shortcut_counted_as_chord_key_events")->number);
    const int enter = static_cast<int>(baseline->member("confirm_enter_key_events")->number);
    check(full == static_cast<int>(StringField(*baseline, "full_spelling").size()) + 1,
          "full spelling baseline includes boundary space");
    check(completion == prefix + shortcut + enter && completion < full,
          "shortcut baseline saves keys");
  }

  // Unknown operation names must fail. Real cross-host selection and
  // programmatic edits are additionally checked by host-acceptance.ps1.
  auto emission_window = [](const std::string& text) {
    autoime::VocabularyWordWindow window;
    window.left.assign(text.begin(), text.end());
    window.right = L' ';
    window.right_known = true;
    window.at_document_start = true;
    window.anchor_valid = true;
    return window;
  };
  const Value* emissions = root.member("observation_emission");
  check(emissions && emissions->kind == Value::Kind::Array,
        "observation emission matrix array");
  if (emissions && emissions->kind == Value::Kind::Array) {
    int positive_rows = 0, text_negative_rows = 0, behavior_rows = 0;
    for (const auto& item_ptr : emissions->array) {
      const Value& item = *item_ptr;
      const std::string id = StringField(item, "id");
      const std::string operation = StringField(item, "operation");
      const std::string text = StringField(item, "text");
      const Value* observe_value = item.member("observe");
      const int observe = observe_value &&
                                  observe_value->kind == Value::Kind::Number
                              ? static_cast<int>(observe_value->number)
                              : -1;
      if (operation == "type_word_plus_space") {
        ++positive_rows;
        ++behavior_rows;
        autoime::VocabularyLearningState state;
        std::vector<char> codes = {'a','u','t','o','-','l','a','n','g',' '};
        std::vector<std::string> completed;
        check(state.ApplyObservedBatch(emission_window("auto-lang "), codes,
                                       &completed) &&
                  completed == std::vector<std::string>{"auto-lang"} &&
                  observe == 1,
              "observation matrix positive row emits exactly the handwritten word");
      } else if (!text.empty()) {
        ++text_negative_rows;
        ++behavior_rows;
        std::vector<char> codes;
        for (const char c : text) {
          const bool allowed =
              (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_';
          codes.push_back(allowed ? c : 0);
        }
        codes.push_back(' ');
        autoime::VocabularyLearningState state;
        std::vector<std::string> completed;
        const bool accepted =
            state.ApplyObservedBatch(emission_window(text + " "), codes,
                                     &completed);
        (void)accepted;
        check(observe == 0 && completed.empty(),
              "observation matrix rejects text shape " + id);
      } else {
        if (operation == "repeat_same_end_edit") {
          ++behavior_rows;
          autoime::VocabularyLearningState state;
          std::vector<char> keys = {'a','u','t','o','-','l','a','n','g'};
          std::vector<std::string> completed;
          check(state.ApplyObservedBatch(emission_window("auto-lang"), keys,
                                         &completed) &&
                    state.active() && completed.empty(),
                "repeated-edit fixture establishes active token");
          check(state.StillCurrent(emission_window("auto-lang")) &&
                    state.StillCurrent(emission_window("auto-lang")) &&
                    state.ApplyObservedBatch(emission_window("auto-lang"), {},
                                             &completed) &&
                    completed.empty() && state.token() == "auto-lang",
                "duplicate end-edit notification is idempotent and emits nothing");
          check(observe == 0, "duplicate edit corpus expects zero observations");
        } else if (operation == "engine_disabled") {
          ++behavior_rows;
          check(autoime::ProgrammingVocabularyPathEnabled(
                    true, true, false, true) &&
                    !autoime::ProgrammingVocabularyPathEnabled(
                        false, true, false, true) &&
                    !autoime::ProgrammingVocabularyPathEnabled(
                        true, false, false, true) &&
                    !autoime::ProgrammingVocabularyPathEnabled(
                        true, true, true, true) &&
                    !autoime::ProgrammingVocabularyPathEnabled(
                        true, true, false, false) &&
                    observe == 0,
                "engine-disabled gate denies learning/query capability paths");
        } else if (operation == "repeat_same_test_key") {
          ++behavior_rows;
          autoime::VocabularyLearningState state;
          std::vector<char> codes = {'a','u','t','o','-','l','a','n','g',' ',
                                     'a','u','t','o','-','l','a','n','g',' '};
          std::vector<std::string> completed;
          check(!state.ApplyObservedBatch(emission_window("auto-lang "), codes,
                                          &completed) &&
                    completed.empty(),
                "duplicate test-key batch cannot emit twice");
        } else {
          ++behavior_rows;
          check(TestVocabularyRejection(operation) && observe == 0,
                "service rejects non-handwritten or unsafe operation " + id);
        }
      }
    }
    check(positive_rows == 1 && text_negative_rows == 6 &&
              behavior_rows == 19, "all 19 observation cases executed");
  }
}

namespace {

std::wstring WideTest(const std::string& text) {
  const int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(),
                                    static_cast<int>(text.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                      &wide[0], n);
  return wide;
}

std::string ReadStoreFile(const std::string& path) {
  std::ifstream file(WideTest(path), std::ios::binary);
  std::ostringstream data;
  data << file.rdbuf();
  return data.str();
}

void WriteStoreFile(const std::string& path, const std::string& data) {
  std::ofstream file(WideTest(path).c_str(),
                     std::ios::binary | std::ios::trunc);
  file.write(data.data(), static_cast<std::streamsize>(data.size()));
}

}  // namespace

void RunProgrammingVocabularyStoreContract(int* checks, int* failures) {
  auto check = [&](bool condition, const std::string& label) {
    ++*checks;
    if (!condition) {
      ++*failures;
      std::printf("FAIL programming_vocabulary_store: %s\n", label.c_str());
    }
  };
  wchar_t temp[MAX_PATH]{};
  const DWORD length = GetTempPathW(MAX_PATH, temp);
  check(length > 0 && length < MAX_PATH, "temp path");
  std::wstring root_wide(temp, length);
  root_wide += L"autoime-plan029-store-" +
               std::to_wstring(GetCurrentProcessId());
  DeleteFileW((root_wide + L"\\autoime_programming_vocabulary.tsv").c_str());
  CreateDirectoryW(root_wide.c_str(), nullptr);
  const int n = WideCharToMultiByte(CP_UTF8, 0, root_wide.c_str(), -1, nullptr, 0,
                                    nullptr, nullptr);
  std::string root(static_cast<size_t>(n > 0 ? n - 1 : 0), '\0');
  WideCharToMultiByte(CP_UTF8, 0, root_wide.c_str(), -1, &root[0], n, nullptr,
                      nullptr);
  const std::string path = autoime::ProgrammingVocabularyStore::PathForUserDir(root);

  autoime::ProgrammingVocabularyStore store;
  check(store.Load(root, nullptr, 0), "missing store loads empty");
  check(store.Query("auto", 0).enabled == false, "default disabled");
  store.SetEnabled(true);
  auto first = store.Observe("auto-lang", 101, 1000);
  check(first.ok && first.accepted && first.pending && !first.persisted &&
            store.pending_count() == 1 && !store.words().size(),
        "first observation is pending only");
  check(ReadStoreFile(path).empty(), "first observation does not create a file");
  const auto duplicate = store.Observe("auto-lang", 101, 1001);
  check(duplicate.ok && duplicate.duplicate && duplicate.pending &&
            store.pending_count() == 1 && store.words().empty(),
        "duplicate observation event is idempotent");
  const auto second = store.Observe("auto-lang", 102, 1002);
  check(second.ok && second.accepted && second.persisted && !second.pending &&
            second.typed == 2 && store.words().size() == 1 &&
            store.pending_count() == 0,
        "second independent observation persists typed=2");
  check(ReadStoreFile(path).find("auto-lang\t2\t0\n") != std::string::npos,
        "durable row contains only identity and aggregate counts");

  autoime::ProgrammingVocabularyStore restarted;
  check(restarted.Load(root, nullptr, 77), "persisted store reloads");
  restarted.SetEnabled(true);
  auto query = restarted.Query("auto", 0);
  check(query.ok && query.enabled && query.total == 1 &&
            query.items.size() == 1 && query.items.front().text == "auto-lang" &&
            query.items.front().typed == 2 && query.items.front().selected == 0,
        "cross-process query returns stored spelling and counters");
  check(restarted.Observe("auto-os", 201, 2000).pending, "restart new word pending");
  autoime::ProgrammingVocabularyStore restarted_again;
  restarted_again.Load(root, nullptr, 78);
  restarted_again.SetEnabled(true);
  auto lost = restarted_again.Observe("auto-os", 202, 2001);
  check(lost.ok && lost.pending && restarted_again.words().size() == 1,
        "restart clears pending before second hit");
  const uint64_t stale_rev = lost.revision - 1;
  const auto stale = restarted_again.Confirm("auto-os", "auto", stale_rev, 301);
  check(!stale.ok && stale.stale && restarted_again.words().size() == 1,
        "confirmation for a non-live word/revision is stale");

  autoime::ProgrammingVocabularyStore fresh;
  fresh.Load(root, nullptr, 79);
  fresh.SetEnabled(true);
  const uint64_t rev = fresh.revision();
  auto confirmed = fresh.Confirm("auto-lang", "auto", rev, 401);
  check(confirmed.ok && confirmed.counted && confirmed.selected == 1,
        "valid confirmation increments selected once");
  const auto duplicate_confirm =
      fresh.Confirm("auto-lang", "auto", rev, 401);
  check(duplicate_confirm.ok && duplicate_confirm.duplicate &&
            fresh.Query("auto", 0).items.front().selected == 1,
        "duplicate confirmation id is not counted");
  const auto stale_page = fresh.Confirm("auto-lang", "auto", rev, 402);
  check(!stale_page.ok && stale_page.stale &&
            fresh.Query("auto", 0).items.front().selected == 1,
        "page revision changes after a counted confirmation");

  bool removed = false;
  std::string detail;
  check(fresh.Forget("auto-lang", &removed, &detail) && removed &&
            fresh.Query("auto", 0).total == 0,
        "forget removes the durable word");
  const auto after_forget = fresh.Observe("auto-lang", 501, 3000);
  check(after_forget.ok && after_forget.pending && fresh.Query("auto", 0).total == 0,
        "forgotten word must be seen twice again");
  const auto second_again = fresh.Observe("auto-lang", 502, 3001);
  check(second_again.ok && second_again.persisted && second_again.typed == 2 &&
            fresh.Query("auto", 0).total == 1,
        "two fresh hits restore a forgotten word");
  check(fresh.Clear(&detail) && fresh.Query("auto", 0).total == 0 &&
            ReadStoreFile(path) == "version=1\n",
        "clear publishes an empty store");

  const std::string before_failure = ReadStoreFile(path);
  fresh.Observe("auto-lang", 601, 4000);
  fresh.Observe("auto-lang", 602, 4001);
  const std::string before_words = ReadStoreFile(path);
  CreateDirectoryW(WideTest(path + ".tmp").c_str(), nullptr);
  const auto failed_observe = fresh.Observe("auto-lang", 603, 4002);
  check(!failed_observe.ok && !failed_observe.accepted,
        "failed publish reports no accepted observation");
  const auto preserved = fresh.Query("auto", 0);
  check(preserved.total == 1 && preserved.items.front().typed == 2 &&
            ReadStoreFile(path) == before_words,
        "failed publish keeps previous durable and in-memory counters");
  RemoveDirectoryW(WideTest(path + ".tmp").c_str());
  (void)before_failure;

  autoime::ProgrammingVocabularyStore expiring;
  expiring.Load(root, nullptr, 80);
  expiring.SetEnabled(true);
  expiring.Clear(nullptr);
  expiring.Observe("alpha-beta", 701, 10000);
  const auto expired = expiring.Observe(
      "alpha-beta", 702, 10000 + autoime::kProgrammingVocabularyPendingTtlMs);
  check(expired.ok && expired.pending && expiring.words().empty(),
        "pending TTL expiry prevents the second hit from persisting");
  const auto renewed = expiring.Observe(
      "alpha-beta", 703, 10000 + autoime::kProgrammingVocabularyPendingTtlMs + 1);
  check(renewed.ok && renewed.persisted && renewed.typed == 2,
        "next hit after an expired pending starts a fresh pair");

  autoime::ProgrammingVocabularyStore capped;
  capped.Load(root, nullptr, 81);
  capped.SetEnabled(true);
  capped.Clear(nullptr);
  for (int i = 0; i < 129; ++i) {
    char word[32];
    std::snprintf(word, sizeof(word), "pending%03d", i);
    capped.Observe(word, static_cast<uint64_t>(9000 + i), 60000 + i);
  }
  check(capped.pending_count() == autoime::kProgrammingVocabularyMaxPending,
        "pending capacity is bounded");
  auto evicted = capped.Observe("pending000", 50000, 60129);
  check(evicted.ok && evicted.pending && capped.words().empty(),
        "oldest pending is evicted and must be learned again");

  std::vector<autoime::ProgrammingVocabularyWord> full;
  for (int i = 0; i < 1024; ++i) {
    char word[32];
    std::snprintf(word, sizeof(word), "stored%04d", i);
    full.push_back({word, 2, 0});
  }
  WriteStoreFile(path, autoime::SerializeProgrammingVocabulary(full));
  autoime::ProgrammingVocabularyStore at_cap;
  check(at_cap.Load(root, nullptr, 82), "capacity store reloads");
  at_cap.SetEnabled(true);
  at_cap.Observe("overflow-word", 9201, 70000);
  const auto overflow = at_cap.Observe("overflow-word", 9202, 70001);
  check(!overflow.ok && at_cap.words().size() == 1024 &&
            ReadStoreFile(path) == autoime::SerializeProgrammingVocabulary(full),
        "stored capacity rejects a new durable word without altering data");

  DeleteFileW(WideTest(path).c_str());
  RemoveDirectoryW(root_wide.c_str());
}

void RunVocabularyLearningContract(int* checks, int* failures) {
  auto check = [&](bool condition, const std::string& label) {
    ++*checks;
    if (!condition) {
      ++*failures;
      std::printf("FAIL vocabulary_learning: %s\n", label.c_str());
    }
  };
  auto window = [](const std::wstring& left, wchar_t right = L' ',
                   bool at_start = true) {
    autoime::VocabularyWordWindow w;
    w.left = left;
    w.right = right;
    w.right_known = true;
    w.at_document_start = at_start;
    w.anchor_valid = true;
    return w;
  };
  auto press_and_verify = [&](autoime::VocabularyLearningState& state,
                              const std::wstring& token, char c) {
    const auto decision = state.Press(window(token), c, false, false);
    if (!decision.schedule) return false;
    return state.Verify(window(token + static_cast<wchar_t>(c))) ==
           autoime::VocabularyLearningState::Verification::kApplied;
  };

  autoime::VocabularyLearningState state;
  check(state.Press(window(L""), 'a', false, false).schedule &&
            state.pending() && state.pending_delta() == 1,
        "first letter schedules a bounded edit");
  check(state.Verify(window(L"a")) ==
            autoime::VocabularyLearningState::Verification::kApplied,
        "first letter requires host-applied text");
  check(press_and_verify(state, L"a", 'u') &&
            press_and_verify(state, L"au", 't') &&
            press_and_verify(state, L"aut", 'o'),
        "ordinary letters form a token");
  check(press_and_verify(state, L"auto", '-') &&
            press_and_verify(state, L"auto-", 'l') &&
            press_and_verify(state, L"auto-l", 'a') &&
            press_and_verify(state, L"auto-la", 'n') &&
            press_and_verify(state, L"auto-lan", 'g'),
        "hyphen and mixed continuation keep original spelling");
  check(state.token() == "auto-lang" && state.active() && !state.pending(),
        "active spelling is exact");
  const auto complete = state.Press(window(L"auto-lang"), 0, false, true);
  check(complete.schedule && state.pending() && state.pending_delta() == 1,
        "space schedules a boundary verification");
  check(state.Verify(window(L"auto-lang ")) ==
            autoime::VocabularyLearningState::Verification::kCompletedWord &&
        state.observed_word() == "auto-lang" && !state.active(),
        "only an inserted boundary space completes the word once");
  check(state.Verify(window(L"auto-lang ")) ==
            autoime::VocabularyLearningState::Verification::kNone &&
        state.observed_word().empty(),
        "duplicate verification cannot emit twice");

  check(!state.Press(window(L"ab"), 0, false, true).schedule &&
            state.observed_word().empty(),
        "short word is discarded without observation");
  check(state.Press(window(L"au-"), '-', false, false).schedule == false,
        "double separator cancels without scheduling");
  check(!state.Press(window(L"au--"), 't', false, false).schedule,
        "mid-word progression never restarts at a non-boundary");
  state.Reset();
  for (const char c : std::string("password")) {
    const auto before = state.token().empty()
                            ? std::wstring()
                            : std::wstring(state.token().begin(),
                                           state.token().end());
    press_and_verify(state, before, c);
  }
  check(state.token() == "password" && state.active(),
        "sensitive-shaped word remains in-memory only until boundary");
  check(!state.Press(window(L"password"), 0, false, true).schedule &&
            !state.active() && state.observed_word().empty(),
        "sensitive word is discarded at its boundary with no observation");

  state.Reset();
  for (const char c : std::string("parse_expr")) {
    const std::wstring before(state.token().begin(), state.token().end());
    check(press_and_verify(state, before, c), "underscore spelling progresses");
  }
  const auto back = state.Press(window(L"parse_expr"), 0, true, false);
  check(back.schedule && state.pending_delta() == -1 &&
            state.token() == "parse_exp",
        "backspace schedules a contraction");
  check(state.Verify(window(L"parse_exp")) ==
            autoime::VocabularyLearningState::Verification::kApplied,
        "backspace must be host-applied");

  state.Reset();
  check(state.Press(window(L""), 'x', false, false).schedule &&
            state.Verify(window(L"y")) ==
                autoime::VocabularyLearningState::Verification::kMismatch &&
            !state.active(),
        "wrong inserted character is discarded");
  check(!state.Press(window(L"", L'x', true), 'a', false, false).schedule,
        "non-boundary following text refuses to start");
  check(!state.Press(window(L"pre", L' ', false), 'a', false, false).schedule,
        "non-boundary previous text refuses to start");
  check(state.Press(window(L"前", L'中', false), 'a', false, false).schedule &&
            state.Verify(window(L"前a", L'中', false)) ==
                autoime::VocabularyLearningState::Verification::kApplied,
        "Chinese neighbours are valid token boundaries");
  state.Reset();
  check(!state.StillCurrent(window(L"changed")),
        "inactive state never claims a token");
  state.Reset();
  check(press_and_verify(state, L"", 'V') &&
            press_and_verify(state, L"V", 'e') &&
            press_and_verify(state, L"Ve", 'c') &&
            press_and_verify(state, L"Vec", '3'),
        "digit continuation is trackable after a letter start");

  // The TSF host queues key notifications and validates the whole host-applied
  // batch after its callback returns (Notepad may present a transient range
  // during OnTestKeyDown). These transitions are read-after-edit only.
  autoime::VocabularyLearningState batch;
  std::vector<char> keys = {'a', 'u', 't', 'o', '-', 'l', 'a', 'n', 'g', ' '};
  std::vector<std::string> completed;
  auto unverified = window(L"a");
  unverified.anchor_valid = autoime::VocabularyAnchorMatches(
      false, true, false, 0, 1, unverified);
  check(!batch.ApplyObservedBatch(unverified, {'a'}, &completed) &&
            !batch.active() && completed.empty() &&
            !batch.ApplyObservedBatch(window(L"auto-lang "),
                                      {'u','t','o','-','l','a','n','g',' '},
                                      &completed) && completed.empty(),
        "no pre-edit range cannot bootstrap a matching suffix");
  unverified.caret_known = true;
  unverified.caret = 1;
  check(!autoime::VocabularyAnchorMatches(false, true, true, 1, 1, unverified) &&
            autoime::VocabularyAnchorMatches(false, true, true, 0, 1, unverified) &&
            !autoime::VocabularyAnchorMatches(true, true, false, 0, 1, unverified),
        "unchanged Classic caret and switched host reject the same text");
  check(batch.ApplyObservedBatch(window(L"auto-lang "), keys, &completed) &&
            completed == std::vector<std::string>{"auto-lang"} && !batch.active(),
        "observed batch verifies a completed host-applied word");
  check(!batch.ApplyObservedBatch(window(L"wrong "), keys, &completed) &&
            completed.empty() && !batch.active(),
        "observed batch mismatch resets without observation");
  keys.pop_back();
  check(batch.ApplyObservedBatch(window(L"auto-lang"), keys, &completed) &&
            completed.empty() && batch.active() &&
            batch.token() == "auto-lang",
        "observed batch retains an unfinished verified token");
  check(batch.ApplyObservedBatch(window(L"auto-lan "), {'\b', ' '},
                                 &completed) &&
            completed == std::vector<std::string>{"auto-lan"} && !batch.active(),
        "observed batch completes the prior token with a real space");
  batch.Reset();
  std::vector<char> sensitive = {'p', 'a', 's', 's', 'w', 'o', 'r', 'd', ' '};
  check(batch.ApplyObservedBatch(window(L"password "), sensitive, &completed) &&
            completed.empty() && !batch.active(),
        "observed batch verifies but never emits a sensitive word");
  batch.Reset();
  std::vector<char> deleted_then_typed = {'x', '\b', 'a', 'b', 'c'};
  check(batch.ApplyObservedBatch(window(L"abc"), deleted_then_typed,
                                 &completed) &&
            batch.active() && batch.token() == "abc",
        "observed batch models host-applied backspace before continuing");
  batch.Reset();
  auto moved = window(L"a");
  moved.anchor_valid = false;
  check(batch.ApplyObservedBatch(window(L"a"), {'a'}, &completed) &&
            batch.active() &&
            !batch.ApplyObservedBatch(moved, {'u','t','o','-','l','a','n','g',' '},
                                      &completed) &&
            !batch.active() && completed.empty(),
        "a moved caret with the same suffix cannot continue an active token");
}
