// AutoInput per-user input preferences (PLAN-004).
//
// One small key=value file per user, owned by AutoInput:
//   %LOCALAPPDATA%\AutoIME\settings.ini   (AUTOIME_SETTINGS_FILE overrides)
//
// The file lives outside the rime user data dir so resource deployment never
// rewrites it and a backup can read it as ordinary user data. Missing keys take
// the documented defaults, so a profile that carries only part of the keys
// keeps every value it does carry. The file and all four keys are introduced
// by PLAN-004 (the PLAN-002 contract only names the programmer preset as a
// menu entry; its persisted switch is `programmer_mode` here). Writes are
// atomic (temp + replace) and bump `generation`, which is how the engine tells
// "the user saved something" from "nothing changed" when it applies the values
// to live sessions.
//
// PLAN-004 F2: the file is the single source of truth for every reader (the
// owner, the TSF host and the command line). A writer that finds an owner
// serving the profile goes through the owner (IPC `kSettingsSet`); any other
// change reaches the owner because it re-reads the file at the next key
// boundary when the file changed.
#ifndef AUTOIME_USER_SETTINGS_H_
#define AUTOIME_USER_SETTINGS_H_

#include <cstdint>
#include <string>

namespace autoime {

// File format this build reads and writes (the `version=` line). A file without
// the line is an older profile of the same format (P004-F8).
constexpr uint32_t kSettingsFileVersion = 1;

enum class EmojiShortcut { kDisabled, kCtrlShiftF2, kCtrlShiftF1 };
inline constexpr const wchar_t* kEmojiShortcutLabels[] = {
    L"关闭", L"Ctrl + Shift + F2", L"Ctrl + Shift + F1"};

struct UserSettings {
  // 简体 / 繁体 (rime option `simplification`: 1 = 简体).
  bool traditional = false;
  // 半角 / 全角 (rime option `full_shape`).
  bool full_width = false;
  // 中文标点 / 英文标点 (rime option `ascii_punct`).
  bool ascii_punct = false;
  // Programmer preset: ASCII punctuation for idle Chinese input.
  // Read by the TSF host only (a routing preference, not a rime option).
  bool programmer_mode = true;
  bool english_candidates = false;
  EmojiShortcut emoji_shortcut = EmojiShortcut::kCtrlShiftF2;
  std::string emoji_favorites;
  // Bumped on every successful save; 0 means "never saved".
  uint32_t generation = 0;
};

// Compares the input preferences, with generation excluded.
inline bool SameSettingsValues(const UserSettings& a, const UserSettings& b) {
  return a.traditional == b.traditional && a.full_width == b.full_width &&
         a.ascii_punct == b.ascii_punct &&
         a.programmer_mode == b.programmer_mode &&
         a.english_candidates == b.english_candidates &&
         a.emoji_shortcut == b.emoji_shortcut && a.emoji_favorites == b.emoji_favorites;
}

// %LOCALAPPDATA%\AutoIME\settings.ini (AUTOIME_SETTINGS_FILE overrides).
std::string DefaultSettingsPath();

// Reads the file into `out`. Missing file/keys keep the defaults; a malformed
// value keeps the default for that key only. Returns false when the file
// exists but cannot be read completely (open or mid-file read error) or when
// it declares a format this build does not know; `out` is then untouched and
// the caller keeps its previous state.
bool LoadUserSettings(const std::string& path, UserSettings* out,
                      std::string* error);
bool LoadUserSettings(UserSettings* out, std::string* error);

// Writes `in` atomically and bumps its generation. On failure the file on disk
// is untouched and `in` keeps its previous generation.
bool SaveUserSettings(const std::string& path, UserSettings* in,
                      std::string* error);
bool SaveUserSettings(UserSettings* in, std::string* error);

// Last-write timestamp of the file (FILETIME as one 64-bit value); 0 when the
// file does not exist. The stamp every reader keys its re-read on.
uint64_t FileStamp(const std::string& path);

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

// Lazy reader for the TSF host. Get() is a file stamp query on every key and
// pays for a real read only when the file's timestamp changed or once per
// second (the periodic read covers a write that landed on the same timestamp
// tick as the previous read). A failed read keeps the last valid values.
class UserSettingsCache {
 public:
  explicit UserSettingsCache(std::string path = std::string())
      : path_(path.empty() ? DefaultSettingsPath() : std::move(path)) {}
  const UserSettings& Get();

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
