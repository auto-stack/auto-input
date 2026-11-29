// AutoInput offline reading lookup for personal Chinese entries (PLAN-003 T-01).
//
// The quick-add window turns "奥司他韦" into the standard syllable sequence
// `ao si ta wei` before anything is written. The source is the locked Luna
// pinyin dictionary that ships with AutoInput's engine payload
// (data/luna_pinyin.dict.yaml, the same file whose SHA-256 is frozen in
// windows/installer/bundle-manifest.json). Nothing is fetched at runtime.
//
// This module only collects CANDIDATE readings per character (and whole-word
// readings when the dictionary lists the exact word). Ranking them is the
// engine's job: the owner replays each candidate through librime and keeps the
// readings that actually produce the text (see ResolveReadingText in
// windows/engine/engine_server.cpp). That keeps the dictionary's own weights and
// the shipped vocabulary - the thing the user will type against - as the oracle,
// instead of a heuristic on incomplete per-character statistics.
//
// Boundaries kept from T-01: 1..12 CJK ideographs, syllables of 1..6 letters,
// normalised reading <= 31 characters (schema max_code_length is 32).
#ifndef AUTOIME_PERSONAL_READING_H_
#define AUTOIME_PERSONAL_READING_H_

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace autoime {

struct ReadingOption {
  std::string reading;  // "ao si ta wei"
  std::string detail;   // human-readable provenance of this option
};

struct ReadingResult {
  bool ok = false;
  std::string error;                  // concrete reason when !ok
  std::vector<ReadingOption> options;  // exactly one means "no confirmation"
  bool needs_confirmation() const { return options.size() > 1; }
};

class PinyinReadingSource {
 public:
  // Loads <shared_data_dir>\luna_pinyin.dict.yaml. Safe to call repeatedly; a
  // failed load leaves the source unusable and reports why.
  bool Load(const std::string& shared_data_dir, std::string* error);
  bool loaded() const { return loaded_; }
  const std::string& path() const { return path_; }
  // First 16 hex digits of the source file's SHA-256 (bundle identity).
  const std::string& sha256_prefix() const { return sha256_prefix_; }
  uint64_t bytes() const { return bytes_; }

  // Candidate readings of the whole entry.
  //  * `whole_word` holds the codes of an exact word entry (may be empty);
  //  * `per_char` holds, for every character, its candidate codes best-first.
  // False when a character has no reading at all (error explains which).
  bool Candidates(const std::string& text_utf8,
                  std::vector<std::string>* whole_word,
                  std::vector<std::vector<std::string>>* per_char,
                  std::string* error) const;

  // True when every code unit is a CJK ideograph this source can look up.
  static bool ValidateText(const std::string& text_utf8, std::string* error);
  // P003-F11: removes leading/trailing whitespace, including the line breaks a
  // paste can carry and the ideographic space. Applied to a word before it is
  // validated, resolved or stored.
  static std::string TrimText(const std::string& text_utf8);
  // Lowercases and collapses whitespace; rejects anything but a-z and spaces.
  static bool NormalizeReading(const std::string& in, std::string* out,
                               std::string* error);
  // Longest entry this build accepts.
  static size_t MaxTextCodepoints();
  static size_t MaxReadingLength();
  // Splits "ao si ta wei" into syllables.
  static std::vector<std::string> Syllables(const std::string& reading);
  // "ao si ta wei" -> "aositawei" (the keys replayed through the engine).
  static std::string Keys(const std::string& reading);

 private:
  struct Entry {
    std::string code;
    double share = 0.0;  // recorded percentage, or 100 when unstated
  };
  std::vector<Entry> CharReadings(const std::string& ch) const;
  std::vector<Entry> WordReadings(const std::string& text) const;

  bool loaded_ = false;
  std::string path_;
  std::string sha256_prefix_;
  uint64_t bytes_ = 0;
  // Exact-word index built once at load (P003-F9): text -> rows in file order.
  std::unordered_map<std::string, std::vector<Entry>> words_;
  std::unordered_map<std::string, std::vector<Entry>> chars_;
};

}  // namespace autoime

#endif  // AUTOIME_PERSONAL_READING_H_
