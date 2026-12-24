// AutoInput desktop dialogs (PLAN-003 T-03, PLAN-004 T-02).
#ifndef AUTOIME_ENGINE_DIALOGS_H_
#define AUTOIME_ENGINE_DIALOGS_H_

#include <windows.h>

#include "engine_ui.h"

namespace autoime {

// Opens (or re-focuses) the quick-add window; created on the UI thread.
void ShowQuickAddDialog(HWND owner, const UiHost& host);
// Opens (or re-focuses) the input settings window; created on the UI thread.
void ShowSettingsDialog(HWND owner, const UiHost& host);
void ShowEnglishPhrasesDialog(HWND owner, const UiHost& host);
bool RouteEnglishPhraseDialogMessage(MSG* message);
// PLAN-029: per-word forget and confirmed clear for the local programming
// vocabulary layer.
void ShowProgrammingVocabularyDialog(HWND owner, const UiHost& host);
bool RouteProgrammingVocabularyDialogMessage(MSG* message);
// Closes every dialog (owner shutdown).
void CloseDialogs();

}  // namespace autoime

#endif  // AUTOIME_ENGINE_DIALOGS_H_
