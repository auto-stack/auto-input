// AutoInput per-user input preferences - implementation (PLAN-004).
#include "user_settings.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace autoime {
namespace {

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

std::string Env(const char* name) {
  wchar_t buffer[32768];
  const DWORD n = GetEnvironmentVariableW(Wide(name).c_str(), buffer,
                                          static_cast<DWORD>(32768));
  if (n == 0 || n >= 32768) return std::string();
  return Utf8(std::wstring(buffer, n));
}

std::string Join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (!b.empty() && (b[0] == '\\' || b[0] == '/')) return b;
  if (a.back() == '\\' || a.back() == '/') return a + b;
  return a + "\\" + b;
}

bool ReadAll(const std::string& path, std::string* out) {
  HANDLE h = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  out->clear();
  char buffer[4096];
  DWORD n = 0;
  bool failed = false;
  for (;;) {
    if (!ReadFile(h, buffer, sizeof(buffer), &n, nullptr)) {
      failed = true;  // a read error is not the end of the file (P004-F8)
      break;
    }
    if (n == 0) break;  // end of file: ReadFile reports TRUE and no bytes
    out->append(buffer, n);
  }
  // CloseHandle may reset the thread's last error; hand the read error back.
  const DWORD error = failed ? GetLastError() : ERROR_SUCCESS;
  CloseHandle(h);
  if (failed) {
    SetLastError(error);
    return false;
  }
  return true;
}

bool WriteAllAtomic(const std::string& path, const std::string& data) {
  const std::string tmp = path + ".tmp";
  HANDLE h = CreateFileW(Wide(tmp).c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  bool wrote = true;
  size_t off = 0;
  while (off < data.size()) {
    const DWORD chunk = static_cast<DWORD>(
        data.size() - off > 65536 ? 65536 : data.size() - off);
    DWORD n = 0;
    if (!WriteFile(h, data.data() + off, chunk, &n, nullptr) || n == 0) {
      wrote = false;
      break;
    }
    off += n;
  }
  if (wrote) FlushFileBuffers(h);
  CloseHandle(h);
  if (!wrote) {
    DeleteFileW(Wide(tmp).c_str());
    return false;
  }
  if (MoveFileExW(Wide(tmp).c_str(), Wide(path).c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    return true;
  // P004-F8: a failed replace must not leave settings.ini.tmp behind (a later
  // reader would see a stale partial file next to the untouched real one).
  const DWORD error = GetLastError();
  DeleteFileW(Wide(tmp).c_str());
  SetLastError(error);
  return false;
}

std::string Trim(const std::string& s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
    ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' ||
                   s[b - 1] == '\n'))
    --b;
  return s.substr(a, b - a);
}

// A value is a boolean switch; anything else keeps the default.
bool ParseSwitch(const std::string& raw, bool* out) {
  const std::string v = Trim(raw);
  if (v == "1" || v == "true" || v == "on" || v == "yes") {
    *out = true;
    return true;
  }
  if (v == "0" || v == "false" || v == "off" || v == "no") {
    *out = false;
    return true;
  }
  return false;
}

}  // namespace

std::string DefaultSettingsPath() {
  const std::string env = Env("AUTOIME_SETTINGS_FILE");
  if (!env.empty()) return env;
  return Join(Env("LOCALAPPDATA"), "AutoIME\\settings.ini");
}

bool LoadUserSettings(const std::string& path, UserSettings* out,
                      std::string* error) {
  if (!out) return false;
  UserSettings s;  // defaults keep every key the file does not mention
  std::string body;
  if (!ReadAll(path, &body)) {
    const DWORD err = GetLastError();
    if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
      *out = s;  // new profile: documented defaults
      return true;
    }
    if (error) *error = "settings file unreadable";
    return false;
  }
  if (body.size() >= 3 && static_cast<unsigned char>(body[0]) == 0xEF &&
      static_cast<unsigned char>(body[1]) == 0xBB &&
      static_cast<unsigned char>(body[2]) == 0xBF)
    body.erase(0, 3);
  // A file without the line is an older profile of the current format.
  // A file without the line is an older profile of the current format.
  uint32_t file_version = kSettingsFileVersion;
  bool version_seen = false;
  size_t pos = 0;
  while (pos <= body.size()) {
    const size_t nl = body.find('\n', pos);
    const std::string line =
        Trim(body.substr(pos, nl == std::string::npos ? std::string::npos
                                                     : nl - pos));
    pos = nl == std::string::npos ? body.size() + 1 : nl + 1;
    if (line.empty() || line[0] == '#' || line[0] == ';') continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = Trim(line.substr(0, eq));
    const std::string value = Trim(line.substr(eq + 1));
    if (key == "traditional") ParseSwitch(value, &s.traditional);
    else if (key == "full_width") ParseSwitch(value, &s.full_width);
    else if (key == "ascii_punct") ParseSwitch(value, &s.ascii_punct);
    else if (key == "programmer_mode") ParseSwitch(value, &s.programmer_mode);
    else if (key == "english_candidates") ParseSwitch(value, &s.english_candidates);
    else if (key == "emoji_shortcut") {
      if (value == "off") s.emoji_shortcut = EmojiShortcut::kDisabled;
      else if (value == "ctrl_shift_f1") s.emoji_shortcut = EmojiShortcut::kCtrlShiftF1;
    } else if (key == "emoji_favorites") {
      if (value.size() <= 8192 && value.find_first_not_of("0123456789abcdef,") == std::string::npos)
        s.emoji_favorites = value;
    }
    else if (key == "generation") {
      const long long v = std::atoll(value.c_str());
      if (v > 0 && v < 0x7fffffffLL) s.generation = static_cast<uint32_t>(v);
    } else if (key == "version") {
      // The version is a property of the whole file, not a value with a
      // default: a line that is present but not this format's number (0, 2,
      // "abc") makes the file unreadable instead of silently meaning 1.
      version_seen = true;
      const long long v = std::atoll(value.c_str());
      file_version = (v > 0 && v <= 0x7fffffffLL)
                        ? static_cast<uint32_t>(v)
                        : 0u;  // 0 is never a valid format
      (void)version_seen;
    }
  }
  // P004-F8: the version is written, so it must be read too. A file of a
  // format this build does not know is refused whole rather than guessed at;
  // the caller keeps its previous state instead of silently losing keys.
  if (file_version != kSettingsFileVersion) {
    if (error)
      *error = "unsupported settings file version " +
               std::to_string(file_version);
    return false;
  }
  *out = s;
  return true;
}

bool LoadUserSettings(UserSettings* out, std::string* error) {
  return LoadUserSettings(DefaultSettingsPath(), out, error);
}

bool SaveUserSettings(const std::string& path, UserSettings* in,
                      std::string* error) {
  if (!in) return false;
  const std::string dir = path.substr(0, path.find_last_of("\\/"));
  if (!dir.empty()) CreateDirectoryW(Wide(dir).c_str(), nullptr);
  UserSettings next = *in;
  next.generation = in->generation + 1;
  // A written file always carries the format this build reads.
  std::string body =
      "# AutoInput 输入设置（PLAN-004）。删掉某一行即恢复该项默认值。\n"
      "version=" + std::to_string(kSettingsFileVersion) + "\n";
  body += std::string("traditional=") + (next.traditional ? "1" : "0") + "\n";
  body += std::string("full_width=") + (next.full_width ? "1" : "0") + "\n";
  body += std::string("ascii_punct=") + (next.ascii_punct ? "1" : "0") + "\n";
  body += std::string("programmer_mode=") + (next.programmer_mode ? "1" : "0") +
          "\n";
  body += "generation=" + std::to_string(next.generation) + "\n";
  body += std::string("english_candidates=") + (next.english_candidates ? "1\n" : "0\n");
  constexpr const char* shortcut[] = {"off", "ctrl_shift_f2", "ctrl_shift_f1"};
  body += std::string("emoji_shortcut=") + shortcut[static_cast<int>(next.emoji_shortcut)] + "\n";
  body += "emoji_favorites=" + next.emoji_favorites + "\n";
  if (!WriteAllAtomic(path, body)) {
    if (error) *error = "cannot write settings file";
    return false;
  }
  *in = next;
  return true;
}

bool SaveUserSettings(UserSettings* in, std::string* error) {
  return SaveUserSettings(DefaultSettingsPath(), in, error);
}

uint64_t FileStamp(const std::string& path) {
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(Wide(path).c_str(), GetFileExInfoStandard, &data))
    return 0;
  return (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
         data.ftLastWriteTime.dwLowDateTime;
}

bool UserSettingsCache::RefreshIfStale() {
  const uint64_t now = GetTickCount64();
  // Cheap path: another process cannot have saved more than once per second
  // without the timestamp changing, and the timestamp check is one stat call.
  const uint64_t stamp = FileStamp(path_);
  if (stamp_valid_ && stamp == stamp_ && now - checked_ms_ < 1000) return false;
  checked_ms_ = now;
  stamp_ = stamp;
  stamp_valid_ = true;
  std::string error;
  UserSettings next;
  if (!LoadUserSettings(path_, &next, &error)) return false;
  settings_ = next;
  return true;
}

const UserSettings& UserSettingsCache::Get() {
  RefreshIfStale();
  return settings_;
}

}  // namespace autoime
