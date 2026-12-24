// AutoInput desktop entry and settings windows (PLAN-003 T-03, PLAN-004 T-02).
//
// One per-user desktop session entry, owned by the engine owner process: the
// same process already owns librime and the personal tables, so a save never has
// to coordinate two writers. The entry is a notification-area icon plus the
// TSF language-bar menu (windows/ime/lang_bar_item.cpp); both open the windows
// below through the owner's IPC `kOpenUi` operation.
//
// The UI thread is started by `--serve`; every window talks to the engine
// through the callbacks in UiHost so this file contains no librime dependency.
#ifndef AUTOIME_ENGINE_UI_H_
#define AUTOIME_ENGINE_UI_H_

#include <functional>
#include <string>
#include <vector>

#include "../ime/user_settings.h"
#include "../ime/english_candidates.h"
#include "personal_lexicon.h"
#include "personal_reading.h"
#include "profile_backup.h"
#include "programming_vocabulary_store.h"

namespace autoime {

struct UiHost {
  // Resolves the readings of a whole entry (T-01 source).
  std::function<ReadingResult(const std::string&)> resolve;
  // Saves one text+reading; true when the record is stored and its recall was
  // verified. `detail` carries the verified/unverified reason.
  std::function<bool(const std::string&, const std::string&, bool* already,
                     std::string*)> add_personal;
  // Removes every record of one text (optionally a single reading).
  std::function<bool(const std::string&, const std::string&, int*, std::string*)>
      remove_personal;
  // PLAN-004 repair F7: load_settings returns false with the reason in
  // `detail` when the persisted values cannot be read (the window then shows
  // the error and refuses to save); save_settings is the single writer.
  std::function<bool(UserSettings*, std::string*)> load_settings;
  std::function<bool(UserSettings*, std::string*)> save_settings;
  std::function<bool()> toggle_programmer_mode;
  std::function<bool(std::vector<EnglishPhrase>*, std::string*)> list_english_phrases;
  std::function<bool(const EnglishPhrase*, const EnglishPhrase*, std::string*)>
      update_english_phrase;
  // PLAN-029: settings-window management of the separate personal programming
  // vocabulary. These callbacks run on the owner UI thread; empty callbacks
  // mean the feature is unavailable in this process.
  std::function<bool(std::vector<ProgrammingVocabularyWord>* rows,
                     std::string* detail)>
      list_programming_vocabulary;
  std::function<bool(const std::string& word, std::string* detail)>
      forget_programming_word;
  std::function<bool(std::string* detail)> clear_programming_vocabulary;
  // Live sessions that do not run the saved settings yet (busy with a
  // composition that started under other values). Optional.
  std::function<uint32_t()> pending_settings_sessions;
  // PLAN-005: the settings window's backup/preview/restore entry. Empty
  // callbacks mean the window reports that the operation is unavailable.
  std::function<bool(const std::string&, std::string*)> backup_profile;
  std::function<bool(const std::string&, ProfileSummary*, std::string*)>
      preview_profile;
  std::function<bool(const std::string& file, const std::string& confirm,
                     std::string* snapshot, bool* rolled_back,
                     std::string* detail)>
      restore_profile;
  std::string version;      // shown in both windows
  std::string reading_source;  // frozen reading-source identity
};

enum class UiKind { kQuickAdd = 1, kSettings = 2, kEnglishPhrases = 3 };

// Starts the settings/quick-add message loop. The compatibility tray icon is
// opt-in. Its 退出 command calls on_quit.
bool StartUiThread(const std::string& module_dir, const UiHost& host,
                   std::function<void()> on_quit, bool show_tray = false);
// Posts a request to open a window on the UI thread (safe from any thread).
// False when there is no UI thread/window to serve it (P003-F12: the caller
// must not report success then).
bool RequestUi(UiKind kind);
// Stops the UI thread and removes the icon.
void StopUiThread();

}  // namespace autoime

#endif  // AUTOIME_ENGINE_UI_H_
