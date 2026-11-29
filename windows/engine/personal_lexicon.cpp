// AutoInput personal Chinese lexicon file - implementation (PLAN-003 T-02).
#include "personal_lexicon.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>

#include "personal_reading.h"

namespace autoime {
namespace {

const char* const kFileName = "autoime_personal.dict.yaml";
const char* const kPlaceholderText = "AutoIME";
const double kDefaultWeight = 100.0;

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

// PLAN-003 review F2: a failed read reports the Win32 error so the caller can
// tell "never existed" (ERROR_FILE_NOT_FOUND / ERROR_PATH_NOT_FOUND) from
// "exists but unreadable" (sharing violation, access denied, I/O error).
bool ReadAll(const std::string& path, std::string* out, DWORD* error) {
  HANDLE h = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    *error = GetLastError();
    return false;
  }
  out->clear();
  char buffer[8192];
  for (;;) {
    DWORD n = 0;
    if (!ReadFile(h, buffer, sizeof(buffer), &n, nullptr)) {
      *error = GetLastError();
      CloseHandle(h);
      return false;
    }
    if (n == 0) break;
    out->append(buffer, n);
  }
  CloseHandle(h);
  return true;
}

// PLAN-003 review F8: a failed replace must not leave the temporary file
// behind (it would look like debris of a half-written transaction).
bool WriteAllAtomic(const std::string& path, const std::string& data,
                    DWORD* error) {
  *error = 0;
  const std::string tmp = path + ".tmp";
  HANDLE h = CreateFileW(Wide(tmp).c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    *error = GetLastError();
    return false;
  }
  bool wrote = true;
  size_t off = 0;
  while (off < data.size()) {
    const DWORD chunk = static_cast<DWORD>(
        data.size() - off > 65536 ? 65536 : data.size() - off);
    DWORD n = 0;
    if (!WriteFile(h, data.data() + off, chunk, &n, nullptr) || n == 0) {
      *error = GetLastError();
      wrote = false;
      break;
    }
    off += n;
  }
  if (wrote && !FlushFileBuffers(h)) {
    *error = GetLastError();
    wrote = false;
  }
  CloseHandle(h);
  if (!wrote) {
    DeleteFileW(Wide(tmp).c_str());
    return false;
  }
  if (!MoveFileExW(Wide(tmp).c_str(), Wide(path).c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    *error = GetLastError();
    DeleteFileW(Wide(tmp).c_str());
    return false;
  }
  return true;
}

std::string Trim(const std::string& s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
    ++a;
  while (b > a &&
         (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' ||
          s[b - 1] == '\n'))
    --b;
  return s.substr(a, b - a);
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

}  // namespace

std::string PersonalLexicon::DefaultFileText() {
  return std::string(
      "# Rime dictionary - AutoIME personal Chinese lexicon (PLAN-003).\n"
      "# encoding: utf-8\n"
      "#\n"
      "# PERSONAL layer, owned by the quick-add window (\"添加到个人词库…\").\n"
      "# One entry per line:\n"
      "#\n"
      "#   <text><TAB><standard pinyin syllables separated by spaces>"
      "<TAB><weight>\n"
      "#\n"
      "# The reading is the standard syllable sequence of the whole text, e.g.\n"
      "# `奥司他韦  ao si ta wei  100`. One entry per text+reading pair: the\n"
      "# pinyin algebra derives the full, abbreviated and mixed spellings from\n"
      "# it, so aositawei / astw / asitw all recall the same record. Saving the\n"
      "# same text+reading twice is idempotent; a different reading is a\n"
      "# separate record. The last row is an inert placeholder that keeps the\n"
      "# table compilable while it is empty.\n"
      "---\n"
      "name: autoime_personal\n"
      "version: \"0.1.0\"\n"
      "sort: by_weight\n"
      "columns:\n"
      "  - text\n"
      "  - code\n"
      "  - weight\n"
      "...\n");
}

bool PersonalLexicon::IsPlaceholder(const PersonalEntry& entry) {
  if (entry.text != kPlaceholderText) return false;
  for (const std::string& syllable : Split(entry.reading, ' ')) {
    bool all_z = !syllable.empty();
    for (char c : syllable) {
      if (c != 'z') all_z = false;
    }
    if (all_z) return true;
  }
  return false;
}

bool PersonalLexicon::Load(const std::string& user_dir, std::string* error) {
  path_ = Join(user_dir, kFileName);
  entries_.clear();
  header_.clear();
  original_bytes_.clear();
  existed_ = false;
  std::string body;
  DWORD read_error = 0;
  if (!ReadAll(path_, &body, &read_error)) {
    if (read_error != ERROR_FILE_NOT_FOUND &&
        read_error != ERROR_PATH_NOT_FOUND) {
      // P003-F2: the table exists but cannot be read (locked, denied, I/O).
      // Treating that as "never existed" would let the next successful commit
      // replace the user's records with a table holding only the new word.
      if (error)
        *error = "无法读取现有个人词库（错误 " + std::to_string(read_error) +
                 "），本次未做任何修改";
      return false;
    }
    // A profile that never saved anything starts from the shipped template.
    const std::string templ = DefaultFileText();
    header_ = templ.substr(0, templ.find("...\n") + 4);
    return true;
  }
  existed_ = true;
  original_bytes_ = body;
  if (body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xEF &&
      static_cast<unsigned char>(body[1]) == 0xBB &&
      static_cast<unsigned char>(body[2]) == 0xBF)
    body.erase(0, 3);
  size_t pos = 0;
  bool in_body = false;
  size_t body_start = std::string::npos;
  while (pos < body.size()) {
    const size_t nl = body.find('\n', pos);
    std::string line =
        body.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? body.size() : nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!in_body) {
      if (line == "...") {
        in_body = true;
        body_start = pos;
      }
      continue;
    }
    if (line.empty() || line[0] == '#') continue;
    const std::vector<std::string> cols = Split(line, '\t');
    if (cols.size() < 2) continue;
    PersonalEntry entry;
    entry.text = Trim(cols[0]);
    entry.reading = Trim(cols[1]);
    entry.weight = cols.size() > 2 ? std::atof(Trim(cols[2]).c_str())
                                   : kDefaultWeight;
    if (entry.weight <= 0.0) entry.weight = kDefaultWeight;
    if (entry.text.empty() || entry.reading.empty()) continue;
    if (IsPlaceholder(entry)) continue;  // re-emitted on serialize
    entries_.push_back(entry);
  }
  if (body_start == std::string::npos) {
    // Final-review finding (data loss): this used to rebuild the header from
    // the template and keep only the rows it could parse, so a damaged header
    // silently dropped records and the next save wrote that loss back. A file
    // whose front matter is gone is treated like an unreadable one: the
    // transaction aborts and the user is told why.
    if (error) *error = "词库文件缺少 YAML 头，请修复后再保存（本次未写入）";
    return false;
  }
  header_ = body.substr(0, body_start);
  return true;
}


bool PersonalLexicon::Add(const std::string& raw_text, const std::string& reading,
                          bool* already_present, std::string* error) {
  if (already_present) *already_present = false;
  // P003-F11: a pasted word may carry line breaks or spaces around it.
  const std::string text = PinyinReadingSource::TrimText(raw_text);
  std::string text_error;
  if (!PinyinReadingSource::ValidateText(text, &text_error)) {
    if (error) *error = text_error;
    return false;
  }
  std::string normalized;
  if (!PinyinReadingSource::NormalizeReading(reading, &normalized, error))
    return false;
  for (const PersonalEntry& entry : entries_) {
    if (entry.text == text && entry.reading == normalized) {
      if (already_present) *already_present = true;
      return true;
    }
  }
  entries_.push_back(PersonalEntry{text, normalized, kDefaultWeight});
  return true;
}

bool PersonalLexicon::Remove(const std::string& raw_text,
                             const std::string& reading, bool* removed,
                             std::string* error) {
  if (removed) *removed = false;
  const std::string text = PinyinReadingSource::TrimText(raw_text);
  std::string normalized = reading;
  if (!normalized.empty() &&
      !PinyinReadingSource::NormalizeReading(reading, &normalized, error))
    return false;
  for (auto it = entries_.begin(); it != entries_.end(); ++it) {
    if (it->text != text) continue;
    if (!normalized.empty() && it->reading != normalized) continue;
    entries_.erase(it);
    if (removed) *removed = true;
    return true;
  }
  return true;
}

std::string PersonalLexicon::Serialize() const {
  std::string out = header_;
  if (out.empty() || out.back() != '\n') out += "\n";
  bool wrote_entry = false;
  for (const PersonalEntry& entry : entries_) {
    if (IsPlaceholder(entry)) continue;
    char weight[32];
    std::snprintf(weight, sizeof(weight), "%.0f", entry.weight);
    out += entry.text + "\t" + entry.reading + "\t" + weight + "\n";
    wrote_entry = true;
  }
  if (!wrote_entry) {
    out += std::string(kPlaceholderText) + "\t" +
           "z z z z z z z z z z z z z z z z" + "\t1\n";
  }
  return out;
}

bool PersonalLexicon::Commit(std::string* error) {
  DWORD write_error = 0;
  if (!WriteAllAtomic(path_, Serialize(), &write_error)) {
    if (error)
      *error = write_error == ERROR_ACCESS_DENIED
                   ? "无法写入个人词库文件（文件为只读或被占用）"
                   : "无法写入个人词库文件（错误 " +
                         std::to_string(write_error) + "）";
    return false;
  }
  return true;
}

}  // namespace autoime
