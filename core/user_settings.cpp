// AutoInput per-user input preferences - implementation (PLAN-004, PLAN-021).
#include "user_settings.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace autoime {
namespace {

#ifdef _WIN32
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
#endif

std::string Env(const char* name) {
#ifdef _WIN32
  wchar_t buffer[32768];
  const DWORD n = GetEnvironmentVariableW(Wide(name).c_str(), buffer,
                                          static_cast<DWORD>(32768));
  if (n == 0 || n >= 32768) return std::string();
  return Utf8(std::wstring(buffer, n));
#else
  const char* val = std::getenv(name);
  return val ? std::string(val) : std::string();
#endif
}

std::string Join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (!b.empty() && (b[0] == '\\' || b[0] == '/')) return b;
  if (a.back() == '\\' || a.back() == '/') return a + b;
#ifdef _WIN32
  return a + "\\" + b;
#else
  return a + "/" + b;
#endif
}

bool ReadAll(const std::string& path, std::string* out, bool* not_found) {
  *not_found = false;
#ifdef _WIN32
  HANDLE h = CreateFileW(Wide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    const DWORD err = GetLastError();
    *not_found = (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND);
    return false;
  }
  out->clear();
  char buffer[4096];
  DWORD n = 0;
  bool failed = false;
  for (;;) {
    if (!ReadFile(h, buffer, sizeof(buffer), &n, nullptr)) {
      failed = true;
      break;
    }
    if (n == 0) break;
    out->append(buffer, n);
  }
  const DWORD error = failed ? GetLastError() : ERROR_SUCCESS;
  CloseHandle(h);
  if (failed) {
    SetLastError(error);
    return false;
  }
  return true;
#else
  int fd = ::open(path.c_str(), O_RDONLY);
  if (fd < 0) {
    *not_found = (errno == ENOENT || errno == ENOTDIR);
    return false;
  }
  out->clear();
  char buffer[4096];
  for (;;) {
    const ssize_t n = ::read(fd, buffer, sizeof(buffer));
    if (n < 0) {
      if (errno == EINTR) continue;
      ::close(fd);
      return false;
    }
    if (n == 0) break;
    out->append(buffer, static_cast<size_t>(n));
  }
  ::close(fd);
  return true;
#endif
}

bool WriteAllAtomic(const std::string& path, const std::string& data) {
#ifdef _WIN32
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
  const DWORD error = GetLastError();
  DeleteFileW(Wide(tmp).c_str());
  SetLastError(error);
  return false;
#else
  const std::string tmp = path + ".tmp." + std::to_string(::getpid());
  int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) return false;
  size_t off = 0;
  bool wrote = true;
  while (off < data.size()) {
    const ssize_t n = ::write(fd, data.data() + off, data.size() - off);
    if (n < 0) {
      if (errno == EINTR) continue;
      wrote = false;
      break;
    }
    off += static_cast<size_t>(n);
  }
  if (wrote && ::fsync(fd) != 0) wrote = false;
  if (::close(fd) != 0) wrote = false;
  if (!wrote || ::rename(tmp.c_str(), path.c_str()) != 0) {
    ::unlink(tmp.c_str());
    return false;
  }
  return true;
#endif
}

uint64_t MonotonicMs() {
#ifdef _WIN32
  return GetTickCount64();
#else
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
#endif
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

bool SafeAiIdValue(const std::string& value, size_t max_len) {
  if (value.size() > max_len) return false;
  for (unsigned char c : value) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-' ||
                    c == '.' || c == ':' || c == '/';
    if (!ok) return false;
  }
  return true;
}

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
#ifdef _WIN32
  return Join(Env("LOCALAPPDATA"), "AutoIME\\settings.ini");
#else
  std::string config_home = Env("XDG_CONFIG_HOME");
  if (config_home.empty()) {
    const std::string home = Env("HOME");
    if (!home.empty()) config_home = Join(home, ".config");
  }
  return Join(Join(config_home, "auto-input"), "settings.ini");
#endif
}

bool LoadUserSettings(const std::string& path, UserSettings* out,
                      std::string* error) {
  if (!out) return false;
  UserSettings s;  // defaults keep every key the file does not mention
  std::string body;
  bool not_found = false;
  if (!ReadAll(path, &body, &not_found)) {
    if (not_found) {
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
    else if (key == "programming_vocabulary_learning")
      ParseSwitch(value, &s.programming_vocabulary_learning);
    else if (key == "emoji_shortcut") {
      if (value == "off") s.emoji_shortcut = EmojiShortcut::kDisabled;
      else if (value == "ctrl_shift_f2") s.emoji_shortcut = EmojiShortcut::kCtrlShiftF2;
      else if (value == "ctrl_shift_f1") s.emoji_shortcut = EmojiShortcut::kCtrlShiftF1;
    } else if (key == "emoji_favorites") {
      if (value.size() <= 8192 && value.find_first_not_of("0123456789abcdef,") == std::string::npos)
        s.emoji_favorites = value;
    } else if (key == "ai_remote_enabled") {
      ParseSwitch(value, &s.ai_remote_enabled);
    } else if (key == "voice_enhanced_offline") {
      ParseSwitch(value, &s.voice_enhanced_offline);
    } else if (key == "voice_hotwords_enabled") {
      ParseSwitch(value, &s.voice_hotwords_enabled);
    } else if (key == "voice_stream_preview") {
      ParseSwitch(value, &s.voice_stream_preview);
    } else if (key == "voice_preheat") {
      ParseSwitch(value, &s.voice_preheat);
    } else if (key == "voice_hotword_terms") {
      if (value.size() <= 512 && value.find_first_of("\r\n\"\\") == std::string::npos &&
          value.find('\0') == std::string::npos)
        s.voice_hotword_terms = value;
    } else if (key == "ai_daemon_url") {
      if (value.size() <= 256 &&
          value.find_first_not_of(
              "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:.-_/[]") ==
              std::string::npos)
        s.ai_daemon_url = value;
    } else if (key == "ai_local_provider" || key == "ai_local_model" ||
               key == "ai_remote_provider" || key == "ai_remote_model") {
      if (SafeAiIdValue(value, key.find("model") != std::string::npos ? 128 : 64)) {
        if (key == "ai_local_provider") s.ai_local_provider = value;
        else if (key == "ai_local_model") s.ai_local_model = value;
        else if (key == "ai_remote_provider") s.ai_remote_provider = value;
        else s.ai_remote_model = value;
      }
    }
    else if (key == "generation") {
      const long long v = std::atoll(value.c_str());
      if (v > 0 && v < 0x7fffffffLL) s.generation = static_cast<uint32_t>(v);
    } else if (key == "version") {
      version_seen = true;
      const long long v = std::atoll(value.c_str());
      file_version = (v > 0 && v <= 0x7fffffffLL)
                        ? static_cast<uint32_t>(v)
                        : 0u;  // 0 is never a valid format
      (void)version_seen;
    }
  }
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
  const size_t slash = path.find_last_of("\\/");
  if (slash != std::string::npos) {
    const std::string dir = path.substr(0, slash);
    if (!dir.empty()) {
#ifdef _WIN32
      CreateDirectoryW(Wide(dir).c_str(), nullptr);
#else
      std::error_code ec;
      std::filesystem::create_directories(std::filesystem::path(dir), ec);
#endif
    }
  }
  UserSettings next = *in;
  next.generation = in->generation + 1;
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
  body += std::string("programming_vocabulary_learning=") +
          (next.programming_vocabulary_learning ? "1\n" : "0\n");
  constexpr const char* shortcut[] = {"off", "ctrl_shift_f2", "ctrl_shift_f1", "ctrl_shift_f3"};
  body += std::string("emoji_shortcut=") + shortcut[static_cast<int>(next.emoji_shortcut)] + "\n";
  body += "emoji_favorites=" + next.emoji_favorites + "\n";
  body += std::string("ai_remote_enabled=") + (next.ai_remote_enabled ? "1\n" : "0\n");
  body += "ai_local_provider=" + next.ai_local_provider + "\n";
  body += "ai_local_model=" + next.ai_local_model + "\n";
  body += "ai_remote_provider=" + next.ai_remote_provider + "\n";
  body += "ai_remote_model=" + next.ai_remote_model + "\n";
  if (!next.ai_daemon_url.empty())
    body += "ai_daemon_url=" + next.ai_daemon_url + "\n";
  body += std::string("voice_enhanced_offline=") + (next.voice_enhanced_offline ? "1\n" : "0\n");
  body += std::string("voice_hotwords_enabled=") + (next.voice_hotwords_enabled ? "1\n" : "0\n");
  body += std::string("voice_stream_preview=") + (next.voice_stream_preview ? "1\n" : "0\n");
  body += std::string("voice_preheat=") + (next.voice_preheat ? "1\n" : "0\n");
  if (!next.voice_hotword_terms.empty() && next.voice_hotword_terms.size() <= 512 &&
      next.voice_hotword_terms.find_first_of("\r\n\"\\") == std::string::npos &&
      next.voice_hotword_terms.find('\0') == std::string::npos)
    body += "voice_hotword_terms=" + next.voice_hotword_terms + "\n";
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
#ifdef _WIN32
  WIN32_FILE_ATTRIBUTE_DATA data{};
  if (!GetFileAttributesExW(Wide(path).c_str(), GetFileExInfoStandard, &data))
    return 0;
  return (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) |
         data.ftLastWriteTime.dwLowDateTime;
#else
  struct stat st{};
  if (::stat(path.c_str(), &st) != 0) return 0;
  return static_cast<uint64_t>(st.st_mtim.tv_sec) * 1000000000ULL +
         static_cast<uint64_t>(st.st_mtim.tv_nsec);
#endif
}

bool UserSettingsCache::RefreshIfStale() {
  const uint64_t now = MonotonicMs();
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
