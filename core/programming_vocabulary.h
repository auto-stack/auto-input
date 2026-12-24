// AutoInput personal programming vocabulary contract (PLAN-029).
//
// This layer is deliberately independent of Rime, IPC and Win32. The Windows
// shared engine owns the writable store, while the TSF host asks this same
// contract whether a real typed token/prefix is eligible. PLAN-030 consumes
// the engine's independent query, not this file's spelling helpers directly.
#ifndef AUTOIME_CORE_PROGRAMMING_VOCABULARY_H_
#define AUTOIME_CORE_PROGRAMMING_VOCABULARY_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace autoime {

inline constexpr size_t kProgrammingVocabularyMaxBytes = 64;
inline constexpr size_t kProgrammingVocabularyMinPrefix = 3;
inline constexpr size_t kProgrammingVocabularyPageSize = 5;
inline constexpr size_t kProgrammingVocabularyMaxStored = 1024;
inline constexpr size_t kProgrammingVocabularyMaxPending = 128;
inline constexpr uint64_t kProgrammingVocabularyPendingTtlMs = 10 * 60 * 1000;
inline constexpr uint32_t kProgrammingVocabularyFormatVersion = 1;
inline constexpr char kProgrammingVocabularyFile[] =
    "autoime_programming_vocabulary.tsv";

struct ProgrammingVocabularyWord {
  std::string text;  // original spelling, ASCII, case-sensitive identity
  uint32_t typed = 0;
  uint32_t selected = 0;
};

struct ProgrammingVocabularyCandidate {
  std::string text;
  uint32_t typed = 0;
  uint32_t selected = 0;
  uint64_t score = 0;
  bool literal = false;  // literal prefix before separator-elided matches
};

// ASCII fold only: non-ASCII never belongs to this vocabulary.
std::string FoldProgrammingVocabularyASCII(std::string_view text);
uint64_t ProgrammingVocabularyScore(const ProgrammingVocabularyWord& word);

// A stored word is 3..64 ASCII characters, starts with a letter and has at
// least three alphanumerics. '-' and '_' are single interior separators.
bool IsProgrammingVocabularyWord(std::string_view word);
// A query is a valid prefix: the same grammar, optionally ending in one
// separator, with at least three alphanumerics.
bool IsProgrammingVocabularyPrefix(std::string_view prefix);
// Host-side in-progress token shape: the same grammar, optionally ending in a
// separator, with at least one alphanumeric. Less than three is still a valid
// prefix of a future word, so the TSF host can track early keystrokes without
// ever sending them to the engine as a word or a query.
bool IsProgrammingVocabularyTokenPrefix(std::string_view prefix);

// Frozen, deterministic first-pass refusal heuristics. They are deliberately
// conservative only for obvious credential-shaped strings; the host performs
// the field-level safety decisions and the engine repeats this word-level
// guard before accepting any observation.
bool IsSuspectedSensitiveProgrammingWord(std::string_view word);
bool IsSuspectedSensitiveProgrammingPrefix(std::string_view prefix);

// All matching candidates in deterministic order: literal prefix matches first,
// then separator-elided matches when the query has no separator. Within each
// group score descends (typed + 2 * selected), then original spelling ascends.
// Text byte-equal to the typed prefix is skipped. `page` is zero-based and
// returns at most kProgrammingVocabularyPageSize entries.
std::vector<ProgrammingVocabularyCandidate> MatchProgrammingVocabulary(
    std::string_view prefix,
    const std::vector<ProgrammingVocabularyWord>& words, size_t page = 0,
    bool* has_more = nullptr);

// Persisted layer: "version=1" followed by one
//   <original spelling>\t<typed count>\t<selected count>
// row per word. Only these fields exist in the durable format; pending state,
// timeouts and revisions are memory-only in the engine owner.
bool ParseProgrammingVocabulary(
    std::string_view data, std::vector<ProgrammingVocabularyWord>* words,
    std::string* error = nullptr);
std::string SerializeProgrammingVocabulary(
    const std::vector<ProgrammingVocabularyWord>& words);

}  // namespace autoime

#endif  // AUTOIME_CORE_PROGRAMMING_VOCABULARY_H_
