#include "english_candidates.h"

#include <algorithm>
#include <cerrno>
#include <fstream>
#include <unordered_set>
#include <utility>
#include <windows.h>

#include "edit_model.h"
#include "../../core/programming_vocabulary.h"

namespace autoime {
namespace {

bool Letter(wchar_t c) {
  return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
}

bool Space(wchar_t c) {
  return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

char Lower(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

char Upper(char c) {
  return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
}

std::string Lowercase(std::string_view code) {
  std::string result(code);
  std::transform(result.begin(), result.end(), result.begin(), Lower);
  return result;
}

bool LowercaseLetters(std::string_view word) {
  return std::all_of(word.begin(), word.end(), [](char c) {
    return c >= 'a' && c <= 'z';
  });
}

constexpr size_t kMaxPhraseBytes = 4096;
constexpr size_t kMaxPhraseFileBytes = 4 * 1024 * 1024;

}  // namespace

std::string EnglishPrefix(std::wstring_view left, bool starts_at_boundary,
                          wchar_t following) {
  if (following != L'\0' && !Space(following)) return {};
  size_t start = left.size();
  while (start && Letter(left[start - 1])) --start;
  const auto word = left.substr(start);
  if (word.size() < 2 || word.size() > kEnglishCodeMax) return {};
  if (start ? !Space(left[start - 1]) : !starts_at_boundary) return {};
  std::string prefix;
  prefix.reserve(word.size());
  for (wchar_t c : word) prefix.push_back(static_cast<char>(c));
  return prefix;
}

std::string EnglishInitials(std::string_view phrase) {
  std::string initials;
  bool starts_word = true;
  for (const unsigned char c : phrase) {
    if (Space(c)) {
      starts_word = true;
    } else if (starts_word) {
      if (!Letter(c) || initials.size() == kEnglishCodeMax) return {};
      initials.push_back(Lower(static_cast<char>(c)));
      starts_word = false;
    }
  }
  return initials.size() >= 2 ? initials : std::string{};
}

bool IsEnglishCode(std::string_view code) {
  return code.size() >= 2 && code.size() <= kEnglishCodeMax &&
         std::all_of(code.begin(), code.end(), [](unsigned char c) {
           return Letter(c);
         });
}

bool IsEnglishPhraseText(std::string_view phrase) {
  if (phrase.empty() || phrase.size() > kMaxPhraseBytes ||
      phrase.find_first_of(std::string_view("\t\r\n\0", 4)) !=
          std::string_view::npos ||
      std::all_of(phrase.begin(), phrase.end(), [](unsigned char c) {
        return Space(c);
      })) {
    return false;
  }
  return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, phrase.data(),
                             static_cast<int>(phrase.size()), nullptr, 0) > 0;
}

std::vector<std::string> MatchEnglishCandidates(
    std::string_view prefix, const std::vector<EnglishPhrase>& phrases,
    const std::vector<std::string>& sorted_words, size_t page, bool* has_more,
    const std::vector<std::string>& vocabulary,
    bool allow_vocabulary_prefix, std::vector<uint8_t>* sources) {
  if (has_more) *has_more = false;
  if (sources) sources->clear();
  if (!IsEnglishCode(prefix) &&
      !(allow_vocabulary_prefix && IsProgrammingVocabularyPrefix(prefix)))
    return {};
  const std::string key = Lowercase(prefix);
  size_t skip = page * kEnglishPageSize;
  std::vector<std::string> matches;
  std::unordered_set<std::string_view> personal_text;
  auto append = [&](const std::string& text, uint8_t source) {
    if (skip) {
      --skip;
      return false;
    }
    if (matches.size() == kEnglishPageSize) {
      if (has_more) *has_more = true;
      return true;
    }
    matches.push_back(text);
    if (sources) sources->push_back(source);
    return false;
  };
  for (const auto& phrase : phrases) {
    if (phrase.code == key && phrase.text != prefix &&
        personal_text.insert(phrase.text).second && append(phrase.text, 0)) {
      return matches;
    }
  }
  // PLAN-029: personal programming words follow complete manual shortcodes and
  // precede the bundled English word list. Their matching/sorting was already
  // fixed by the vocabulary contract; this loop only performs the shared
  // output-text de-duplication and global five-item page offset.
  for (const auto& text : vocabulary) {
    if (text == prefix || !personal_text.insert(text).second) continue;
    if (append(text, 1)) return matches;
  }

  const bool uppercase = std::all_of(prefix.begin(), prefix.end(), [](char c) {
    return c >= 'A' && c <= 'Z';
  });
  const bool titlecase = prefix.front() != key.front() &&
                         LowercaseLetters(prefix.substr(1));
  if (!LowercaseLetters(prefix) && !uppercase && !titlecase) return matches;
  for (auto it = std::lower_bound(sorted_words.begin(), sorted_words.end(), key);
       it != sorted_words.end() && it->compare(0, key.size(), key) == 0; ++it) {
    if (it->size() == prefix.size()) continue;
    std::string matched = *it;
    if (uppercase) {
      std::transform(matched.begin(), matched.end(), matched.begin(), Upper);
    } else if (titlecase) {
      matched.front() = Upper(matched.front());
    }
    if (personal_text.find(matched) == personal_text.end() &&
        append(matched, 0)) break;
  }
  return matches;
}

bool LoadEnglishWords(const std::string& path, std::vector<std::string>* words) {
  const auto wide = Utf8ToUtf16(path);
  std::ifstream file(wide.c_str());
  std::vector<std::string> result;
  for (std::string word; std::getline(file, word);) {
    if (word.size() < 3 || word.size() > kEnglishCodeMax ||
        !LowercaseLetters(word) || (!result.empty() && word <= result.back())) {
      return false;
    }
    result.push_back(std::move(word));
  }
  if (file.bad() || !file.eof() || result.empty()) return false;
  *words = std::move(result);
  return true;
}

bool ParseEnglishPhrases(std::string_view data, std::vector<EnglishPhrase>* phrases) {
  if (data.size() > kMaxPhraseFileBytes) return false;
  std::vector<EnglishPhrase> result;
  while (!data.empty()) {
    const size_t end = data.find('\n');
    auto line = data.substr(0, end);
    data.remove_prefix(end == std::string_view::npos ? data.size() : end + 1);
    const size_t split = line.find('\t');
    if (split == std::string_view::npos) return false;
    const auto code = line.substr(0, split);
    const auto text = line.substr(split + 1);
    if (!IsEnglishCode(code) || !LowercaseLetters(code) ||
        !IsEnglishPhraseText(text)) return false;
    result.push_back({std::string(code), std::string(text)});
  }
  *phrases = std::move(result);
  return true;
}

bool LoadEnglishPhrases(const std::string& path, std::vector<EnglishPhrase>* phrases) {
  const auto wide = Utf8ToUtf16(path);
  std::ifstream file(wide.c_str(), std::ios::binary);
  if (!file) {
    if (errno != ENOENT) return false;
    phrases->clear();
    return true;
  }
  file.seekg(0, std::ios::end);
  const std::streamoff size = file.tellg();
  if (size < 0 || size > static_cast<std::streamoff>(kMaxPhraseFileBytes)) return false;
  file.seekg(0);
  std::string data(static_cast<size_t>(size), '\0');
  if (!file.read(data.data(), static_cast<std::streamsize>(data.size()))) return false;
  return ParseEnglishPhrases(data, phrases);
}

std::string SerializeEnglishPhrases(const std::vector<EnglishPhrase>& phrases) {
  std::string data;
  for (const auto& phrase : phrases) {
    data += phrase.code;
    data += '\t';
    data += phrase.text;
    data += '\n';
  }
  return data;
}

bool UpdateEnglishPhrase(const std::string& path, const EnglishPhrase* previous,
                         const EnglishPhrase* replacement, std::string* detail) {
  if (replacement && (!IsEnglishCode(replacement->code) ||
                      !IsEnglishPhraseText(replacement->text))) {
    *detail = "短码需要 2 至 32 个英文字母，词组需要单行有效文字";
    return false;
  }
  std::vector<EnglishPhrase> entries;
  if (!LoadEnglishPhrases(path, &entries)) {
    *detail = "无法读取英文短语档案";
    return false;
  }
  const std::string original = SerializeEnglishPhrases(entries);
  auto matches = [](const EnglishPhrase& row, const EnglishPhrase& target) {
    return row.code == Lowercase(target.code) && row.text == target.text;
  };
  size_t position = entries.size();
  if (previous) {
    const auto it = std::find_if(entries.begin(), entries.end(),
                                [&](const auto& row) { return matches(row, *previous); });
    if (it == entries.end()) {
      *detail = "原短语已修改或删除，请重新加载";
      return false;
    }
    position = static_cast<size_t>(it - entries.begin());
    entries.erase(it);
  }
  if (replacement && std::none_of(entries.begin(), entries.end(),
                                 [&](const auto& row) { return matches(row, *replacement); })) {
    entries.insert(entries.begin() + position,
                   {Lowercase(replacement->code), replacement->text});
  }
  const std::string content = SerializeEnglishPhrases(entries);
  if (content == original) return true;
  if (content.size() > kMaxPhraseFileBytes) {
    *detail = "英文短语档案已达到容量上限";
    return false;
  }

  const std::wstring destination = Utf8ToUtf16(path);
  const std::wstring temp = destination + L".tmp";
  HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    *detail = "无法写入英文短语档案";
    return false;
  }
  const DWORD size = static_cast<DWORD>(content.size());
  DWORD written = 0;
  const bool saved = WriteFile(file, content.data(), size, &written, nullptr) &&
                     written == size && FlushFileBuffers(file);
  CloseHandle(file);
  if (!saved || !MoveFileExW(temp.c_str(), destination.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(temp.c_str());
    *detail = "无法替换英文短语档案，已保留上一份数据";
    return false;
  }
  return true;
}

}  // namespace autoime
