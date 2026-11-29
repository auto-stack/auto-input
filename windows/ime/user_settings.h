// AutoInput per-user input preferences (PLAN-004).
//
// One small key=value file per user, owned by AutoInput:
//   %LOCALAPPDATA%\AutoIME\settings.ini   (AUTOIME_SETTINGS_FILE overrides)
//
// The file lives outside the rime user data dir so resource deployment never
// rewrites it and a backup can read it as ordinary user data. Missing keys take
// the documented defaults, so a profile written by an older version (or by
// PLAN-002 before this plan existed) keeps every value it does carry. Writes are
// atomic (temp + replace) and bump `generation`, which is how the engine tells
// "the user saved something" from "nothing changed" when it applies the values
// to live sessions.
#ifndef AUTOIME_USER_SETTINGS_H_
#define AUTOIME_USER_SETTINGS_H_

#include <cstdint>
#include <string>

namespace autoime {

struct UserSettings {
  // 简体 / 繁体 (rime option `simplification`: 1 = 简体).
  bool traditional = false;
  // 半角 / 全角 (rime option `full_shape`).
  bool full_width = false;
  // 中文标点 / 英文标点 (rime option `ascii_punct`).
  bool ascii_punct = false;
  // PLAN-002 programmer preset: ASCII punctuation for idle Chinese input.
  bool programmer_mode = false;
  // Bumped on every successful save; 0 means "never saved".
  uint32_t generation = 0;
};

// %LOCALAPPDATA%\AutoIME\settings.ini (AUTOIME_SETTINGS_FILE overrides).
std::string DefaultSettingsPath();

// Reads the file into `out`. Missing file/keys keep the defaults; a malformed
// value keeps the default for that key only. Returns false only when the file
// exists but cannot be read at all (the caller keeps its previous state).
bool LoadUserSettings(const std::string& path, UserSettings* out,
                      std::string* error);
bool LoadUserSettings(UserSettings* out, std::string* error);

// Writes `in` atomically and bumps its generation. On failure the file on disk
// is untouched and `in` keeps its previous generation.
bool SaveUserSettings(const std::string& path, UserSettings* in,
                      std::string* error);
bool SaveUserSettings(UserSettings* in, std::string* error);

// rime option names the settings map to (single source of truth for the engine
// and the tests).
struct OptionPair {
  const char* name;
  bool value;
};
// Applies the output preferences (not ascii_mode, which is per session) to a
// rime session through the supplied setter.
template <typename SetOption>
void ApplyOutputOptions(const UserSettings& s, SetOption set_option) {
  set_option("simplification", !s.traditional);
  set_option("full_shape", s.full_width);
  set_option("ascii_punct", s.ascii_punct);
}

// Lazy reader for the TSF host: re-reads the file only when its timestamp
// changed (or every second), so a key press never pays for a file read but a
// setting saved in another process is picked up at the next safe boundary.
class UserSettingsCache {
 public:
  explicit UserSettingsCache(std::string path = std::string())
      : path_(path.empty() ? DefaultSettingsPath() : std::move(path)) {}
  const UserSettings& Get();
  // Forces a re-read at the next Get (used after this process saves).
  void Invalidate() { stamp_valid_ = false; }

 private:
  bool RefreshIfStale();

  std::string path_;
  UserSettings settings_;
  uint64_t stamp_ = 0;
  bool stamp_valid_ = false;
  uint64_t checked_ms_ = 0;
};

}  // namespace autoime

#endif  // AUTOIME_USER_SETTINGS_H_
