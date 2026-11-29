// AutoInput offline reading lookup - implementation (PLAN-003 T-01).
#include "personal_reading.h"

#include <windows.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace autoime {
namespace {

constexpr size_t kMaxTextCodepoints = 12;
constexpr size_t kMaxReadingLength = 31;  // schema max_code_length 32, keep room
constexpr size_t kMaxCandidatesPerChar = 4;

std::wstring Wide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                    static_cast<int>(utf8.size()), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &out[0], n);
  return out;
}

std::string Join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (!b.empty() && (b[0] == '\\' || b[0] == '/')) return b;
  if (a.back() == '\\' || a.back() == '/') return a + b;
  return a + "\\" + b;
}

bool ReadAll(const std::string& path, std::string* out) {
  HANDLE h = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  out->clear();
  char buffer[8192];
  DWORD n = 0;
  while (ReadFile(h, buffer, sizeof(buffer), &n, nullptr) && n > 0)
    out->append(buffer, n);
  CloseHandle(h);
  return true;
}

std::string Sha256Prefix(const std::string& bytes) {
  HCRYPTPROV prov = 0;
  if (!CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_AES,
                            CRYPT_VERIFYCONTEXT))
    return std::string();
  HCRYPTHASH hash = 0;
  std::string out;
  if (CryptCreateHash(prov, CALG_SHA_256, 0, 0, &hash)) {
    if (CryptHashData(hash, reinterpret_cast<const BYTE*>(bytes.data()),
                      static_cast<DWORD>(bytes.size()), 0)) {
      BYTE digest[32];
      DWORD len = sizeof(digest);
      if (CryptGetHashParam(hash, HP_HASHVAL, digest, &len, 0)) {
        char hex[17] = {};
        for (int i = 0; i < 8; ++i)
          std::snprintf(hex + i * 2, sizeof(hex) - static_cast<size_t>(i) * 2,
                        "%02X", digest[i]);
        out.assign(hex, 16);
      }
    }
    CryptDestroyHash(hash);
  }
  CryptReleaseContext(prov, 0);
  return out;
}

std::vector<std::string> SplitUtf8Codepoints(const std::string& text) {
  std::vector<std::string> out;
  size_t i = 0;
  while (i < text.size()) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    size_t len = 1;
    if ((c & 0x80) == 0) len = 1;
    else if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    if (i + len > text.size()) len = 1;
    out.push_back(text.substr(i, len));
    i += len;
  }
  return out;
}

unsigned int Utf8Codepoint(const std::string& ch) {
  const unsigned char* p = reinterpret_cast<const unsigned char*>(ch.data());
  if (ch.size() == 1) return p[0];
  if (ch.size() == 2) return ((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu);
  if (ch.size() == 3)
    return ((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
  if (ch.size() == 4)
    return ((p[0] & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) |
           ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
  return 0;
}

bool IsCjkIdeograph(unsigned int cp) {
  return (cp >= 0x4E00 && cp <= 0x9FFF) ||   // CJK Unified Ideographs
         (cp >= 0x3400 && cp <= 0x4DBF) ||   // Extension A
         (cp >= 0xF900 && cp <= 0xFAFF) ||   // Compatibility Ideographs
         cp == 0x3007;                       // 〇
}

std::vector<std::string> Split(const std::string& s, char sep) {
  std::vector<std::string> out;
  size_t pos = 0;
  while (pos <= s.size()) {
    const size_t at = s.find(sep, pos);
    out.push_back(s.substr(pos, at == std::string::npos ? std::string::npos
                                                        : at - pos));
    if (at == std::string::npos) break;
    pos = at + 1;
  }
  return out;
}

std::string Trim(const std::string& s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
  return s.substr(a, b - a);
}

// The dictionary's third column is the share of that character's word usage, or
// absent. Absent means "single-character entry without a recorded share" and is
// ranked just below an explicit 100%; the engine decides which reading really
// produces the character.
double ParseShare(const std::string& raw) {
  if (raw.empty()) return 90.0;
  std::string v = raw;
  if (!v.empty() && v.back() == '%') v.pop_back();
  const double d = std::atof(v.c_str());
  if (d <= 0.0) return 0.0;
  return d > 100.0 ? 100.0 : d;
}

// Best-first, de-duplicated candidate codes with the recorded shares dropped to
// zero for a dominant form only when the dictionary actually recorded shares.
std::vector<std::pair<std::string, double>> RankCodes(
    const std::vector<std::pair<std::string, double>>& entries) {
  std::vector<std::pair<std::string, double>> merged;
  for (const auto& entry : entries) {
    bool found = false;
    for (auto& kept : merged) {
      if (kept.first == entry.first) {
        kept.second = (std::max)(kept.second, entry.second);
        found = true;
        break;
      }
    }
    if (!found) merged.push_back(entry);
  }
  std::stable_sort(merged.begin(), merged.end(),
                   [](const std::pair<std::string, double>& a,
                      const std::pair<std::string, double>& b) {
                     return a.second > b.second;
                   });
  return merged;
}

}  // namespace

size_t PinyinReadingSource::MaxTextCodepoints() { return kMaxTextCodepoints; }
size_t PinyinReadingSource::MaxReadingLength() { return kMaxReadingLength; }

std::vector<std::string> PinyinReadingSource::Syllables(
    const std::string& reading) {
  std::vector<std::string> out;
  for (const std::string& part : Split(reading, ' ')) {
    const std::string trimmed = Trim(part);
    if (!trimmed.empty()) out.push_back(trimmed);
  }
  return out;
}

std::string PinyinReadingSource::Keys(const std::string& reading) {
  std::string keys;
  for (const std::string& syllable : Syllables(reading)) keys += syllable;
  return keys;
}

bool PinyinReadingSource::ValidateText(const std::string& text_utf8,
                                       std::string* error) {
  if (text_utf8.empty()) {
    if (error) *error = "词条为空";
    return false;
  }
  const std::vector<std::string> chars = SplitUtf8Codepoints(text_utf8);
  if (chars.size() > kMaxTextCodepoints) {
    if (error) *error = "词条过长（上限 12 个汉字）";
    return false;
  }
  for (const std::string& ch : chars) {
    if (!IsCjkIdeograph(Utf8Codepoint(ch))) {
      if (error) *error = "词条只支持汉字（当前包含「" + ch + "」）";
      return false;
    }
  }
  return true;
}

bool PinyinReadingSource::NormalizeReading(const std::string& in,
                                           std::string* out,
                                           std::string* error) {
  std::string norm;
  bool pending_space = false;
  for (char c : in) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!norm.empty()) pending_space = true;
      continue;
    }
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
      if (error) *error = "读音只能用拼音字母和空格";
      return false;
    }
    if (pending_space) {
      norm.push_back(' ');
      pending_space = false;
    }
    norm.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
  }
  if (norm.empty()) {
    if (error) *error = "读音为空";
    return false;
  }
  if (norm.size() > kMaxReadingLength) {
    if (error) *error = "读音过长";
    return false;
  }
  for (const std::string& syllable : Syllables(norm)) {
    if (syllable.empty() || syllable.size() > 6) {
      if (error) *error = "读音音节无效：" + syllable;
      return false;
    }
    bool has_vowel = false;
    for (char c : syllable) {
      if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'v')
        has_vowel = true;
    }
    if (!has_vowel) {
      if (error) *error = "读音音节无效：" + syllable;
      return false;
    }
  }
  *out = norm;
  return true;
}

bool PinyinReadingSource::Load(const std::string& shared_data_dir,
                               std::string* error) {
  if (loaded_) return true;
  if (shared_data_dir.empty()) {
    if (error) *error = "找不到共享数据目录，无法判定读音";
    return false;
  }
  const std::string path = Join(shared_data_dir, "luna_pinyin.dict.yaml");
  std::string body;
  if (!ReadAll(path, &body)) {
    if (error) *error = "读音来源缺失：" + path;
    return false;
  }
  if (body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xEF &&
      static_cast<unsigned char>(body[1]) == 0xBB &&
      static_cast<unsigned char>(body[2]) == 0xBF)
    body.erase(0, 3);
  path_ = path;
  bytes_ = body.size();
  sha256_prefix_ = Sha256Prefix(body);
  size_t pos = 0;
  bool in_body = false;
  chars_.clear();
  words_.clear();
  while (pos < body.size()) {
    const size_t nl = body.find('\n', pos);
    std::string line =
        body.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? body.size() : nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!in_body) {
      if (line == "...") in_body = true;
      continue;
    }
    if (line.empty() || line[0] == '#') continue;
    const std::vector<std::string> cols = Split(line, '\t');
    if (cols.size() < 2) continue;
    const std::string& text = cols[0];
    const std::string& code = cols[1];
    if (text.empty() || code.empty()) continue;
    const double share = cols.size() > 2 ? ParseShare(cols[2]) : ParseShare("");
    // P003-F9: every row is indexed by its exact text once, here, so a resolve
    // is a hash lookup instead of a scan of the whole ~960 KB table.
    words_[text].push_back(Entry{code, share});
    // Only single characters are indexed per character.
    if (SplitUtf8Codepoints(text).size() == 1)
      chars_[text].push_back(Entry{code, share});
  }
  loaded_ = !chars_.empty();
  if (!loaded_) {
    if (error) *error = "读音来源没有可用单字条目：" + path;
    return false;
  }
  return true;
}

std::vector<PinyinReadingSource::Entry> PinyinReadingSource::CharReadings(
    const std::string& ch) const {
  const auto it = chars_.find(ch);
  if (it == chars_.end()) return std::vector<Entry>();
  std::vector<Entry> out;
  for (const auto& ranked : RankCodes([&] {
         std::vector<std::pair<std::string, double>> pairs;
         for (const Entry& entry : it->second)
           pairs.emplace_back(entry.code, entry.share);
         return pairs;
       }())) {
    out.push_back(Entry{ranked.first, ranked.second});
  }
  return out;
}

std::vector<PinyinReadingSource::Entry> PinyinReadingSource::WordReadings(
    const std::string& text) const {
  std::vector<std::pair<std::string, double>> pairs;
  const auto it = words_.find(text);
  if (it != words_.end()) {
    for (const Entry& entry : it->second) pairs.emplace_back(entry.code, entry.share);
  }
  std::vector<Entry> out;
  for (const auto& ranked : RankCodes(pairs))
    out.push_back(Entry{ranked.first, ranked.second});
  return out;
}

std::string PinyinReadingSource::TrimText(const std::string& text_utf8) {
  const std::vector<std::string> chars = SplitUtf8Codepoints(text_utf8);
  auto space = [](const std::string& ch) {
    const unsigned int cp = Utf8Codepoint(ch);
    // ASCII whitespace, NBSP, the ideographic space and a pasted BOM.
    return (cp >= 0x09 && cp <= 0x0D) || cp == 0x20 || cp == 0xA0 ||
           cp == 0x3000 || cp == 0xFEFF;
  };
  size_t a = 0;
  size_t b = chars.size();
  while (a < b && space(chars[a])) ++a;
  while (b > a && space(chars[b - 1])) --b;
  std::string out;
  for (size_t i = a; i < b; ++i) out += chars[i];
  return out;
}

bool PinyinReadingSource::Candidates(
    const std::string& text_utf8, std::vector<std::string>* whole_word,
    std::vector<std::vector<std::string>>* per_char,
    std::string* error) const {
  if (!loaded_) {
    if (error) *error = "读音来源尚未加载";
    return false;
  }
  std::string text_error;
  if (!ValidateText(text_utf8, &text_error)) {
    if (error) *error = text_error;
    return false;
  }
  if (whole_word) whole_word->clear();
  if (per_char) per_char->clear();
  for (const Entry& entry : WordReadings(text_utf8)) {
    if (whole_word) whole_word->push_back(entry.code);
  }
  for (const std::string& ch : SplitUtf8Codepoints(text_utf8)) {
    const std::vector<Entry> readings = CharReadings(ch);
    if (readings.empty()) {
      if (error) *error = "读音来源里没有「" + ch + "」，无法判定读音";
      return false;
    }
    std::vector<std::string> codes;
    for (const Entry& entry : readings) {
      codes.push_back(entry.code);
      if (codes.size() >= kMaxCandidatesPerChar) break;
    }
    if (per_char) per_char->push_back(codes);
  }
  return true;
}

}  // namespace autoime
