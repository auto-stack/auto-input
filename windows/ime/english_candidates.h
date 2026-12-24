#ifndef AUTOIME_ENGLISH_CANDIDATES_H_
#define AUTOIME_ENGLISH_CANDIDATES_H_

#include <string>
#include <string_view>
#include <vector>

namespace autoime {

inline constexpr size_t kEnglishCodeMax = 32;
inline constexpr size_t kEnglishPageSize = 5;
inline constexpr char kEnglishWordList[] = "autoime_english_words.txt";
inline constexpr char kEnglishPhraseFile[] = "autoime_english_phrases.tsv";

struct EnglishPhrase {
  std::string code;
  std::string text;  // UTF-8, preserving the spelling supplied by the user.
};

// Text already committed by the host. If the left sample is truncated, a
// separator must be visible to establish the beginning of the current token.
std::string EnglishPrefix(std::wstring_view left, bool starts_at_boundary,
                          wchar_t following);
std::string EnglishInitials(std::string_view phrase);
bool IsEnglishCode(std::string_view code);
bool IsEnglishPhraseText(std::string_view phrase);

std::vector<std::string> MatchEnglishCandidates(
    std::string_view prefix, const std::vector<EnglishPhrase>& phrases,
    const std::vector<std::string>& sorted_words, size_t page = 0,
    bool* has_more = nullptr,
    const std::vector<std::string>& vocabulary = {},
    bool allow_vocabulary_prefix = false,
    std::vector<uint8_t>* sources = nullptr);

// The bundled word list is sorted lowercase ASCII, one word per line.
bool LoadEnglishWords(const std::string& path, std::vector<std::string>* words);
// Missing phrase files are empty. Invalid files leave the output untouched.
bool LoadEnglishPhrases(const std::string& path, std::vector<EnglishPhrase>* phrases);
bool ParseEnglishPhrases(std::string_view data, std::vector<EnglishPhrase>* phrases);
std::string SerializeEnglishPhrases(const std::vector<EnglishPhrase>& phrases);
// Called under the profile owner's write lock. A previous row is identified
// by its code and text, so editing or deleting one does not affect siblings.
bool UpdateEnglishPhrase(const std::string& path, const EnglishPhrase* previous,
                         const EnglishPhrase* replacement, std::string* detail);

}  // namespace autoime

#endif  // AUTOIME_ENGLISH_CANDIDATES_H_
