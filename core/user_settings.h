// AutoInput per-user input preferences (PLAN-004, extracted to core/ in PLAN-021).
//
// One small key=value file per user, owned by AutoInput:
//   Windows: %LOCALAPPDATA%\AutoIME\settings.ini
//   Linux:   ${XDG_CONFIG_HOME:-~/.config}/auto-input/settings.ini
//   (AUTOIME_SETTINGS_FILE overrides on both platforms)
#ifndef AUTOIME_CORE_USER_SETTINGS_H_
#define AUTOIME_CORE_USER_SETTINGS_H_

#include <cstdint>
#include <string>

namespace autoime {

// File format this build reads and writes (the `version=` line). A file without
// the line is an older profile of the same format (P004-F8).
constexpr uint32_t kSettingsFileVersion = 1;

enum class EmojiShortcut { kDisabled, kCtrlShiftF2, kCtrlShiftF1, kCtrlShiftF3 };
#ifdef _WIN32
inline constexpr const wchar_t* kEmojiShortcutLabels[] = {
    L"关闭", L"Ctrl + Shift + F2", L"Ctrl + Shift + F1", L"Ctrl + Shift + F3"};
#endif

struct UserSettings {
  // 简体 / 繁体 (rime option `simplification`: 1 = 简体).
  bool traditional = false;
  // 半角 / 全角 (rime option `full_shape`).
  bool full_width = false;
  // 中文标点 / 英文标点 (rime option `ascii_punct`).
  bool ascii_punct = false;
  // Programmer preset: ASCII punctuation for idle Chinese input.
  bool programmer_mode = true;
  bool english_candidates = false;
  // PLAN-029: independent explicit opt-in, default off. It saves only personally
  // handwritten programming identifiers into a separate local layer.
  bool programming_vocabulary_learning = false;
  EmojiShortcut emoji_shortcut = EmojiShortcut::kCtrlShiftF3;
  std::string emoji_favorites;
  // PLAN-026: F4 assistant. Remote processing is off unless explicitly enabled.
  bool ai_remote_enabled = false;
  std::string ai_local_provider;  // empty = pick a verified loopback provider
  std::string ai_local_model;     // empty = pick a model of the local provider
  std::string ai_remote_provider; // required when ai_remote_enabled
  std::string ai_remote_model;
  std::string ai_daemon_url;      // empty = http://127.0.0.1:17654 (loopback only)
  // PLAN-027: optional voice enhancements. Standard SenseVoice stays default;
  // hotwords require explicit opt-in and use only local sanitized whitelist terms.
  bool voice_enhanced_offline = false;
  bool voice_hotwords_enabled = false;
  bool voice_stream_preview = false;  // opt-in: stream p95 1450ms > frozen 1200ms gate
  bool voice_preheat = true;
  std::string voice_hotword_terms;  // comma-separated local terms (UTF-8), <=512 B
  // Bumped on every successful save; 0 means "never saved".
  uint32_t generation = 0;
};

// Compares the input preferences, with generation excluded.
inline bool SameSettingsValues(const UserSettings& a, const UserSettings& b) {
  return a.traditional == b.traditional && a.full_width == b.full_width &&
         a.ascii_punct == b.ascii_punct &&
         a.programmer_mode == b.programmer_mode &&
         a.english_candidates == b.english_candidates &&
         a.programming_vocabulary_learning ==
             b.programming_vocabulary_learning &&
         a.emoji_shortcut == b.emoji_shortcut && a.emoji_favorites == b.emoji_favorites &&
         a.ai_remote_enabled == b.ai_remote_enabled &&
         a.ai_local_provider == b.ai_local_provider &&
         a.ai_local_model == b.ai_local_model &&
         a.ai_remote_provider == b.ai_remote_provider &&
         a.ai_remote_model == b.ai_remote_model &&
         a.ai_daemon_url == b.ai_daemon_url &&
         a.voice_enhanced_offline == b.voice_enhanced_offline &&
         a.voice_hotwords_enabled == b.voice_hotwords_enabled &&
         a.voice_stream_preview == b.voice_stream_preview &&
         a.voice_preheat == b.voice_preheat &&
         a.voice_hotword_terms == b.voice_hotword_terms;
}

std::string DefaultSettingsPath();

bool LoadUserSettings(const std::string& path, UserSettings* out,
                      std::string* error);
bool LoadUserSettings(UserSettings* out, std::string* error);

bool SaveUserSettings(const std::string& path, UserSettings* in,
                      std::string* error);
bool SaveUserSettings(UserSettings* in, std::string* error);

uint64_t FileStamp(const std::string& path);

struct OptionPair {
  const char* name;
  bool value;
};

template <typename SetOption>
void ApplyOutputOptions(const UserSettings& s, SetOption set_option) {
  set_option("simplification", !s.traditional);
  set_option("full_shape", s.full_width);
  set_option("ascii_punct", s.ascii_punct);
}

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

#endif  // AUTOIME_CORE_USER_SETTINGS_H_
