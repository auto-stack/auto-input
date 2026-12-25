#include "programming_vocabulary.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>
#include <unordered_set>

namespace autoime {
namespace {

bool Letter(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool Digit(unsigned char c) { return c >= '0' && c <= '9'; }
bool Separator(unsigned char c) { return c == '-' || c == '_'; }
bool Alnum(unsigned char c) { return Letter(c) || Digit(c); }

bool Shape(std::string_view text, bool allow_trailing_separator, size_t min_alnum) {
  if (text.empty() || text.size() > kProgrammingVocabularyMaxBytes ||
      !Letter(static_cast<unsigned char>(text.front())))
    return false;
  size_t alnum = 0;
  bool previous_separator = false;
  for (size_t i = 0; i < text.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (Alnum(c)) {
      ++alnum;
      previous_separator = false;
    } else if (Separator(c)) {
      if (previous_separator) return false;
      if (i + 1 == text.size()) {
        if (!allow_trailing_separator) return false;
      } else if (!Alnum(static_cast<unsigned char>(text[i + 1]))) {
        return false;
      }
      previous_separator = true;
    } else {
      return false;
    }
  }
  return alnum >= min_alnum;
}

std::string Compact(std::string_view folded) {
  std::string compact;
  compact.reserve(folded.size());
  for (unsigned char c : folded)
    if (!Separator(c)) compact.push_back(static_cast<char>(c));
  return compact;
}

bool Hex(unsigned char c) {
  return Digit(c) || (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

std::string_view TrimLine(std::string_view line) {
  if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
  return line;
}

bool ParseCount(std::string_view text, uint32_t* out) {
  if (text.empty() || text.size() > 10) return false;
  uint64_t value = 0;
  for (unsigned char c : text) {
    if (!Digit(c)) return false;
    value = value * 10 + (c - '0');
    if (value > (std::numeric_limits<uint32_t>::max)()) return false;
  }
  *out = static_cast<uint32_t>(value);
  return true;
}

char FoldChar(unsigned char c) {
  return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
}

}  // namespace

std::string FoldProgrammingVocabularyASCII(std::string_view text) {
  std::string folded;
  folded.reserve(text.size());
  for (unsigned char c : text) folded.push_back(FoldChar(c));
  return folded;
}

uint64_t ProgrammingVocabularyScore(const ProgrammingVocabularyWord& word) {
  return static_cast<uint64_t>(word.typed) +
         2ull * static_cast<uint64_t>(word.selected);
}

bool IsProgrammingVocabularyWord(std::string_view word) {
  return Shape(word, false, kProgrammingVocabularyMinPrefix);
}

bool IsProgrammingVocabularyPrefix(std::string_view prefix) {
  return Shape(prefix, true, kProgrammingVocabularyMinPrefix);
}

bool IsProgrammingVocabularyTokenPrefix(std::string_view prefix) {
  return Shape(prefix, true, 1);
}

bool IsSuspectedSensitiveProgrammingWord(std::string_view word) {
  if (!IsProgrammingVocabularyWord(word)) return true;
  const std::string folded = FoldProgrammingVocabularyASCII(word);
  const std::string compact = Compact(folded);
  static const std::unordered_set<std::string> exact = {
      "password", "passwd", "passphrase", "secret", "credential",
      "credentials", "authorization", "bearer", "token", "accesstoken",
      "refreshtoken", "authtoken", "sessiontoken", "apikey", "privatekey",
      "clientsecret"};
  if (exact.count(compact) != 0) return true;

  // Distinctive prefixes used by common API tokens / JWTs. Checking the exact
  // beginning (after folding) catches hyphen/underscore-shaped values that are
  // syntactically ordinary words.
  static const char* const prefixes[] = {
      "sk-", "sk_", "pk_live_", "pk_test_", "rk_live_", "rk_test_",
      "ghp_", "gho_", "ghu_", "ghs_", "ghr_", "github_pat_", "glpat-",
      "xoxb-", "xoxa-", "xoxp-", "xoxr-", "xoxs-", "aiza", "akia", "asia",
      "eyj"};
  for (const char* prefix : prefixes) {
    if (folded.compare(0, std::strlen(prefix), prefix) == 0) return true;
  }

  // A 32+ character hex-like token is much more likely to be a digest, key or
  // identifier than a name the user wants completed. Hex runs embedded in a
  // longer prosaic identifier do not trip this rule.
  size_t hex_count = 0;
  for (unsigned char c : compact)
    if (Hex(c)) ++hex_count;
  if (hex_count >= 32 && hex_count == compact.size()) return true;

  // Long mixed-case segments containing digits look like generated values.
  // Natural camelCase names without digits remain eligible.
  size_t start = 0;
  for (size_t i = 0; i <= folded.size(); ++i) {
    if (i != folded.size() && !Separator(static_cast<unsigned char>(folded[i])))
      continue;
    const std::string_view segment(folded.data() + start, i - start);
    bool lower = false, upper = false, digit = false;
    // `folded` is already lowercase, so inspect the original spelling for its
    // actual mixed-case shape.
    const std::string_view original(word.data() + start, i - start);
    for (unsigned char c : original) {
      lower = lower || (c >= 'a' && c <= 'z');
      upper = upper || (c >= 'A' && c <= 'Z');
      digit = digit || Digit(c);
    }
    if (segment.size() >= 24 && upper && lower && digit) return true;
    start = i + 1;
  }
  return false;
}

bool IsSuspectedSensitiveProgrammingPrefix(std::string_view prefix) {
  if (!IsProgrammingVocabularyPrefix(prefix)) return false;
  const std::string folded = FoldProgrammingVocabularyASCII(prefix);
  static const char* const prefixes[] = {"sk-", "ghp_", "github_pat_", "xoxb-",
                                         "akia", "eyj"};
  for (const char* item : prefixes)
    if (folded.compare(0, std::strlen(item), item) == 0) return true;
  return false;
}

std::vector<ProgrammingVocabularyCandidate> MatchProgrammingVocabulary(
    std::string_view prefix,
    const std::vector<ProgrammingVocabularyWord>& words, size_t page,
    bool* has_more) {
  if (has_more) *has_more = false;
  if (!IsProgrammingVocabularyPrefix(prefix)) return {};
  const std::string folded_prefix = FoldProgrammingVocabularyASCII(prefix);
  const bool has_separator =
      prefix.find('-') != std::string_view::npos ||
      prefix.find('_') != std::string_view::npos;
  std::vector<ProgrammingVocabularyCandidate> literal, elided;
  for (const ProgrammingVocabularyWord& word : words) {
    if (word.text == prefix) continue;
    const std::string folded = FoldProgrammingVocabularyASCII(word.text);
    bool is_literal = folded.compare(0, folded_prefix.size(), folded_prefix) == 0;
    bool is_elided = false;
    if (!is_literal && !has_separator) {
      const std::string compact = Compact(folded);
      is_elided = compact.compare(0, folded_prefix.size(), folded_prefix) == 0;
    }
    if (!is_literal && !is_elided) continue;
    ProgrammingVocabularyCandidate candidate;
    candidate.text = word.text;
    candidate.typed = word.typed;
    candidate.selected = word.selected;
    candidate.score = ProgrammingVocabularyScore(word);
    candidate.literal = is_literal;
    (is_literal ? literal : elided).push_back(std::move(candidate));
  }
  auto order = [](const ProgrammingVocabularyCandidate& a,
                  const ProgrammingVocabularyCandidate& b) {
    if (a.score != b.score) return a.score > b.score;
    return a.text < b.text;
  };
  std::sort(literal.begin(), literal.end(), order);
  std::sort(elided.begin(), elided.end(), order);
  std::vector<ProgrammingVocabularyCandidate> all;
  all.reserve(literal.size() + elided.size());
  all.insert(all.end(), literal.begin(), literal.end());
  all.insert(all.end(), elided.begin(), elided.end());
  const size_t begin = page * kProgrammingVocabularyPageSize;
  if (begin >= all.size()) return {};
  const size_t end =
      std::min(all.size(), begin + kProgrammingVocabularyPageSize);
  if (has_more) *has_more = end < all.size();
  return std::vector<ProgrammingVocabularyCandidate>(all.begin() + begin,
                                                      all.begin() + end);
}

bool ParseProgrammingVocabulary(std::string_view data,
                                std::vector<ProgrammingVocabularyWord>* words,
                                std::string* error) {
  if (!words) return false;
  words->clear();
  std::string_view text = data;
  if (text.size() >= 3 &&
      static_cast<unsigned char>(text[0]) == 0xEF &&
      static_cast<unsigned char>(text[1]) == 0xBB &&
      static_cast<unsigned char>(text[2]) == 0xBF)
    text.remove_prefix(3);
  bool version_seen = false;
  std::unordered_set<std::string> seen;
  while (!text.empty()) {
    const size_t end = text.find('\n');
    std::string_view line =
        TrimLine(text.substr(0, end == std::string_view::npos ? text.size()
                                                              : end));
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    if (line.empty() || line.front() == '#') continue;
    if (!version_seen) {
      if (line != "version=1") {
        if (error) *error = "unsupported vocabulary format";
        return false;
      }
      version_seen = true;
      continue;
    }
    const size_t first = line.find('\t');
    const size_t second =
        first == std::string_view::npos
            ? std::string_view::npos
            : line.find('\t', first + 1);
    if (first == std::string_view::npos ||
        second == std::string_view::npos ||
        line.find('\t', second + 1) != std::string_view::npos) {
      if (error) *error = "malformed vocabulary row";
      return false;
    }
    const std::string_view raw = line.substr(0, first);
    uint32_t typed = 0, selected = 0;
    if (!IsProgrammingVocabularyWord(raw) ||
        IsSuspectedSensitiveProgrammingWord(raw) ||
        !ParseCount(line.substr(first + 1, second - first - 1), &typed) ||
        !ParseCount(line.substr(second + 1), &selected) || typed < 2 ||
        !seen.insert(std::string(raw)).second) {
      if (error) *error = "invalid or duplicate vocabulary row";
      return false;
    }
    ProgrammingVocabularyWord word;
    word.text = std::string(raw);
    word.typed = typed;
    word.selected = selected;
    words->push_back(std::move(word));
  }
  if (!version_seen || words->size() > kProgrammingVocabularyMaxStored) {
    if (error) *error = version_seen ? "vocabulary exceeds capacity"
                                     : "missing vocabulary version";
    words->clear();
    return false;
  }
  return true;
}

std::string SerializeProgrammingVocabulary(
    const std::vector<ProgrammingVocabularyWord>& words) {
  std::vector<const ProgrammingVocabularyWord*> ordered;
  ordered.reserve(words.size());
  for (const auto& word : words) ordered.push_back(&word);
  std::sort(ordered.begin(), ordered.end(),
            [](const auto* a, const auto* b) { return a->text < b->text; });
  std::string data = "version=" +
                     std::to_string(kProgrammingVocabularyFormatVersion) + "\n";
  for (const auto* word : ordered) {
    data += word->text;
    data += '\t';
    data += std::to_string(word->typed);
    data += '\t';
    data += std::to_string(word->selected);
    data += '\n';
  }
  return data;
}

}  // namespace autoime
