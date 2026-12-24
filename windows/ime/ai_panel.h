// AutoInput F4 assistant non-activating panel (PLAN-026).
// Pure UI state, geometry and GDI painting. Owns no TSF interface and no Rime
// session; CTextService drives actions, target checks and question IME input.
#ifndef AUTOIME_AI_PANEL_H_
#define AUTOIME_AI_PANEL_H_

#include <functional>
#include <string>
#include <vector>

#include <windows.h>

#include "../engine/ai_assistant.h"
#include "key_router.h"

namespace autoime {

enum class AiSource { kCandidate, kSelection, kQuestion, kVoicePreview };

enum AiHit {
  HitNone = 0,
  HitAction0 = 1,  // HitAction0 + 0..5
  HitAccept = 10,
  HitInsert = 11,
  HitCopy = 12,
  HitCancel = 13,
  HitLocation = 14,
  HitInput = 15,
  HitTidy = 16,
};

struct AiPanelLayout {
  RECT location_text{};
  RECT location_button{};
  RECT action[6]{};
  RECT input{};
  RECT result{};
  RECT footer_hint{};
  RECT accept{};
  RECT insert{};
  RECT copy{};
  RECT cancel{};
  RECT tidy{};  // voice preview source only; empty otherwise
};

// Window-local geometry inside `body`. Pure and DPI-scaled.
AiPanelLayout ComputeAiPanelLayout(const RECT& body, UINT dpi);

class AiPanel {
 public:
  enum class State { Hidden, Ready, Running, Preview, Error };

  using ActionCallback = std::function<void(AiAction)>;
  using VoidCallback = std::function<void()>;
  using BoolCallback = std::function<void(bool)>;

  void Hide();
  bool visible() const { return state_ != State::Hidden; }
  State state() const { return state_; }
  AiSource source() const { return source_; }
  AiLocation location() const { return location_; }
  bool focus_input() const { return focus_input_; }
  const std::wstring& input() const { return input_; }
  const std::wstring& result() const { return result_; }
  const std::wstring& status() const { return status_; }
  const std::wstring& source_label() const { return source_label_; }
  const std::wstring& location_text() const { return location_text_; }
  const std::wstring& ime_preedit() const { return ime_preedit_; }
  const std::vector<std::wstring>& ime_candidates() const { return ime_candidates_; }
  int result_page() const { return page_; }
  int result_pages() const { return pages_; }

  void Begin(AiSource source, const std::wstring& input, AiLocation location,
             const std::wstring& source_label);
  void SetSourceInput(const std::wstring& input);
  void SetLocation(AiLocation location, const std::wstring& location_text);
  void SetStatus(const std::wstring& status);
  void SetReadyStatus(const std::wstring& status);
  void ShowRunning(const std::wstring& location_text);
  void ShowResult(const std::wstring& text, const std::wstring& location_text);
  void SetDiffDisplay(const std::wstring& text);
  bool has_diff_display() const { return has_diff_display_; }
  const std::wstring& diff_display() const { return diff_display_; }
  void ShowError(const std::wstring& message);
  void SetImePreview(const std::wstring& preedit, int preedit_cursor,
                     const std::vector<std::wstring>& candidates, int highlighted);
  void ClearImePreview();
  void InsertText(const std::wstring& text);
  void Backspace();

  void ActivateHit(int hit);
  bool HandleKey(const KeyEvent& key, bool apply);
  bool OnPress(POINT pt);
  void OnRelease(POINT pt);
  int HitTest(POINT pt) const;
  void Layout(const RECT& body, UINT dpi);
  const AiPanelLayout& layout() const { return layout_; }
  void Paint(HDC dc, const RECT& body, HFONT font, HFONT detail, UINT dpi);
  void Scroll(int direction);

  void SetActionHandler(ActionCallback cb) { action_cb_ = std::move(cb); }
  void SetAcceptHandler(VoidCallback cb) { accept_cb_ = std::move(cb); }
  void SetInsertHandler(VoidCallback cb) { insert_cb_ = std::move(cb); }
  void SetCopyHandler(VoidCallback cb) { copy_cb_ = std::move(cb); }
  void SetCancelHandler(VoidCallback cb) { cancel_cb_ = std::move(cb); }
  void SetLocationHandler(VoidCallback cb) { location_cb_ = std::move(cb); }
  void SetFocusInputHandler(BoolCallback cb) { focus_cb_ = std::move(cb); }
  void SetInputEditHandler(VoidCallback cb) { edit_cb_ = std::move(cb); }

 private:
  State state_ = State::Hidden;
  AiSource source_ = AiSource::kQuestion;
  AiLocation location_ = AiLocation::kLocal;
  bool focus_input_ = false;
  std::wstring input_;
  std::wstring result_;
  std::wstring status_;
  std::wstring diff_display_;
  bool has_diff_display_ = false;
  std::wstring source_label_;
  std::wstring location_text_;
  std::wstring ime_preedit_;
  std::vector<std::wstring> ime_candidates_;
  int ime_highlighted_ = 0;
  int ime_cursor_ = 0;
  size_t input_cursor_ = 0;
  int pressed_hit_ = HitNone;
  int page_ = 0;
  int pages_ = 1;
  AiPanelLayout layout_{};
  ActionCallback action_cb_;
  VoidCallback accept_cb_, insert_cb_, copy_cb_, cancel_cb_, location_cb_, edit_cb_;
  BoolCallback focus_cb_;
};

}  // namespace autoime

#endif  // AUTOIME_AI_PANEL_H_
