// AutoInput offline profile backup and restore (PLAN-005) - implementation.
//
// Container (little-endian):
//   magic[8] "AIPROF01"
//   u32 manifest_len
//   u32 entry_count
//   u64 payload_bytes
//   manifest (UTF-8 key=value lines)
//   entry* { u32 name_len, name, u32 flags=0, u64 data_len, sha256[32], data }
//   sha256[32] over every preceding byte (whole-archive integrity)
//
// Everything is validated before extraction: limits, path grammar, manifest
// consistency, per-file digests and the trailer. Restore writes a journal next
// to the profile so an interrupted directory swap is settled on the next run.
#include "profile_backup.h"

#include "engine_version.h"
#include "../../core/programming_vocabulary.h"
#include "../ime/english_candidates.h"
#include "../ime/user_settings.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace autoime {
namespace {

constexpr char kMagic[8] = {'A', 'I', 'P', 'R', 'O', 'F', '0', '1'};
constexpr uint32_t kLegacyFormatVersion = 1;
constexpr uint32_t kEnglishPhrasesFormatVersion = 2;
constexpr uint32_t kProfileVocabularyFormatVersion = 3;
constexpr uint64_t kMaxArchiveBytes = 256ull << 20;  // 256 MiB
constexpr uint64_t kMaxFileBytes = 64ull << 20;      // 64 MiB
constexpr uint32_t kMaxFiles = 4096;
constexpr size_t kMaxMemberPath = 200;

const char* const kSettingsLayer = "settings";
const char* const kPhraseLayer = "phrases";
const char* const kTermLayer = "terms";
const char* const kPersonalLayer = "personal";
const char* const kLearningLayer = "learning";
const char* const kVocabularyLayer = "vocabulary";

const char* const kSettingsMember = "settings.ini";
const char* const kPhraseMember = "custom_phrase.txt";
const char* const kTermMember = "autoime_user_terms.dict.yaml";
const char* const kPersonalMember = "autoime_personal.dict.yaml";
const char* const kLearningMemberPrefix = "autoime_user.userdb/";
const char* const kVocabularyMember = autoime::kProgrammingVocabularyFile;

const char* const kJournalSuffix = ".restore-journal";
const char* const kOldSettingsSuffix = ".restore-settings-old";
const char* const kNewSettingsSuffix = ".restore-settings-new";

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

std::string Utf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                      &out[0], n, nullptr, nullptr);
  return out;
}

std::string Join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  if (b[0] == '\\' || b[0] == '/') return b;
  if (a.back() == '\\' || a.back() == '/') return a + b;
  return a + "\\" + b;
}

std::string BaseName(const std::string& path) {
  const size_t slash = path.find_last_of("\\/");
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool Exists(const std::string& path) {
  return GetFileAttributesW(Wide(path).c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool IsDir(const std::string& path) {
  const DWORD attrs = GetFileAttributesW(Wide(path).c_str());
  return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool EnsureDir(const std::string& path) {
  if (IsDir(path)) return true;
  CreateDirectoryW(Wide(path).c_str(), nullptr);
  return IsDir(path);
}

bool RemoveTree(const std::string& path) {
  if (!Exists(path) && !IsDir(path)) return true;
  const DWORD attrs = GetFileAttributesW(Wide(path).c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) return true;
  if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
    if (!DeleteFileW(Wide(path).c_str())) {
      SetFileAttributesW(Wide(path).c_str(), FILE_ATTRIBUTE_NORMAL);
      return DeleteFileW(Wide(path).c_str()) != 0;
    }
    return true;
  }
  WIN32_FIND_DATAW fd{};
  HANDLE find = FindFirstFileW(Wide(Join(path, "*")).c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) return false;
  bool ok = true;
  do {
    const std::wstring name = fd.cFileName;
    if (name == L"." || name == L"..") continue;
    const std::string child = Join(path, Utf8(name));
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      if (!RemoveTree(child)) ok = false;
    } else {
      SetFileAttributesW(Wide(child).c_str(), FILE_ATTRIBUTE_NORMAL);
      if (!DeleteFileW(Wide(child).c_str())) ok = false;
    }
  } while (FindNextFileW(find, &fd));
  FindClose(find);
  if (!ok) return false;
  return RemoveDirectoryW(Wide(path).c_str()) != 0;
}

bool ReadWhole(const std::string& path, uint64_t max_bytes, std::string* out,
               std::string* detail) {
  HANDLE h = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    if (detail) *detail = "cannot open " + BaseName(path);
    return false;
  }
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 ||
      static_cast<uint64_t>(size.QuadPart) > max_bytes) {
    CloseHandle(h);
    if (detail) *detail = "file too large: " + BaseName(path);
    return false;
  }
  out->clear();
  out->reserve(static_cast<size_t>(size.QuadPart));
  char buffer[65536];
  DWORD n = 0;
  bool ok = true;
  for (;;) {
    if (!ReadFile(h, buffer, sizeof(buffer), &n, nullptr)) {
      ok = false;
      break;
    }
    if (n == 0) break;
    out->append(buffer, n);
    if (out->size() > max_bytes) {
      ok = false;
      break;
    }
  }
  CloseHandle(h);
  if (!ok && detail) *detail = "cannot read " + BaseName(path);
  return ok;
}

bool WriteWhole(const std::string& path, const std::string& data,
                std::string* detail) {
  const std::string tmp = path + ".tmp";
  HANDLE h = CreateFileW(Wide(tmp).c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    if (detail) *detail = "cannot create " + BaseName(path);
    return false;
  }
  size_t off = 0;
  bool ok = true;
  while (off < data.size()) {
    const DWORD chunk = static_cast<DWORD>(
        std::min<size_t>(data.size() - off, 1u << 20));
    DWORD written = 0;
    if (!WriteFile(h, data.data() + off, chunk, &written, nullptr) ||
        written != chunk) {
      ok = false;
      break;
    }
    off += written;
  }
  if (ok) FlushFileBuffers(h);
  CloseHandle(h);
  if (!ok) {
    DeleteFileW(Wide(tmp).c_str());
    if (detail) *detail = "cannot write " + BaseName(path);
    return false;
  }
  if (!MoveFileExW(Wide(tmp).c_str(), Wide(path).c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD error = GetLastError();
    DeleteFileW(Wide(tmp).c_str());
    if (detail) *detail = "cannot replace " + BaseName(path) + " (" +
                          std::to_string(error) + ")";
    return false;
  }
  return true;
}

std::string UtcStamp() {
  SYSTEMTIME st{};
  GetSystemTime(&st);
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02uT%02u:%02u:%02uZ",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  return buffer;
}

std::string CompactStamp() {
  SYSTEMTIME st{};
  GetSystemTime(&st);
  char buffer[32];
  std::snprintf(buffer, sizeof(buffer), "%04u%02u%02u-%02u%02u%02u",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  return buffer;
}

std::string Hex(const unsigned char* data, size_t size) {
  static const char* digits = "0123456789abcdef";
  std::string out;
  out.reserve(size * 2);
  for (size_t i = 0; i < size; ++i) {
    out.push_back(digits[data[i] >> 4]);
    out.push_back(digits[data[i] & 0x0f]);
  }
  return out;
}

bool IsHexDigest(const std::string& value) {
  if (value.size() != 64) return false;
  for (char c : value) {
    const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!ok) return false;
  }
  return true;
}

class Sha256 {
 public:
  Sha256() {
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(
            &alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
      return;
    DWORD length = 0;
    DWORD written = 0;
    if (!BCRYPT_SUCCESS(BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH,
                                          reinterpret_cast<PUCHAR>(&length),
                                          sizeof(length), &written, 0)))
      return;
    object_.resize(length);
    if (!BCRYPT_SUCCESS(BCryptCreateHash(alg_, &hash_, object_.data(), length,
                                         nullptr, 0, 0)))
      hash_ = nullptr;
  }
  ~Sha256() {
    if (hash_) BCryptDestroyHash(hash_);
    if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
  }
  Sha256(const Sha256&) = delete;
  Sha256& operator=(const Sha256&) = delete;

  bool ok() const { return hash_ != nullptr; }
  bool Add(const void* data, size_t size) {
    if (!hash_) return false;
    if (size == 0) return true;
    return BCRYPT_SUCCESS(BCryptHashData(
        hash_, static_cast<PUCHAR>(const_cast<void*>(data)),
        static_cast<ULONG>(size), 0));
  }
  bool Add(const std::string& data) { return Add(data.data(), data.size()); }
  bool Finish(unsigned char out[32]) {
    if (!hash_) return false;
    return BCRYPT_SUCCESS(BCryptFinishHash(hash_, out, 32, 0));
  }

 private:
  BCRYPT_ALG_HANDLE alg_ = nullptr;
  BCRYPT_HASH_HANDLE hash_ = nullptr;
  std::vector<unsigned char> object_;
};

bool Sha256Of(const std::string& data, unsigned char out[32]) {
  Sha256 hash;
  return hash.ok() && hash.Add(data) && hash.Finish(out);
}

std::string Sha256Hex(const std::string& data) {
  unsigned char digest[32]{};
  if (!Sha256Of(data, digest)) return std::string();
  return Hex(digest, sizeof(digest));
}

struct Entry {
  std::string layer;
  std::string name;  // archive member path, '/'-separated
  std::string data;
  std::string sha256;
  uint32_t records = 0;
};

struct Layer {
  std::string name;
  bool present = false;
  uint32_t files = 0;
  uint64_t bytes = 0;
  uint32_t records = 0;
  std::string sha256;
};

const char* LayerForMember(const std::string& name) {
  if (name == kSettingsMember) return kSettingsLayer;
  if (name == kPhraseMember || name == kEnglishPhraseFile) return kPhraseLayer;
  if (name == kTermMember) return kTermLayer;
  if (name == kPersonalMember) return kPersonalLayer;
  if (name == kVocabularyMember) return kVocabularyLayer;
  if (name.size() > std::strlen(kLearningMemberPrefix) &&
      name.compare(0, std::strlen(kLearningMemberPrefix),
                   kLearningMemberPrefix) == 0) {
    const std::string leaf = name.substr(std::strlen(kLearningMemberPrefix));
    if (leaf.empty() || leaf == "." || leaf == "..") return nullptr;
    if (leaf.find('/') != std::string::npos ||
        leaf.find('\\') != std::string::npos || leaf.find(':') != std::string::npos)
      return nullptr;
    return kLearningLayer;
  }
  return nullptr;
}

bool KnownLayer(const std::string& name) {
  return name == kSettingsLayer || name == kPhraseLayer ||
         name == kTermLayer || name == kPersonalLayer ||
         name == kVocabularyLayer || name == kLearningLayer;
}

std::string AsciiLower(std::string value) {
  for (char& c : value)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return value;
}

bool ReservedWindowsName(const std::string& part) {
  const std::string lower = AsciiLower(part);
  const size_t dot = lower.find('.');
  const std::string base = lower.substr(0, dot);
  if (base == "con" || base == "prn" || base == "aux" || base == "nul")
    return true;
  if (base.size() == 4 && (base.compare(0, 3, "com") == 0 ||
                           base.compare(0, 3, "lpt") == 0) &&
      base[3] >= '1' && base[3] <= '9')
    return true;
  return false;
}

bool ValidMemberPath(const std::string& name) {
  if (name.empty() || name.size() > kMaxMemberPath) return false;
  if (name[0] == '/' || name.find('\\') != std::string::npos ||
      name.find(':') != std::string::npos)
    return false;
  size_t pos = 0;
  while (pos <= name.size()) {
    const size_t slash = name.find('/', pos);
    const std::string part = name.substr(
        pos, slash == std::string::npos ? std::string::npos : slash - pos);
    if (part.empty() || part == "." || part == "..") return false;
    // NTFS aliases trailing dots/spaces and device names; reject them instead
    // of silently collapsing two validated members during extraction.
    if (part.back() == '.' || part.back() == ' ' ||
        ReservedWindowsName(part))
      return false;
    if (slash == std::string::npos) break;
    pos = slash + 1;
  }
  return LayerForMember(name) != nullptr;
}

uint32_t CountRows(const std::string& body, const std::string& layer) {
  uint32_t count = 0;
  size_t pos = 0;
  while (pos <= body.size()) {
    const size_t nl = body.find('\n', pos);
    std::string line = body.substr(
        pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? body.size() + 1 : nl + 1;
    while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
      line.pop_back();
    size_t start = 0;
    while (start < line.size() && (line[start] == ' ' || line[start] == '\t'))
      ++start;
    if (start >= line.size() || line[start] == '#') continue;
    if (layer == kSettingsLayer) {
      if (line.find('=') != std::string::npos) ++count;
      continue;
    }
    const size_t first = line.find('\t');
    if (first == std::string::npos) continue;
    const size_t second = line.find('\t', first + 1);
    if (second == std::string::npos) continue;
    bool placeholder = false;
    if (layer == kTermLayer || layer == kPersonalLayer) {
      const std::string text = line.substr(0, first);
      const std::string code = line.substr(first + 1, second - first - 1);
      if (text == "AutoIME") {
        bool only_z = true;
        for (char c : code) {
          if (c == ' ' || c == '\t') continue;
          if (c != 'z') {
            only_z = false;
            break;
          }
        }
        placeholder = only_z;
      }
    }
    if (!placeholder) ++count;
  }
  return count;
}

std::string LayerDigest(const std::vector<Entry>& entries,
                        const std::string& layer) {
  std::vector<const Entry*> selected;
  for (const Entry& entry : entries)
    if (entry.layer == layer) selected.push_back(&entry);
  std::sort(selected.begin(), selected.end(),
            [](const Entry* a, const Entry* b) { return a->name < b->name; });
  Sha256 hash;
  if (!hash.ok()) return std::string();
  for (const Entry* entry : selected) {
    if (!hash.Add(entry->sha256)) return std::string();
  }
  unsigned char digest[32]{};
  if (!hash.Finish(digest)) return std::string();
  return Hex(digest, sizeof(digest));
}

bool AddFile(const std::string& layer, const std::string& member,
             const std::string& path, std::vector<Entry>* entries,
             std::string* detail) {
  std::string data;
  if (!ReadWhole(path, kMaxFileBytes, &data, detail)) return false;
  Entry entry;
  entry.layer = layer;
  entry.name = member;
  entry.sha256 = Sha256Hex(data);
  if (entry.sha256.empty()) {
    if (detail) *detail = "cannot hash " + member;
    return false;
  }
  if (member == kEnglishPhraseFile) {
    std::vector<EnglishPhrase> rows;
    if (!ParseEnglishPhrases(data, &rows)) {
      if (detail) *detail = "invalid personal English phrases";
      return false;
    }
    entry.records = static_cast<uint32_t>(rows.size());
  } else if (member == kVocabularyMember) {
    std::vector<autoime::ProgrammingVocabularyWord> rows;
    std::string error;
    if (!autoime::ParseProgrammingVocabulary(data, &rows, &error)) {
      if (detail) *detail = "invalid personal programming vocabulary: " + error;
      return false;
    }
    entry.records = static_cast<uint32_t>(rows.size());
  } else {
    entry.records = CountRows(data, layer);
  }
  entry.data = std::move(data);
  entries->push_back(std::move(entry));
  return true;
}

bool ListFiles(const std::string& dir, std::vector<std::string>* files,
               std::string* detail) {
  WIN32_FIND_DATAW fd{};
  HANDLE find = FindFirstFileW(Wide(Join(dir, "*")).c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) {
    if (detail) *detail = "cannot list learning directory";
    return false;
  }
  bool ok = true;
  do {
    const std::wstring name = fd.cFileName;
    if (name == L"." || name == L"..") continue;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      if (detail) *detail = "unexpected directory in learning store";
      ok = false;
      break;
    }
    files->push_back(Utf8(name));
  } while (FindNextFileW(find, &fd));
  FindClose(find);
  if (ok) std::sort(files->begin(), files->end());
  return ok;
}

bool GatherProfile(const ProfilePaths& paths, std::vector<Entry>* entries,
                   std::vector<Layer>* layers, std::string* detail,
                   bool allow_empty = false, bool include_learning = true) {
  if (paths.user_dir.empty()) {
    if (detail) *detail = "no user data directory";
    return false;
  }
  if (Exists(paths.settings_file) && !IsDir(paths.settings_file)) {
    if (!AddFile(kSettingsLayer, kSettingsMember, paths.settings_file, entries,
                 detail))
      return false;
  }
  struct SimpleFile {
    const char* layer;
    const char* member;
    const char* file;
  };
  const SimpleFile simple[] = {
      {kPhraseLayer, kPhraseMember, kPhraseMember},
      {kPhraseLayer, kEnglishPhraseFile, kEnglishPhraseFile},
      {kTermLayer, kTermMember, kTermMember},
      {kPersonalLayer, kPersonalMember, kPersonalMember},
      {kVocabularyLayer, kVocabularyMember, kVocabularyMember},
  };
  for (const SimpleFile& item : simple) {
    const std::string path = Join(paths.user_dir, item.file);
    if (Exists(path) && !IsDir(path) &&
        !AddFile(item.layer, item.member, path, entries, detail))
      return false;
  }
  const std::string learning_dir = Join(paths.user_dir, std::string("autoime_user.userdb"));
  if (include_learning && IsDir(learning_dir)) {
    std::vector<std::string> files;
    if (!ListFiles(learning_dir, &files, detail)) return false;
    for (const std::string& name : files) {
      if (!AddFile(kLearningLayer, std::string(kLearningMemberPrefix) + name,
                   Join(learning_dir, name), entries, detail))
        return false;
    }
  }
  if (entries->empty() && !allow_empty) {
    if (detail) *detail = "profile has no backup layers";
    return false;
  }
  if (entries->size() > kMaxFiles) {
    if (detail) *detail = "too many files";
    return false;
  }
  const char* names[] = {kSettingsLayer, kPhraseLayer, kTermLayer,
                         kPersonalLayer, kVocabularyLayer, kLearningLayer};
  for (const char* name : names) {
    Layer layer;
    layer.name = name;
    for (const Entry& entry : *entries) {
      if (entry.layer != name) continue;
      layer.present = true;
      ++layer.files;
      layer.bytes += entry.data.size();
      layer.records += entry.records;
    }
    layer.sha256 = LayerDigest(*entries, name);
    if (layer.sha256.empty()) {
      if (detail) *detail = "cannot hash layer " + layer.name;
      return false;
    }
    layers->push_back(std::move(layer));
  }
  return true;
}

void WriteU32(std::string* out, uint32_t value) {
  out->append(reinterpret_cast<const char*>(&value), sizeof(value));
}
void WriteU64(std::string* out, uint64_t value) {
  out->append(reinterpret_cast<const char*>(&value), sizeof(value));
}
bool ReadU32(const std::string& data, size_t* pos, uint32_t* value) {
  if (*pos + 4 > data.size()) return false;
  std::memcpy(value, data.data() + *pos, 4);
  *pos += 4;
  return true;
}
bool ReadU64(const std::string& data, size_t* pos, uint64_t* value) {
  if (*pos + 8 > data.size()) return false;
  std::memcpy(value, data.data() + *pos, 8);
  *pos += 8;
  return true;
}

std::string FieldValue(const std::map<std::string, std::string>& fields,
                       const std::string& key) {
  const auto it = fields.find(key);
  return it == fields.end() ? std::string() : it->second;
}

bool ParseU64(const std::string& text, uint64_t* out) {
  if (text.empty()) return false;
  uint64_t value = 0;
  for (char c : text) {
    if (c < '0' || c > '9') return false;
    value = value * 10 + static_cast<uint64_t>(c - '0');
    if (value > 0xffffffffffffULL) return false;
  }
  *out = value;
  return true;
}

bool ParseU32(const std::string& text, uint32_t* out) {
  uint64_t value = 0;
  if (!ParseU64(text, &value) || value > 0xffffffffULL) return false;
  *out = static_cast<uint32_t>(value);
  return true;
}

std::string SettingsPathFor(const ProfilePaths& paths) {
  return paths.settings_file;
}

}  // namespace

std::string DefaultProfileSnapshotPath(const std::string& user_dir) {
  return user_dir + ".pre-restore-" + CompactStamp() + ".aipb";
}

bool ProfilePathWithin(const std::string& dir, const std::string& path) {
  if (dir.empty() || path.empty()) return false;
  auto normalize = [](std::string value) {
    std::replace(value.begin(), value.end(), '/', '\\');
    return value;
  };
  std::string base = normalize(dir);
  std::string candidate = normalize(path);
  for (char& c : base)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  for (char& c : candidate)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  if (!base.empty() && base.back() != '\\') base.push_back('\\');
  return candidate.size() > base.size() &&
         candidate.compare(0, base.size(), base) == 0;
}

namespace {

std::string CanonicalPathText(std::string value) {
  if (!value.empty()) {
    const std::wstring wide = Wide(value);
    std::vector<wchar_t> buffer(32768);
    const DWORD n =
        GetFullPathNameW(wide.c_str(), 32768, buffer.data(), nullptr);
    if (n > 0 && n < 32768) value = Utf8(std::wstring(buffer.data(), n));
  }
  std::replace(value.begin(), value.end(), '/', '\\');
  for (char& c : value)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  while (!value.empty() && value.back() == '\\') value.pop_back();
  return value;
}

}  // namespace

bool ProfileStateDigest(const ProfilePaths& paths, std::string* digest,
                        std::string* detail) {
  std::vector<Entry> entries;
  std::vector<Layer> layers;
  if (!GatherProfile(paths, &entries, &layers, detail, true, false))
    return false;
  std::string stable;
  for (const Layer& layer : layers) {
    if (layer.name == kLearningLayer) continue;
    stable += layer.name + "|" + (layer.present ? "1" : "0") + "|" +
              std::to_string(layer.files) + "|" + std::to_string(layer.bytes) +
              "|" + std::to_string(layer.records) + "|" + layer.sha256 + "\n";
  }
  *digest = Sha256Hex(stable);
  return !digest->empty();
}

std::string ProfileConfirmToken(const std::string& archive_digest,
                                const std::string& user_dir,
                                const std::string& state_digest) {
  return Sha256Hex("aipb-confirm-v1\n" + archive_digest + "\n" +
                   CanonicalPathText(user_dir) + "\n" + state_digest);
}

bool WriteProfileBackup(const ProfilePaths& paths, const std::string& file,
                        ProfileSummary* summary, std::string* detail) {
  if (file.empty()) {
    if (detail) *detail = "no backup file";
    return false;
  }
  std::vector<Entry> entries;
  std::vector<Layer> layers;
  if (!GatherProfile(paths, &entries, &layers, detail)) return false;
  uint32_t format_version = kLegacyFormatVersion;
  uint64_t payload = 0;
  for (const Entry& entry : entries) {
    if (entry.name == kEnglishPhraseFile)
      format_version = kEnglishPhrasesFormatVersion;
    if (entry.name == kVocabularyMember)
      format_version = kProfileVocabularyFormatVersion;
    payload += entry.data.size();
  }
  if (payload > kMaxArchiveBytes) {
    if (detail) *detail = "profile exceeds archive limit";
    return false;
  }

  std::string manifest;
  manifest += "format=autoime-profile\n";
  manifest += "version=" + std::to_string(format_version) + "\n";
  manifest += "created=" + UtcStamp() + "\n";
  manifest += std::string("engine=") + AUTOIME_PRODUCT_VERSION + "\n";
  manifest += "schema=autoime_pinyin\n";
  manifest += "total_files=" + std::to_string(entries.size()) + "\n";
  manifest += "total_bytes=" + std::to_string(payload) + "\n";
  for (const Layer& layer : layers) {
    // v1/v2 are legacy container contracts. They must not gain an unknown
    // layer.* manifest field for a layer that does not exist there.
    if (format_version < kProfileVocabularyFormatVersion &&
        layer.name == kVocabularyLayer)
      continue;
    manifest += "layer." + layer.name + ".present=" +
                (layer.present ? "1" : "0") + "\n";
    manifest += "layer." + layer.name + ".files=" +
                std::to_string(layer.files) + "\n";
    manifest += "layer." + layer.name + ".bytes=" +
                std::to_string(layer.bytes) + "\n";
    manifest += "layer." + layer.name + ".records=" +
                std::to_string(layer.records) + "\n";
    manifest += "layer." + layer.name + ".sha256=" + layer.sha256 + "\n";
  }

  std::string archive;
  archive.reserve(64 + manifest.size() + static_cast<size_t>(payload) + 64);
  archive.append(kMagic, sizeof(kMagic));
  WriteU32(&archive, static_cast<uint32_t>(manifest.size()));
  WriteU32(&archive, static_cast<uint32_t>(entries.size()));
  WriteU64(&archive, payload);
  archive += manifest;
  for (const Entry& entry : entries) {
    WriteU32(&archive, static_cast<uint32_t>(entry.name.size()));
    archive += entry.name;
    WriteU32(&archive, 0);
    WriteU64(&archive, static_cast<uint64_t>(entry.data.size()));
    unsigned char digest[32]{};
    if (!Sha256Of(entry.data, digest)) {
      if (detail) *detail = "cannot hash member";
      return false;
    }
    archive.append(reinterpret_cast<const char*>(digest), sizeof(digest));
    archive += entry.data;
  }
  unsigned char trailer[32]{};
  Sha256 whole;
  if (!whole.ok() || !whole.Add(archive) || !whole.Finish(trailer)) {
    if (detail) *detail = "cannot hash archive";
    return false;
  }
  archive.append(reinterpret_cast<const char*>(trailer), sizeof(trailer));
  if (archive.size() > kMaxArchiveBytes) {
    if (detail) *detail = "profile exceeds the archive size limit";
    return false;
  }

  // Write a sibling staging file, read it back through the full validator, and
// only then replace the destination; a failed write or read-back leaves the
// previous output untouched.
  const std::string staging = file + ".tmp";
  if (!WriteWhole(staging, archive, detail)) return false;
  autoime::ProfileSummary check;
  std::string verify_detail;
  if (!ReadProfileBackup(staging, "", &check, &verify_detail) ||
      check.digest != Hex(trailer, sizeof(trailer))) {
    DeleteFileW(Wide(staging).c_str());
    if (detail)
      *detail = verify_detail.empty() ? "archive read-back check failed"
                                      : verify_detail;
    return false;
  }
  if (!MoveFileExW(Wide(staging).c_str(), Wide(file).c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    const DWORD error = GetLastError();
    DeleteFileW(Wide(staging).c_str());
    if (detail)
      *detail = "cannot publish the archive (" + std::to_string(error) + ")";
    return false;
  }
  if (summary) {
    summary->format = "autoime-profile";
    summary->version = format_version;
    summary->digest = Hex(trailer, sizeof(trailer));
    summary->created_at = UtcStamp();
    summary->source_engine = AUTOIME_PRODUCT_VERSION;
    summary->source_schema = "autoime_pinyin";
    summary->total_files = static_cast<uint32_t>(entries.size());
    summary->total_bytes = payload;
    summary->layers.clear();
    for (const Layer& layer : layers) {
      ProfileLayerInfo info;
      info.name = layer.name;
      info.present = layer.present;
      info.files = layer.files;
      info.bytes = layer.bytes;
      info.sha256 = layer.sha256;
      info.records = layer.records;
      summary->layers.push_back(std::move(info));
    }
  }
  return true;
}

bool ReadProfileBackup(const std::string& file, const std::string& extract_dir,
                       ProfileSummary* summary, std::string* detail) {
  std::string data;
  if (!ReadWhole(file, kMaxArchiveBytes + 64, &data, detail)) return false;
  if (data.size() < 24 + 32) {
    if (detail) *detail = "archive truncated";
    return false;
  }
  const size_t content_size = data.size() - 32;
  unsigned char expected[32]{};
  std::memcpy(expected, data.data() + content_size, 32);
  unsigned char actual[32]{};
  Sha256 whole;
  if (!whole.ok() || !whole.Add(data.data(), content_size) ||
      !whole.Finish(actual) || std::memcmp(expected, actual, 32) != 0) {
    if (detail) *detail = "archive integrity check failed";
    return false;
  }
  if (std::memcmp(data.data(), kMagic, sizeof(kMagic)) != 0) {
    if (detail) *detail = "unknown archive format";
    return false;
  }
  size_t pos = 8;
  uint32_t manifest_len = 0;
  uint32_t entry_count = 0;
  uint64_t payload_bytes = 0;
  if (!ReadU32(data, &pos, &manifest_len) || !ReadU32(data, &pos, &entry_count) ||
      !ReadU64(data, &pos, &payload_bytes)) {
    if (detail) *detail = "archive header truncated";
    return false;
  }
  if (manifest_len == 0 || manifest_len > 1u << 20 || entry_count > kMaxFiles ||
      payload_bytes > kMaxArchiveBytes || pos + manifest_len > content_size) {
    if (detail) *detail = "archive header out of range";
    return false;
  }
  const std::string manifest = data.substr(pos, manifest_len);
  pos += manifest_len;

  std::map<std::string, std::string> fields;
  size_t line_pos = 0;
  while (line_pos <= manifest.size()) {
    const size_t nl = manifest.find('\n', line_pos);
    std::string line = manifest.substr(
        line_pos, nl == std::string::npos ? std::string::npos : nl - line_pos);
    line_pos = nl == std::string::npos ? manifest.size() + 1 : nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
      if (detail) *detail = "malformed manifest";
      return false;
    }
    const std::string key = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);
    if (key.empty() || fields.count(key)) {
      if (detail) *detail = "duplicate manifest key";
      return false;
    }
    fields[key] = value;
  }
  if (FieldValue(fields, "format") != "autoime-profile") {
    if (detail) *detail = "unknown profile format";
    return false;
  }
  uint32_t version = 0;
  if (!ParseU32(FieldValue(fields, "version"), &version) ||
      (version != kLegacyFormatVersion &&
       version != kEnglishPhrasesFormatVersion &&
       version != kProfileVocabularyFormatVersion)) {
    if (detail) *detail = "unsupported profile format version";
    return false;
  }
  uint64_t total_files = 0;
  uint64_t total_bytes = 0;
  if (!ParseU64(FieldValue(fields, "total_files"), &total_files) ||
      !ParseU64(FieldValue(fields, "total_bytes"), &total_bytes) ||
      total_files > kMaxFiles || total_bytes > kMaxArchiveBytes ||
      total_bytes != payload_bytes) {
    if (detail) *detail = "archive totals are invalid";
    return false;
  }
  const std::string created = FieldValue(fields, "created");
  if (created.empty() || created.size() > 40) {
    if (detail) *detail = "archive timestamp is invalid";
    return false;
  }

  struct LayerState {
    bool present = false;
    uint32_t files = 0;
    uint64_t bytes = 0;
    uint32_t records = 0;
    std::string sha256;
  };
  std::map<std::string, LayerState> layer_state;
  const char* layer_names[] = {kSettingsLayer, kPhraseLayer, kTermLayer,
                               kPersonalLayer, kVocabularyLayer,
                               kLearningLayer};
  for (const char* name : layer_names) {
    LayerState state;
    const std::string prefix = std::string("layer.") + name + ".";
    // v1/v2 archives predate the programming vocabulary layer and therefore
    // carry no metadata block for it. Treat it as absent with the digest of an
    // empty layer; v3 archives must provide the normal block.
    if (std::strcmp(name, kVocabularyLayer) == 0 && version < 3 &&
        fields.find(prefix + "present") == fields.end()) {
      state.present = false;
      state.sha256 = Sha256Hex(std::string());
      layer_state[name] = state;
      continue;
    }
    uint32_t present = 0;
    uint64_t files = 0, bytes = 0;
    uint32_t records = 0;
    if (!ParseU32(FieldValue(fields, prefix + "present"), &present) ||
        present > 1 || !ParseU64(FieldValue(fields, prefix + "files"), &files) ||
        !ParseU64(FieldValue(fields, prefix + "bytes"), &bytes) ||
        !ParseU32(FieldValue(fields, prefix + "records"), &records)) {
      if (detail) *detail = "layer metadata is invalid";
      return false;
    }
    state.present = present != 0;
    state.files = static_cast<uint32_t>(files);
    state.bytes = bytes;
    state.records = records;
    state.sha256 = FieldValue(fields, prefix + "sha256");
    if (!IsHexDigest(state.sha256) || files > kMaxFiles || bytes > kMaxArchiveBytes)
      {
        if (detail) *detail = "layer digest is invalid";
        return false;
      }
    if (!state.present && (files != 0 || bytes != 0 || records != 0)) {
      if (detail) *detail = "absent layer carries data";
      return false;
    }
    layer_state[name] = state;
  }
  for (const auto& item : fields) {
    const std::string& key = item.first;
    if (key == "format" || key == "version" || key == "created" ||
        key == "engine" || key == "schema" || key == "total_files" ||
        key == "total_bytes")
      continue;
    bool known = false;
    for (const char* name : layer_names) {
      const std::string prefix = std::string("layer.") + name + ".";
      if (key.compare(0, prefix.size(), prefix) == 0) {
        const std::string field = key.substr(prefix.size());
        known = field == "present" || field == "files" || field == "bytes" ||
                field == "records" || field == "sha256";
        break;
      }
    }
    if (!known) {
      if (detail) *detail = "unknown manifest field";
      return false;
    }
  }

  std::vector<Entry> entries;
  std::set<std::string> names;
  uint64_t payload_seen = 0;
  for (uint32_t i = 0; i < entry_count; ++i) {
    uint32_t name_len = 0;
    if (!ReadU32(data, &pos, &name_len) || name_len == 0 ||
        name_len > kMaxMemberPath || pos + name_len > content_size) {
      if (detail) *detail = "member name is invalid";
      return false;
    }
    const std::string name = data.substr(pos, name_len);
    pos += name_len;
    uint32_t flags = 0;
    uint64_t size = 0;
    if (!ReadU32(data, &pos, &flags) || flags != 0 || !ReadU64(data, &pos, &size) ||
        size > kMaxFileBytes || pos + 32 > content_size) {
      if (detail) *detail = "member header is invalid";
      return false;
    }
    if (!ValidMemberPath(name) || !names.insert(AsciiLower(name)).second ||
        (name == kEnglishPhraseFile && version == kLegacyFormatVersion) ||
        (name == kVocabularyMember &&
         version != kProfileVocabularyFormatVersion)) {
      if (detail) *detail = "member path is not allowed";
      return false;
    }
    unsigned char file_digest[32]{};
    std::memcpy(file_digest, data.data() + pos, 32);
    pos += 32;
    if (pos + size > content_size) {
      if (detail) *detail = "member data is truncated";
      return false;
    }
    const std::string payload = data.substr(pos, static_cast<size_t>(size));
    pos += static_cast<size_t>(size);
    if (Sha256Hex(payload) != Hex(file_digest, 32)) {
      if (detail) *detail = "member digest mismatch";
      return false;
    }
    payload_seen += size;
    Entry entry;
    entry.layer = LayerForMember(name);
    entry.name = name;
    entry.data = payload;
    entry.sha256 = Hex(file_digest, 32);
    if (name == kEnglishPhraseFile) {
      std::vector<EnglishPhrase> rows;
      if (!ParseEnglishPhrases(payload, &rows)) {
        if (detail) *detail = "invalid personal English phrases";
        return false;
      }
      entry.records = static_cast<uint32_t>(rows.size());
    } else if (name == kVocabularyMember) {
      std::vector<autoime::ProgrammingVocabularyWord> rows;
      std::string error;
      if (!autoime::ParseProgrammingVocabulary(payload, &rows, &error)) {
        if (detail)
          *detail = "invalid personal programming vocabulary: " + error;
        return false;
      }
      entry.records = static_cast<uint32_t>(rows.size());
    } else {
      entry.records = CountRows(payload, entry.layer);
    }
    entries.push_back(std::move(entry));
  }
  if (pos != content_size || payload_seen != payload_bytes ||
      entries.size() != total_files) {
    if (detail) *detail = "archive totals do not match members";
    return false;
  }
  for (const char* name : layer_names) {
    uint32_t files = 0;
    uint64_t bytes = 0;
    uint32_t records = 0;
    for (const Entry& entry : entries) {
      if (entry.layer != name) continue;
      ++files;
      bytes += entry.data.size();
      records += entry.records;
    }
    const LayerState& state = layer_state[name];
    if (state.files != files || state.bytes != bytes || state.records != records ||
        (files > 0) != state.present ||
        state.sha256 != LayerDigest(entries, name)) {
      if (detail) *detail = "layer metadata does not match members";
      return false;
    }
  }

  if (!extract_dir.empty()) {
    if (!EnsureDir(extract_dir)) {
      if (detail)
        *detail = "cannot create staging directory " + extract_dir + " (" +
                  std::to_string(GetLastError()) + ")";
      return false;
    }
    for (const Entry& entry : entries) {
      std::string target = extract_dir;
      size_t start = 0;
      while (start <= entry.name.size()) {
        const size_t slash = entry.name.find('/', start);
        const std::string part = entry.name.substr(
            start, slash == std::string::npos ? std::string::npos : slash - start);
        start = slash == std::string::npos ? entry.name.size() + 1 : slash + 1;
        target = Join(target, part);
        if (slash != std::string::npos && !EnsureDir(target)) {
          if (detail) *detail = "cannot create staging layer";
          return false;
        }
      }
      if (!WriteWhole(target, entry.data, detail)) return false;
    }
  }

  if (summary) {
    summary->format = "autoime-profile";
    summary->version = version;
    summary->digest = Hex(expected, 32);
    summary->created_at = created;
    summary->source_engine = FieldValue(fields, "engine");
    summary->source_schema = FieldValue(fields, "schema");
    summary->total_files = static_cast<uint32_t>(total_files);
    summary->total_bytes = total_bytes;
    summary->layers.clear();
    for (const char* name : layer_names) {
      const LayerState& state = layer_state[name];
      ProfileLayerInfo info;
      info.name = name;
      info.present = state.present;
      info.files = state.files;
      info.bytes = state.bytes;
      info.records = state.records;
      info.sha256 = state.sha256;
      summary->layers.push_back(std::move(info));
    }
  }
  return true;
}

bool ProfileHasData(const ProfilePaths& paths) {
  if (!paths.user_dir.empty() && IsDir(paths.user_dir)) {
    if (Exists(Join(paths.user_dir, kPhraseMember)) ||
        Exists(Join(paths.user_dir, kEnglishPhraseFile)) ||
        Exists(Join(paths.user_dir, kTermMember)) ||
        Exists(Join(paths.user_dir, kPersonalMember)) ||
        Exists(Join(paths.user_dir, kVocabularyMember)) ||
        IsDir(Join(paths.user_dir, "autoime_user.userdb")))
      return true;
  }
  return !paths.settings_file.empty() && Exists(paths.settings_file);
}

bool SnapshotProfileBeforeRestore(const ProfilePaths& paths,
                                  const std::string& file,
                                  ProfileSummary* summary, std::string* detail) {
  if (!ProfileHasData(paths)) {
    if (summary) *summary = ProfileSummary();
    return true;
  }
  return WriteProfileBackup(paths, file, summary, detail);
}

namespace {

std::string NormalizePath(std::string path) {
  std::replace(path.begin(), path.end(), '/', '\\');
  return path;
}

bool SameFilePath(const std::string& a, const std::string& b) {
  return _stricmp(NormalizePath(a).c_str(), NormalizePath(b).c_str()) == 0;
}

std::string JournalPath(const std::string& user_dir) {
  return user_dir + kJournalSuffix;
}
std::string OldSettingsPath(const std::string& user_dir) {
  return user_dir + kOldSettingsSuffix;
}
std::string NewSettingsPath(const std::string& user_dir) {
  return user_dir + kNewSettingsSuffix;
}

struct Journal {
  std::string state;
  std::string target;
  std::string staging;
  std::string old;
  std::string snapshot;
  bool settings_existed = false;
};

bool WriteJournal(const std::string& user_dir, const Journal& journal,
                  std::string* detail) {
  std::string body;
  body += "state=" + journal.state + "\n";
  body += "target=" + journal.target + "\n";
  body += "staging=" + journal.staging + "\n";
  body += "old=" + journal.old + "\n";
  body += "snapshot=" + journal.snapshot + "\n";
  body += std::string("settings_existed=") +
          (journal.settings_existed ? "1" : "0") + "\n";
  return WriteWhole(JournalPath(user_dir), body, detail);
}

bool ReadJournal(const std::string& user_dir, Journal* journal,
                 std::string* detail) {
  std::string body;
  if (!ReadWhole(JournalPath(user_dir), 64 * 1024, &body, detail)) return false;
  size_t pos = 0;
  while (pos <= body.size()) {
    const size_t nl = body.find('\n', pos);
    std::string line = body.substr(
        pos, nl == std::string::npos ? std::string::npos : nl - pos);
    pos = nl == std::string::npos ? body.size() + 1 : nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);
    if (key == "state") journal->state = value;
    else if (key == "target") journal->target = value;
    else if (key == "staging") journal->staging = value;
    else if (key == "old") journal->old = value;
    else if (key == "snapshot") journal->snapshot = value;
    else if (key == "settings_existed") journal->settings_existed = value == "1";
  }
  if (journal->state.empty() || journal->target.empty() ||
      journal->staging.empty() || journal->old.empty()) {
    if (detail) *detail = "restore journal is incomplete";
    return false;
  }
  // The journal is a local file; never let a hand-edited one move/delete an
  // arbitrary directory. Only the three derived siblings are accepted.
  const std::string expected_staging_prefix =
      CanonicalPathText(user_dir + ".restore-staging-");
  const std::string staging = CanonicalPathText(journal->staging);
  if (CanonicalPathText(journal->target) != CanonicalPathText(user_dir) ||
      CanonicalPathText(journal->old) !=
          CanonicalPathText(user_dir + ".restore-old") ||
      staging.compare(0, expected_staging_prefix.size(),
                      expected_staging_prefix) != 0) {
    if (detail) *detail = "restore journal paths are not derived from the profile";
    return false;
  }
  return true;
}

void DeleteJournalFiles(const std::string& user_dir) {
  DeleteFileW(Wide(JournalPath(user_dir)).c_str());
  DeleteFileW(Wide(OldSettingsPath(user_dir)).c_str());
  DeleteFileW(Wide(NewSettingsPath(user_dir)).c_str());
}

// PLAN-029: the learning permission is a target-local decision. Read it from
// the original target bytes (kept in the restore journal's sibling copy), not
// from the incoming settings layer. A missing original settings file means the
// default: learning is off.
bool OriginalLearningPermission(const std::string& user_dir, bool* enabled,
                                std::string* detail) {
  *enabled = false;
  const std::string old = OldSettingsPath(user_dir);
  if (!Exists(old)) return true;
  UserSettings previous;
  std::string error;
  if (!LoadUserSettings(old, &previous, &error)) {
    if (detail)
      *detail = "previous settings are invalid: " + error;
    return false;
  }
  *enabled = previous.programming_vocabulary_learning;
  return true;
}

// The restored settings were extracted as <target>\settings.ini; publish them
// to the real settings path (which may be outside the profile itself). Other
// restored preferences are preserved, while the target's pre-restore learning
// permission is applied in both normal publish and interrupted recovery.
bool PublishSettingsFromTarget(const std::string& user_dir,
                               const ProfilePaths& paths, std::string* detail) {
  if (paths.settings_file.empty()) return true;
  const std::string extracted = Join(user_dir, kSettingsMember);
  const std::string preserved = NewSettingsPath(user_dir);
  // Before commit the extracted copy may already have been removed by an
  // earlier publish. Keep a sibling snapshot so post-publish crash recovery is
  // idempotent and does not rebuild settings from defaults (PLAN-029).
  const std::string restored = Exists(preserved) ? preserved : extracted;
  bool learning_enabled = false;
  if (!OriginalLearningPermission(user_dir, &learning_enabled, detail))
    return false;
  const bool restored_present = Exists(restored);
  UserSettings restored_settings;
  if (restored_present) {
    std::string error;
    if (!LoadUserSettings(restored, &restored_settings, &error)) {
      if (detail) *detail = "cannot read restored settings: " + error;
      return false;
    }
  }
  // A missing settings layer means documented defaults. With a locally
  // disabled permission and no restored file there is nothing to publish.
  if (!restored_present && !learning_enabled) {
    DeleteFileW(Wide(paths.settings_file).c_str());
    return true;
  }
  restored_settings.programming_vocabulary_learning = learning_enabled;
  std::string error;
  if (!SaveUserSettings(paths.settings_file, &restored_settings, &error)) {
    if (detail)
      *detail = error.empty() ? "cannot publish restored settings" : error;
    return false;
  }
  if (Exists(extracted) && !SameFilePath(extracted, paths.settings_file))
    DeleteFileW(Wide(extracted).c_str());
  return true;
}

bool RestoreSettingsFromBackup(const std::string& user_dir,
                               const ProfilePaths& paths, bool existed,
                               std::string* detail) {
  const std::string backup = OldSettingsPath(user_dir);
  if (!existed) {
    DeleteFileW(Wide(paths.settings_file).c_str());
    return true;
  }
  std::string bytes;
  if (!ReadWhole(backup, 1u << 20, &bytes, detail)) {
    if (detail) *detail = "cannot read previous settings";
    return false;
  }
  return WriteWhole(paths.settings_file, bytes, detail);
}

bool MoveDir(const std::string& from, const std::string& to) {
  return MoveFileExW(Wide(from).c_str(), Wide(to).c_str(), 0) != 0;
}

bool WaitForRestoreFixture(const wchar_t* variable) {
  wchar_t event[128] = {};
  const DWORD length = GetEnvironmentVariableW(variable, event, ARRAYSIZE(event));
  if (length == 0) return true;
  if (length >= ARRAYSIZE(event)) return false;
  const std::wstring prefix(event, length);
  HANDLE entered = OpenEventW(EVENT_MODIFY_STATE, FALSE,
                              (prefix + L"-entered").c_str());
  HANDLE resume = OpenEventW(SYNCHRONIZE, FALSE, (prefix + L"-resume").c_str());
  const bool resumed = entered && resume && SetEvent(entered) &&
                       WaitForSingleObject(resume, 8000) == WAIT_OBJECT_0;
  if (entered) CloseHandle(entered);
  if (resume) CloseHandle(resume);
  return resumed;
}

bool PublishLocked(const std::string& user_dir, const std::string& staging_dir,
                   const ProfilePaths& paths, const std::string& snapshot_file,
                   bool* rolled_back, std::string* detail) {
  *rolled_back = false;
  const std::string old_dir = user_dir + ".restore-old";
  if (Exists(old_dir) || IsDir(old_dir)) {
    if (detail) *detail = "a previous restore left an old profile";
    return false;
  }
  std::string old_settings;
  const bool settings_existed =
      !paths.settings_file.empty() && Exists(paths.settings_file);
  if (settings_existed &&
      !ReadWhole(paths.settings_file, 1u << 20, &old_settings, detail)) {
    if (detail) *detail = "cannot read previous settings";
    return false;
  }
  if (settings_existed) {
    std::string validation_error;
    UserSettings previous;
    if (!LoadUserSettings(paths.settings_file, &previous, &validation_error)) {
      if (detail)
        *detail = "previous settings are invalid: " + validation_error;
      return false;
    }
  }
  if (settings_existed &&
      !WriteWhole(OldSettingsPath(user_dir), old_settings, detail))
    return false;
  if (!settings_existed) DeleteFileW(Wide(OldSettingsPath(user_dir)).c_str());
  const std::string extracted_settings = Join(staging_dir, kSettingsMember);
  if (Exists(extracted_settings)) {
    std::string restored_bytes;
    if (!ReadWhole(extracted_settings, 1u << 20, &restored_bytes, detail) ||
        !WriteWhole(NewSettingsPath(user_dir), restored_bytes, detail))
      return false;
  } else {
    DeleteFileW(Wide(NewSettingsPath(user_dir)).c_str());
  }

  Journal journal;
  journal.state = "prepared";
  journal.target = user_dir;
  journal.staging = staging_dir;
  journal.old = old_dir;
  journal.snapshot = snapshot_file;
  journal.settings_existed = settings_existed;
  if (!WriteJournal(user_dir, journal, detail)) {
    DeleteJournalFiles(user_dir);
    return false;
  }

  const bool target_exists = IsDir(user_dir);
  if (target_exists) {
    if (!MoveDir(user_dir, old_dir)) {
      if (detail) *detail = "cannot move the old profile aside";
      DeleteJournalFiles(user_dir);
      return false;
    }
  }
  journal.state = "old_moved";
  if (!WriteJournal(user_dir, journal, detail)) {
    if (target_exists) MoveDir(old_dir, user_dir);
    DeleteJournalFiles(user_dir);
    return false;
  }
  // Test seams (PLAN-005 T-04): a publish failure or an abrupt exit between
  // the directory swaps must leave a journal the next run settles.
  wchar_t seam[8] = {};
  const bool fail_publish =
      GetEnvironmentVariableW(L"AUTOIME_PROFILE_TEST_FAIL_PUBLISH", seam, 8) == 1 &&
      seam[0] == L'1';
  const bool crash_publish =
      GetEnvironmentVariableW(L"AUTOIME_PROFILE_TEST_CRASH_PUBLISH", seam, 8) == 1 &&
      seam[0] == L'1';
  if (crash_publish) ExitProcess(0);
  if (!WaitForRestoreFixture(L"AUTOIME_PROFILE_TEST_SWAP_EVENT") || fail_publish) {
    if (target_exists) MoveDir(old_dir, user_dir);
    RestoreSettingsFromBackup(user_dir, paths, settings_existed, nullptr);
    DeleteJournalFiles(user_dir);
    *rolled_back = true;
    if (detail) *detail = "injected publish failure";
    return false;
  }
  if (!MoveDir(staging_dir, user_dir)) {
    if (target_exists) MoveDir(old_dir, user_dir);
    RestoreSettingsFromBackup(user_dir, paths, settings_existed, nullptr);
    DeleteJournalFiles(user_dir);
    *rolled_back = true;
    if (detail) *detail = "cannot publish the restored profile";
    return false;
  }
  // A crash exactly here (before the state is recorded) must still keep the
// complete new target on recovery, not roll it back or restore old settings.
  if (GetEnvironmentVariableW(L"AUTOIME_PROFILE_TEST_CRASH_AFTER_SWAP", seam, 8) ==
          1 &&
      seam[0] == L'1')
    ExitProcess(0);
  journal.state = "published";
  WriteJournal(user_dir, journal, nullptr);

  // Settings live outside the profile directory. The restored copy was
  // extracted as <target>\settings.ini and is published only after the swap.
  if (!PublishSettingsFromTarget(user_dir, paths, detail)) {
    *rolled_back = RollbackProfileRestore(user_dir, paths, nullptr);
    return false;
  }
  if (!WaitForRestoreFixture(L"AUTOIME_PROFILE_TEST_PUBLISHED_EVENT")) {
    *rolled_back = RollbackProfileRestore(user_dir, paths, nullptr);
    if (detail) *detail = "fixture did not release published profile";
    return false;
  }
  (void)SettingsPathFor(paths);
  return true;
}

}  // namespace

bool ProfileRestorePending(const std::string& user_dir) {
  const std::wstring journal = Wide(JournalPath(user_dir));
  if (GetFileAttributesW(journal.c_str()) != INVALID_FILE_ATTRIBUTES)
    return true;
  const DWORD error = GetLastError();
  return error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND;
}

bool RecoverProfileJournal(const std::string& user_dir,
                           const ProfilePaths& paths, std::string* detail) {
  if (!Exists(JournalPath(user_dir))) return true;
  Journal journal;
  if (!ReadJournal(user_dir, &journal, detail)) return false;
  const bool have_old = IsDir(journal.old);
  const bool have_target = IsDir(user_dir);
  // `old_moved` with a target present means the staging directory was already
  // renamed (the crash landed between the rename and the `published` write).
  // That target is the new profile and must be kept, not mistaken for the old
  // one; the old settings must not be written back over it.
  const bool target_is_new =
      have_target && (journal.state == "old_moved" ||
                      journal.state == "published" ||
                      journal.state == "committed");
  const bool rollback_state =
      journal.state == "rolling_back" || journal.state == "rollback_moved" ||
      journal.state == "rolled_back";
  if (rollback_state) {
    // A rollback was interrupted. The target may be the failed new profile
    // (crash before the moves), already the old profile (crash after the move
    // but before `rolled_back`), or missing (crash mid-swap). Never delete
    // the old tree here: it is the profile we must keep.
    bool restored_old = false;
    if (!have_target && have_old) {
      if (!MoveDir(journal.old, user_dir)) {
        if (detail) *detail = "cannot restore the old profile";
        return false;
      }
      restored_old = true;
    } else if (have_target && have_old) {
      if (!RemoveTree(user_dir) || !MoveDir(journal.old, user_dir)) {
        if (detail) *detail = "cannot remove the failed profile";
        return false;
      }
      restored_old = true;
    } else if (have_target && !have_old) {
      // The target is already the old profile only when the move completed
      // before the crash; with `rolling_back` it may still be the failed new
      // one (its old tree vanished). Do not mix old settings into a new tree.
      restored_old = journal.state == "rolled_back" ||
                     journal.state == "rollback_moved";
    }
    if (!journal.staging.empty()) RemoveTree(journal.staging);
    if (!IsDir(user_dir)) {
      if (detail) *detail = "rollback left no profile";
      return false;
    }
    if (restored_old) {
      if (journal.settings_existed) {
        std::string bytes;
        const std::string backup = OldSettingsPath(user_dir);
        if (Exists(backup) && ReadWhole(backup, 1u << 20, &bytes, nullptr) &&
            !paths.settings_file.empty()) {
          if (!WriteWhole(paths.settings_file, bytes, detail)) return false;
        }
      } else {
        DeleteFileW(Wide(paths.settings_file).c_str());
      }
    }
    DeleteJournalFiles(user_dir);
    return true;
  }
  if (!have_target && have_old) {
    if (!MoveDir(journal.old, user_dir)) {
      if (detail) *detail = "cannot restore the old profile";
      return false;
    }
  } else if (have_target && have_old) {
    RemoveTree(journal.old);
  }
  if (!journal.staging.empty()) RemoveTree(journal.staging);
  if (target_is_new) {
    if (!PublishSettingsFromTarget(user_dir, paths, detail)) return false;
  } else if (!have_target && journal.settings_existed) {
    // The old directory was restored; put its settings back too.
    std::string bytes;
    const std::string backup = OldSettingsPath(user_dir);
    if (Exists(backup) && ReadWhole(backup, 1u << 20, &bytes, nullptr) &&
        !paths.settings_file.empty()) {
      WriteWhole(paths.settings_file, bytes, nullptr);
    }
  }
  DeleteJournalFiles(user_dir);
  return true;
}

bool PublishProfileRestore(const std::string& user_dir,
                           const std::string& staging_dir,
                           const ProfilePaths& paths,
                           const std::string& snapshot_file,
                           bool* rolled_back, std::string* detail) {
  if (rolled_back) *rolled_back = false;
  if (!RecoverProfileJournal(user_dir, paths, detail)) return false;
  return PublishLocked(user_dir, staging_dir, paths, snapshot_file, rolled_back,
                       detail);
}

bool CommitProfileRestore(const std::string& user_dir, std::string* detail) {
  const std::string journal_path = JournalPath(user_dir);
  if (!Exists(journal_path)) return true;
  Journal journal;
  if (!ReadJournal(user_dir, &journal, detail)) return false;
  if (journal.state != "published" && journal.state != "committed") {
    if (detail) *detail = "restore journal is not published";
    return false;
  }
  if (IsDir(journal.old)) RemoveTree(journal.old);
  if (!journal.staging.empty()) RemoveTree(journal.staging);
  DeleteJournalFiles(user_dir);
  return true;
}

bool RollbackProfileRestore(const std::string& user_dir,
                            const ProfilePaths& paths, std::string* detail) {
  const std::string journal_path = JournalPath(user_dir);
  if (!Exists(journal_path)) {
    if (detail) *detail = "no restore journal to roll back";
    return false;
  }
  Journal journal;
  if (!ReadJournal(user_dir, &journal, detail)) return false;
  journal.state = "rolling_back";
  if (!WriteJournal(user_dir, journal, detail)) return false;
  wchar_t seam[8] = {};
  if (GetEnvironmentVariableW(L"AUTOIME_PROFILE_TEST_CRASH_ROLLBACK", seam, 8) ==
          1 &&
      seam[0] == L'1')
    ExitProcess(0);
  bool ok = true;
  if (IsDir(user_dir)) {
    if (!RemoveTree(user_dir)) ok = false;
  }
  if (IsDir(journal.old)) {
    if (!MoveDir(journal.old, user_dir)) ok = false;
  }
  if (ok) {
    journal.state = "rollback_moved";
    WriteJournal(user_dir, journal, nullptr);
    wchar_t move_seam[8] = {};
    if (GetEnvironmentVariableW(
            L"AUTOIME_PROFILE_TEST_CRASH_ROLLBACK_AFTER_MOVE", move_seam, 8) ==
            1 &&
        move_seam[0] == L'1')
      ExitProcess(0);
  }
  if (!RestoreSettingsFromBackup(user_dir, paths, journal.settings_existed,
                                 detail))
    ok = false;
  if (!journal.staging.empty()) RemoveTree(journal.staging);
  // Keep the journal and the old-settings copy when any step failed, so the
  // next operation can settle it; deleting them would strand the old profile
  // at <target>.restore-old with no recovery path.
  if (ok) {
    journal.state = "rolled_back";
    // If this write fails the journal still says rolling_back; recovery
    // finishes the same state, so the data result is unchanged.
    WriteJournal(user_dir, journal, nullptr);
    DeleteJournalFiles(user_dir);
  }
  if (!ok && detail && detail->empty()) *detail = "rollback incomplete";
  return ok;
}

bool ReadRestoredSettings(const std::string& staging_dir, bool* present,
                          std::string* bytes, std::string* detail) {
  const std::string path = Join(staging_dir, kSettingsMember);
  if (!Exists(path)) {
    if (present) *present = false;
    if (bytes) bytes->clear();
    return true;
  }
  if (present) *present = true;
  return ReadWhole(path, 1u << 20, bytes, detail);
}

namespace {

std::vector<std::string> Split(const std::string& text, char separator) {
  std::vector<std::string> out;
  size_t pos = 0;
  while (pos <= text.size()) {
    const size_t next = text.find(separator, pos);
    out.push_back(text.substr(
        pos, next == std::string::npos ? std::string::npos : next - pos));
    if (next == std::string::npos) break;
    pos = next + 1;
  }
  return out;
}

bool PlaceholderRow(const std::string& text, const std::string& code) {
  if (text != "AutoIME") return false;
  for (char c : code) {
    if (c == ' ' || c == '\t') continue;
    if (c != 'z') return false;
  }
  return true;
}

}  // namespace

bool CollectProfileProbes(const std::string& user_dir,
                          std::vector<ProfileProbe>* out, std::string* detail) {
  out->clear();
  struct Source {
    const char* file;
    ProfileProbe::Kind kind;
    uint32_t limit;
  };
  const Source sources[] = {
      {kPhraseMember, ProfileProbe::kPhrase, 8},
      {kTermMember, ProfileProbe::kTerm, 8},
      {kPersonalMember, ProfileProbe::kPersonal, 8},
  };
  for (const Source& source : sources) {
    const std::string path = Join(user_dir, source.file);
    if (!Exists(path)) continue;
    std::string body;
    if (!ReadWhole(path, kMaxFileBytes, &body, detail)) return false;
    uint32_t added = 0;
    size_t pos = 0;
    while (pos <= body.size() && added < source.limit) {
      const size_t nl = body.find('\n', pos);
      std::string line = body.substr(
          pos, nl == std::string::npos ? std::string::npos : nl - pos);
      pos = nl == std::string::npos ? body.size() + 1 : nl + 1;
      while (!line.empty() && line.back() == '\r') line.pop_back();
      if (line.empty() || line[0] == '#') continue;
      const std::vector<std::string> fields = Split(line, '\t');
      if (fields.size() < 3) continue;
      if (PlaceholderRow(fields[0], fields[1])) continue;
      ProfileProbe probe;
      probe.kind = source.kind;
      probe.text = fields[0];
      probe.code = fields[1];
      if (source.kind == ProfileProbe::kPersonal) {
        // The personal table stores space-separated syllables; the recall
        // probe wants the same spelling without spaces.
        std::string compact;
        for (char c : probe.code)
          if (c != ' ') compact.push_back(c);
        probe.code = compact;
      }
      out->push_back(std::move(probe));
      ++added;
    }
  }
  return true;
}

}  // namespace autoime
