// AutoIME - native Win32 candidate window (PLAN-069 T-03, PLAN-070 T-03/F4,
// PLAN-078 T-06 horizontal bar).
// Popup that never takes focus (WS_EX_NOACTIVATE, owner = editor window), so
// the editor keeps keyboard focus while candidates are visible. It renders the
// pre-edit line on its own top row and the page's candidates left to right,
// using the engine's real selection labels, per-monitor DPI metrics and
// a shared toolbar and frame for candidates and emoji. Geometry
// comes from candidate_layout: measuring, painting, highlighting and
// hit-testing share the same rectangles. A page version guards stale clicks. A
// short timer asks the text service to re-query the caret so the popup follows
// window moves/zoom without a keypress.
#ifndef AUTOIME_CANDIDATE_WINDOW_H_
#define AUTOIME_CANDIDATE_WINDOW_H_

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <windows.h>

#include "candidate_layout.h"
#include "ai_panel.h"
#include "emoji_panel.h"
#include "rime_engine.h"
#include "symbol_panel.h"
#include "stroke_panel.h"
#include "voice_panel.h"

enum class PanelKind { Voice, Emoji, Symbol, Ai, Stroke };

class CandidateWindow {
 public:
  using SelectHandler = std::function<void(int page_index, uint64_t version)>;
  using RefreshHandler = std::function<void()>;
  using SegmentHandler = std::function<void(uint64_t version)>;

  ~CandidateWindow();
  // Creates or re-owners the popup; the host may destroy an owned window.
  bool EnsureCreated(HWND owner);
  // Shows the current page's candidates anchored at `caret` (screen coords).
  void Show(const RimeEngine::Snapshot& snap, const RECT& caret);
  void Hide();
  bool OpenPanel(PanelKind kind, HWND owner, const RECT& caret, std::string favorites = {});
  void ClosePanel(bool restore_candidate);
  autoime::VoicePanel& voice() { return voice_; }
  void SetVoiceHandler(SegmentHandler handler) { voice_handler_ = std::move(handler); }
  void SetVoiceCheck(RefreshHandler handler) { voice_check_ = std::move(handler); }
  bool OpenEmoji(HWND owner, const RECT& caret, std::string favorites);
  void CloseEmoji(bool restore_candidate);
  bool OpenSymbol(HWND owner, const RECT& caret);
  void CloseSymbol(bool restore_candidate);
  autoime::EmojiPanel& emoji() { return emoji_; }
  autoime::StrokePanel& stroke() { return stroke_; }
  autoime::SymbolPanel& symbol() { return symbol_; }
  autoime::AiPanel& ai() { return ai_; }
  void SetAiHandler(SegmentHandler handler) { ai_handler_ = std::move(handler); }
  void SetAiCheck(RefreshHandler handler) { ai_check_ = std::move(handler); }
  void RefreshAiPanel();
  void ReturnToVoicePreview(const std::wstring& text, const std::wstring& original);
  bool PanelVisible() const { return stroke_.visible() || voice_.visible() || emoji_.visible() || symbol_.visible() || ai_.visible(); }
  bool can_segment() const { return !segment_label_.empty(); }
  void RefreshAfterInput();
  void RefreshAfterInputEvenIfVisible();
  bool visible() const { return wnd_ != nullptr && visible_; }
  void SetSelectHandler(SelectHandler handler) { handler_ = std::move(handler); }
  void SetSegmentHandler(SegmentHandler handler) { segment_handler_ = std::move(handler); }
  void SetEmojiHandler(SegmentHandler handler) { emoji_handler_ = std::move(handler); }
  void SetSymbolHandler(SegmentHandler handler) { symbol_handler_ = std::move(handler); }
  void SetForgetHandler(SelectHandler handler) { forget_handler_ = std::move(handler); }
  // Called on the reposition timer while the popup is visible.
  void SetRefreshHandler(RefreshHandler handler) {
    refresh_ = std::move(handler);
  }
  uint64_t version() const { return version_; }
  // Read-only accessors for diagnostics and the automated fixture: the live
  // popup window and the geometry of the page currently shown.
  HWND hwnd() const { return wnd_; }
  const CandidateLayout& layout() const { return layout_; }

 private:
  static LRESULT CALLBACK WndProc(HWND wnd, UINT msg, WPARAM wparam,
                                  LPARAM lparam);
  void EnsureFont(UINT dpi);
  void Layout(const RimeEngine::Snapshot& snap, const RECT& caret);
  void Resize(const RECT& bounds);
  void Paint(HDC dc);
  void OnPress(POINT pt);
  void OnClick(POINT pt);
  void CancelPress();

  void UpdateTooltips();
  HWND wnd_ = nullptr;
  HWND tooltip_ = nullptr;
  HFONT font_ = nullptr;
  HFONT detail_font_ = nullptr;
  UINT font_dpi_ = 0;
  bool visible_ = false;
  bool refresh_even_if_visible_ = false;
  bool has_preedit_ = false;
  std::wstring preedit_;
  std::wstring segment_label_;
  bool segment_active_ = false;
  int segment_prefix_end_ = 0;
  int segment_start_ = 0;
  int segment_end_ = 0;
  uint64_t pressed_version_ = 0;
  enum class MouseAction { kNone, kCandidate, kSegment, kForget, kVoice, kEmoji, kSymbol, kAi };
  MouseAction pressed_action_ = MouseAction::kNone;
  int pressed_index_ = -1;
  bool owns_press_capture_ = false;
  bool show_forget_ = false;
  std::vector<std::wstring> items_;   // candidate texts, display order
  std::vector<std::wstring> labels_;  // engine-provided selection labels
  std::vector<SIZE> item_sizes_;      // measured text extents
  CandidateMetrics metrics_;
  CandidateLayout layout_;
  RECT normal_bounds_{};
  void ResetPanels();
  autoime::VoicePanel voice_;
  SegmentHandler voice_handler_;
  RefreshHandler voice_check_;
  autoime::EmojiPanel emoji_;
  autoime::SymbolPanel symbol_;
  autoime::StrokePanel stroke_;
  autoime::AiPanel ai_;
  SegmentHandler ai_handler_;
  RefreshHandler ai_check_;
  bool restore_candidate_ = false;
  int label_w_ = 0;  // widest measured label
  int highlighted_ = 0;
  bool last_page_ = true;
  int page_no_ = 0;
  uint64_t version_ = 0;
  SelectHandler handler_;
  SegmentHandler segment_handler_;
  SelectHandler forget_handler_;
  SegmentHandler emoji_handler_;
  SegmentHandler symbol_handler_;
  RefreshHandler refresh_;
};

#endif  // AUTOIME_CANDIDATE_WINDOW_H_
