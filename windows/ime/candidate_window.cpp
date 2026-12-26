// AutoIME - native Win32 candidate window implementation (PLAN-069 T-03,
// PLAN-070 T-03/F4, PLAN-078 T-06: horizontal candidates, shared rects).
#include "candidate_window.h"

#include <algorithm>
#include <commctrl.h>

#include "diag.h"
#include "ime.h"

namespace {
constexpr wchar_t kWndClass[] = L"AutoIMECandidateWindow";
constexpr wchar_t kEmojiExpanded[] = L"AutoInputEmojiExpanded";
constexpr wchar_t kStrokeExpanded[] = L"AutoInputStrokeExpanded";
constexpr wchar_t kSymbolExpanded[] = L"AutoInputSymbolExpanded";
constexpr wchar_t kAiExpanded[] = L"AutoInputAiExpanded";
constexpr COLORREF kBackground = RGB(0xE7, 0xEE, 0xF8);
constexpr COLORREF kFrame = RGB(0x26, 0x63, 0xE8);
constexpr COLORREF kSelection = kFrame;
constexpr COLORREF kSelectedLabel = RGB(0xE2, 0xED, 0xFF);
constexpr COLORREF kText = RGB(0x18, 0x25, 0x36);
constexpr COLORREF kDetail = RGB(0x59, 0x6B, 0x80);
constexpr COLORREF kAction = RGB(0x28, 0x59, 0xA8);
constexpr COLORREF kActionBackground = RGB(0xD7, 0xE5, 0xFE);
constexpr COLORREF kSeparator = RGB(0xCD, 0xDC, 0xF0);
constexpr COLORREF kDisabled = RGB(0x86, 0x98, 0xAF);
constexpr UINT kRepositionTimer = 1;
constexpr UINT kPostInputTimer = 2;
constexpr UINT kVoiceTimer = 3;
constexpr UINT kAiTimer = 4;
wchar_t kVoiceLabel[] = L"离线语音（F1）";
constexpr UINT kRepositionMs = 250;
wchar_t kEmojiLabel[] = L"表情（F3）";
wchar_t kSymbolLabel[] = L"符号（F5）";
wchar_t kAiLabel[] = L"AI 助手（F4）";
wchar_t kForgetLabel[] = L"忘记学习";

int Scale(int value, UINT dpi) {
  return MulDiv(value, static_cast<int>(dpi ? dpi : 96), 96);
}

HFONT MakeFont(int size, UINT dpi) {
  return CreateFontW(-Scale(size, dpi), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                     CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                     L"Microsoft YaHei UI");
}

void FillSolid(HDC dc, const RECT& rect, COLORREF color) {
  const HBRUSH brush = CreateSolidBrush(color);
  FillRect(dc, &rect, brush);
  DeleteObject(brush);
}

void FillRounded(HDC dc, const RECT& rect, int diameter, COLORREF color) {
  HBRUSH fill = CreateSolidBrush(color);
  HGDIOBJ brush = SelectObject(dc, fill);
  HGDIOBJ pen = SelectObject(dc, GetStockObject(NULL_PEN));
  // With NULL_PEN, GDI leaves the final row and column of the supplied
  // rectangle unpainted. Include them so the fill meets the hit bounds.
  RoundRect(dc, rect.left, rect.top, rect.right + 1, rect.bottom + 1, diameter, diameter);
  SelectObject(dc, pen);
  SelectObject(dc, brush);
  DeleteObject(fill);
}
}  // namespace

CandidateWindow::~CandidateWindow() {
  if (tooltip_) DestroyWindow(tooltip_);
  if (wnd_) DestroyWindow(wnd_);
  if (font_) DeleteObject(font_);
  if (detail_font_) DeleteObject(detail_font_);
}

bool CandidateWindow::EnsureCreated(HWND owner) {
  if (wnd_) {
    // Re-owner to the current editor so the popup follows the focus host.
    if (GetWindow(wnd_, GW_OWNER) != owner) {
      SetLastError(ERROR_SUCCESS);
      if (!SetWindowLongPtrW(wnd_, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner)) &&
          GetLastError() != ERROR_SUCCESS) return false;
    }
    return true;
  }
  WNDCLASSW wc = {};
  wc.lpfnWndProc = &CandidateWindow::WndProc;
  wc.hInstance = g_hInst;
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.hbrBackground = CreateSolidBrush(kBackground);
  wc.lpszClassName = kWndClass;
  RegisterClassW(&wc);

  wnd_ = CreateWindowExW(
      WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kWndClass, L"",
      WS_POPUP, 0, 0, 10, 10, owner, nullptr, g_hInst, this);
  if (wnd_) {
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    tooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW,
                               nullptr, WS_POPUP | TTS_NOPREFIX, CW_USEDEFAULT,
                               CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                               wnd_, nullptr, g_hInst, nullptr);
  }
  return wnd_ != nullptr;
}

void CandidateWindow::EnsureFont(UINT dpi) {
  if (font_ && detail_font_ && font_dpi_ == dpi) return;
  if (font_) DeleteObject(font_);
  if (detail_font_) DeleteObject(detail_font_);
  font_ = MakeFont(18, dpi);
  detail_font_ = MakeFont(14, dpi);
  font_dpi_ = dpi;
}

void CandidateWindow::Layout(const RimeEngine::Snapshot& snap,
                             const RECT& caret) {
  items_ = snap.candidates;
  labels_.clear();
  highlighted_ = snap.highlighted;
  last_page_ = snap.is_last_page;
  page_no_ = snap.page_no;
  has_preedit_ = !snap.preedit_utf16.empty();
  preedit_ = snap.preedit_utf16;
  segment_label_ = snap.segment_available
      ? (snap.segment_local ? L"取消分词（F2）" : L"分词（F2）") : L"";
  segment_active_ = snap.segment_local;
  show_forget_ = snap.can_forget_highlighted;
  const int length = static_cast<int>(preedit_.size());
  segment_prefix_end_ = std::clamp(snap.segment_prefix_end, 0, length);
  segment_start_ = snap.segment_local ? std::clamp(snap.preedit_sel_start, 0, length) : 0;
  segment_end_ = snap.segment_local ? std::clamp(snap.preedit_sel_end, 0, length) : 0;
  const UINT dpi = wnd_ ? GetDpiForWindow(wnd_) : 0;
  const UINT effective_dpi = dpi ? dpi : 96;
  EnsureFont(effective_dpi);
  metrics_ = CandidateMetricsForDpi(effective_dpi);

  // Measure every candidate and label once; the same extents feed the layout.
  HDC dc = GetDC(wnd_);
  const HGDIOBJ old = SelectObject(dc, font_);
  SIZE sz = {};
  item_sizes_.clear();
  int label_max = 0;
  for (const auto& item : items_) {
    GetTextExtentPoint32W(dc, item.c_str(), static_cast<int>(item.size()), &sz);
    item_sizes_.push_back(sz);
  }
  SelectObject(dc, detail_font_);
  for (size_t i = 0; i < items_.size(); ++i) {
    std::wstring label = i < snap.labels.size() && !snap.labels[i].empty()
                             ? snap.labels[i] : std::to_wstring(i + 1);
    SIZE label_sz = {};
    GetTextExtentPoint32W(dc, label.c_str(), static_cast<int>(label.size()),
                          &label_sz);
    if (label_sz.cx > label_max) label_max = label_sz.cx;
    labels_.push_back(std::move(label));
  }
  int preedit_w = 0;
  if (has_preedit_) {
    GetTextExtentPoint32W(dc, preedit_.c_str(),
                          static_cast<int>(preedit_.size()), &sz);
    preedit_w = sz.cx;
  }
  SelectObject(dc, old);
  ReleaseDC(wnd_, dc);
  label_w_ = label_max;

  HMONITOR mon =
      MonitorFromPoint({caret.left, caret.top}, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi = {sizeof(mi)};
  GetMonitorInfoW(mon, &mi);
  const int work_w = mi.rcWork.right - mi.rcWork.left;
  int max_width = work_w - metrics_.margin * 2;
  if (max_width < Scale(60, effective_dpi)) max_width = Scale(60, effective_dpi);

  const bool toolbar = voice_handler_ || emoji_handler_ || symbol_handler_ || ai_handler_;
  layout_ = ComputeCandidateLayout(item_sizes_, label_max, has_preedit_,
                                   preedit_w, metrics_, max_width, !segment_label_.empty(),
                                   show_forget_, toolbar, ai_handler_ != nullptr);

  const int gap = Scale(2, effective_dpi);
  const int edge = metrics_.margin;
  int x = caret.left;
  int y = caret.bottom + gap;
  if (x + layout_.width > mi.rcWork.right - edge)
    x = mi.rcWork.right - edge - layout_.width;
  if (x < mi.rcWork.left + edge) x = mi.rcWork.left + edge;
  if (y + layout_.height > mi.rcWork.bottom - edge)
    y = caret.top - layout_.height - gap;
  if (y < mi.rcWork.top + edge) y = mi.rcWork.top + edge;
  ImeLog("cand layout items=%zu rows=%d ped=%d page=%d dpi=%u w=%d h=%d at "
         "(%d,%d)",
         layout_.items.size(), layout_.row_count, has_preedit_ ? 1 : 0,
         page_no_, effective_dpi, layout_.width, layout_.height, x, y);
  normal_bounds_ = {x, y, x + layout_.width, y + layout_.height};
}

void CandidateWindow::Resize(const RECT& bounds) {
  const int width = bounds.right - bounds.left;
  const int height = bounds.bottom - bounds.top;
  const int diameter = metrics_.corner_radius * 2;
  // The window owns the region after SetWindowRgn succeeds.
  HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter);
  if (region && !SetWindowRgn(wnd_, region, TRUE)) DeleteObject(region);
  const HWND wnd = wnd_;
  if (!SetWindowPos(wnd, HWND_TOPMOST, bounds.left, bounds.top, width, height,
                    SWP_NOACTIVATE | SWP_SHOWWINDOW) || wnd != wnd_) {
    Hide();
    return;
  }
  visible_ = true;
  UpdateTooltips();
  InvalidateRect(wnd_, nullptr, FALSE);
}

void CandidateWindow::Show(const RimeEngine::Snapshot& snap,
                           const RECT& caret) {
  if (PanelVisible()) return;
  if (!wnd_ || snap.candidates.empty()) {
    Hide();
    return;
  }
  CancelPress();
  version_ = snap.version;
#ifndef NDEBUG
  // The stale-click fixture needs to distinguish a new page from a popup
  // that stayed visible. Only publish the version, never the candidate text.
  SetPropW(wnd_, L"AutoInputPageVersion", reinterpret_cast<HANDLE>(version_));
#endif
  Layout(snap, caret);
  Resize(normal_bounds_);
  if (visible()) SetTimer(wnd_, kRepositionTimer, kRepositionMs, nullptr);
}

bool CandidateWindow::OpenEmoji(HWND owner, const RECT& caret, std::string favorites) {
  return OpenPanel(PanelKind::Emoji, owner, caret, std::move(favorites));
}

bool CandidateWindow::OpenSymbol(HWND owner, const RECT& caret) {
  return OpenPanel(PanelKind::Symbol, owner, caret);
}

bool CandidateWindow::OpenPanel(PanelKind kind, HWND owner, const RECT& caret,
                                std::string favorites) {
  if (!EnsureCreated(owner)) return false;
  CancelPress();
  if (PanelVisible()) {
    ResetPanels();
  } else {
    restore_candidate_ = visible_;
    if (!restore_candidate_) Layout({}, caret);
  }
  const HMONITOR monitor = MonitorFromRect(&normal_bounds_, MONITOR_DEFAULTTONEAREST);
  MONITORINFO info{sizeof(info)};
  if (!GetMonitorInfoW(monitor, &info)) return false;
  // Stroke lookup is an independent surface. The regular toolbar and
  // candidate geometry must not receive clicks under its controls.
  if (kind == PanelKind::Stroke) {
    const RECT panel = autoime::StrokePanel::Bounds(caret, info.rcWork, font_dpi_);
    if (IsRectEmpty(&panel)) return false;
    KillTimer(wnd_, kRepositionTimer);
    KillTimer(wnd_, kPostInputTimer);
    const RECT client{0, 0, panel.right - panel.left, panel.bottom - panel.top};
    stroke_.Show(wnd_, client, font_dpi_);
    SetPropW(wnd_, kStrokeExpanded, reinterpret_cast<HANDLE>(1));
    Resize(panel);
    return visible() && stroke_.visible();
  }
  RECT bounds = normal_bounds_;
  const bool emoji = kind == PanelKind::Emoji;
  const bool voice = kind == PanelKind::Voice;
  const bool ai = kind == PanelKind::Ai;
  const int min_body = ai ? 212 : voice ? 142 : emoji ? 82 : 102;
  const int want_body = ai ? 252 : voice ? 142 : emoji ? 129 : 182;
  const int min_height = layout_.body_top + Scale(min_body, font_dpi_);
  const int desired_height = layout_.body_top + Scale(want_body, font_dpi_);
  const LONG work_bottom = info.rcWork.bottom - metrics_.border;
  if (bounds.top + min_height > work_bottom)
    bounds.top = (std::max)(info.rcWork.top, work_bottom - min_height);
  bounds.bottom = (std::min)(work_bottom, bounds.top + desired_height);
  const RECT body{metrics_.border, layout_.body_top, layout_.width - metrics_.border,
                  bounds.bottom - bounds.top - metrics_.border};
  KillTimer(wnd_, kRepositionTimer);
  KillTimer(wnd_, kPostInputTimer);
  if (voice) {
    wchar_t module[MAX_PATH]{};
    DWORD length = GetModuleFileNameW(g_hInst, module, MAX_PATH);
    std::wstring directory;
    if (length && length < MAX_PATH) {
      directory = module;
      directory.resize(directory.find_last_of(L'\\') + 1);
      directory += L"voice";
    }
    if (!SetTimer(wnd_, kVoiceTimer, 80, nullptr)) return false;
    voice_.Show(directory);
    SetPropW(wnd_, L"AutoInputVoiceState",
             reinterpret_cast<HANDLE>(static_cast<INT_PTR>(static_cast<int>(voice_.state()))));
  } else if (emoji) {
    emoji_.Show(wnd_, body, layout_.preedit, font_dpi_, std::move(favorites));
    SetPropW(wnd_, kEmojiExpanded, reinterpret_cast<HANDLE>(1));
  } else if (ai) {
    ai_.Begin(autoime::AiSource::kQuestion, std::wstring(), autoime::AiLocation::kLocal,
              L"AI 助手");
    ai_.Layout(body, font_dpi_);
    SetTimer(wnd_, kAiTimer, 80, nullptr);
    SetPropW(wnd_, kAiExpanded, reinterpret_cast<HANDLE>(1));
  } else {
    symbol_.Show(wnd_, body, layout_.preedit, font_dpi_);
    SetPropW(wnd_, kSymbolExpanded, reinterpret_cast<HANDLE>(1));
  }
  Resize(bounds);
  if (ai) RefreshAiPanel();
  return visible() && PanelVisible();
}

void CandidateWindow::RefreshAiPanel() {
  if (!wnd_ || !ai_.visible()) return;
  RECT client{};
  GetClientRect(wnd_, &client);
  const RECT body{metrics_.border, layout_.body_top, client.right - metrics_.border,
                  client.bottom - metrics_.border};
  ai_.Layout(body, font_dpi_);
  SetPropW(wnd_, L"AutoInputAiState",
           reinterpret_cast<HANDLE>(static_cast<INT_PTR>(static_cast<int>(ai_.state()))));
  InvalidateRect(wnd_, nullptr, FALSE);
}

void CandidateWindow::ReturnToVoicePreview(const std::wstring& text,
                                           const std::wstring& original) {
  if (!wnd_) return;
  CancelPress();
  ResetPanels();
  voice_.ShowPreview(text, original);
  SetPropW(wnd_, L"AutoInputVoiceState",
           reinterpret_cast<HANDLE>(static_cast<INT_PTR>(static_cast<int>(voice_.state()))));
  HMONITOR mon = MonitorFromWindow(wnd_, MONITOR_DEFAULTTONEAREST);
  MONITORINFO info{sizeof(info)};
  if (!GetMonitorInfoW(mon, &info)) return;
  RECT bounds = normal_bounds_;
  const int min_height = layout_.body_top + Scale(142, font_dpi_);
  const int desired_height = layout_.body_top + Scale(142, font_dpi_);
  const LONG work_bottom = info.rcWork.bottom - metrics_.border;
  if (bounds.top + min_height > work_bottom)
    bounds.top = (std::max)(info.rcWork.top, work_bottom - min_height);
  bounds.bottom = (std::min)(work_bottom, bounds.top + desired_height);
  SetTimer(wnd_, kVoiceTimer, 80, nullptr);
  Resize(bounds);
}

void CandidateWindow::ResetPanels() {
  if (stroke_.visible()) {
    stroke_.Hide();
    RemovePropW(wnd_, kStrokeExpanded);
  }
  if (wnd_) RemovePropW(wnd_, L"AutoInputVoiceState");
  if (voice_.visible()) {
    KillTimer(wnd_, kVoiceTimer);
    voice_.Hide();
  }
  if (emoji_.visible()) {
    emoji_.Hide();
    RemovePropW(wnd_, kEmojiExpanded);
  }
  if (symbol_.visible()) {
    symbol_.Hide();
    RemovePropW(wnd_, kSymbolExpanded);
  }
  if (ai_.visible()) {
    KillTimer(wnd_, kAiTimer);
    ai_.Hide();
    RemovePropW(wnd_, kAiExpanded);
  }
  if (wnd_) RemovePropW(wnd_, L"AutoInputAiState");
}

void CandidateWindow::CloseEmoji(bool restore_candidate) {
  if (emoji_.visible()) ClosePanel(restore_candidate);
}

void CandidateWindow::CloseSymbol(bool restore_candidate) {
  if (symbol_.visible()) ClosePanel(restore_candidate);
}

void CandidateWindow::ClosePanel(bool restore_candidate) {
  if (!PanelVisible()) return;
  CancelPress();
  ResetPanels();
  if (restore_candidate && restore_candidate_) {
    Resize(normal_bounds_);
    SetTimer(wnd_, kRepositionTimer, kRepositionMs, nullptr);
  } else {
    Hide();
  }
  restore_candidate_ = false;
}

void CandidateWindow::RefreshAfterInput() {
  if (refresh_even_if_visible_) {
    if (wnd_) SetTimer(wnd_, kPostInputTimer, 16, nullptr);
    return;
  }
  if (wnd_ && !PanelVisible()) SetTimer(wnd_, kPostInputTimer, 16, nullptr);
}

void CandidateWindow::RefreshAfterInputEvenIfVisible() {
  refresh_even_if_visible_ = true;
  if (wnd_) SetTimer(wnd_, kPostInputTimer, 16, nullptr);
}

void CandidateWindow::Hide() {
  CancelPress();
  ResetPanels();
  if (wnd_) {
#ifndef NDEBUG
    RemovePropW(wnd_, L"AutoInputPageVersion");
#endif
    KillTimer(wnd_, kRepositionTimer);
    if (!refresh_even_if_visible_) KillTimer(wnd_, kPostInputTimer);
    if (visible_) ShowWindow(wnd_, SW_HIDE);
  }
  visible_ = false;
  restore_candidate_ = false;
  pressed_action_ = MouseAction::kNone;
  pressed_version_ = 0;
}

void CandidateWindow::Paint(HDC dc) {
  const int border = metrics_.border;
  const int diameter = metrics_.corner_radius * 2;
  const bool expanded = PanelVisible();
  RECT client{};
  GetClientRect(wnd_, &client);
  FillRounded(dc, client, diameter, kFrame);
  InflateRect(&client, -border, -border);
  FillRounded(dc, client, (std::max)(diameter - border * 2, 0), kBackground);
  if (stroke_.visible()) {
    stroke_.Paint(dc);
    return;
  }
  if (!IsRectEmpty(&layout_.toolbar)) {
    const int y = layout_.toolbar.bottom;
    FillSolid(dc, {client.left, y, client.right, y + border}, kSeparator);
  }
  if (expanded) {
    const int y = layout_.body_top;
    FillSolid(dc, {client.left, y, client.right, y + border}, kSeparator);
  }
  SetBkMode(dc, TRANSPARENT);
  const HGDIOBJ old_font = SelectObject(dc, font_);

  if (!IsRectEmpty(&layout_.preedit) && (has_preedit_ || expanded)) {
    const RECT clip = layout_.preedit;
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    const int text_y = clip.top + (metrics_.preedit_h - tm.tmHeight) / 2;
    int x = clip.left + metrics_.item_pad_x;
    auto draw_span = [&](const wchar_t* text, int length, COLORREF color) {
      if (length <= 0) return;
      SetTextColor(dc, color);
      ExtTextOutW(dc, x, text_y, ETO_CLIPPED, &clip, text, length, nullptr);
      SIZE width{};
      GetTextExtentPoint32W(dc, text, length, &width);
      x += width.cx;
    };
    const auto& query = symbol_.visible() ? symbol_.query() : emoji_.query();
    if (ai_.visible()) {
      draw_span(ai_.source_label().data(), static_cast<int>(ai_.source_label().size()), kAction);
    } else if (voice_.visible() && !has_preedit_) {
      draw_span(L"离线语音", 4, kAction);
    } else if (expanded && !voice_.visible() && !query.empty()) {
      draw_span(query.data(), static_cast<int>(query.size()), kText);
    } else if (has_preedit_) {
      const int local_start = (std::max)(segment_prefix_end_, segment_start_);
      const int local_end = (std::max)(local_start, segment_end_);
      draw_span(preedit_.data(), segment_prefix_end_, kText);
      draw_span(preedit_.data() + segment_prefix_end_, local_start - segment_prefix_end_, kDetail);
      draw_span(preedit_.data() + local_start, local_end - local_start, kAction);
      draw_span(preedit_.data() + local_end, static_cast<int>(preedit_.size()) - local_end, kDetail);
    } else {
      draw_span(symbol_.visible() ? L"搜索符号" : L"搜索表情", 4, kDetail);
    }
    const bool focus_in_input =
        symbol_.visible() ? symbol_.FocusInInput() : emoji_.FocusInInput();
    if (expanded && !voice_.visible() && focus_in_input && (has_preedit_ || !query.empty()) &&
        x + border < clip.right) {
      FillSolid(dc, {x, text_y + border, x + border, text_y + tm.tmHeight - border}, kAction);
    }
  }

  auto icon = [&](const RECT& button, MouseAction action, COLORREF color) {
    if (IsRectEmpty(&button)) return;
    if ((action == MouseAction::kSegment && segment_active_ && !expanded) ||
        (action == MouseAction::kVoice && voice_.visible()) ||
        (action == MouseAction::kEmoji && emoji_.visible()) ||
        (action == MouseAction::kSymbol && symbol_.visible()) ||
        (action == MouseAction::kAi && ai_.visible()))
      FillRounded(dc, button, diameter, kActionBackground);
    if (action == MouseAction::kSymbol || action == MouseAction::kAi) {
      RECT btn = button;
      SelectObject(dc, detail_font_);
      SetTextColor(dc, color);
      DrawTextW(dc, action == MouseAction::kAi ? L"AI" : L"Ω",
                action == MouseAction::kAi ? 2 : 1, &btn,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
      SelectObject(dc, font_);
      return;
    }
    const int x = (button.left + button.right) / 2;
    const int y = (button.top + button.bottom) / 2;
    const int r = Scale(8, font_dpi_);
    HPEN pen = CreatePen(PS_SOLID, Scale(2, font_dpi_), color);
    HGDIOBJ old_pen = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    if (action == MouseAction::kVoice) {
      RoundRect(dc, x-r/3, y-r, x+r/3+1, y+r/4, r/2, r/2);
      Arc(dc, x-r*3/4, y-r/2, x+r*3/4+1, y+r/2+1, x-r, y, x+r, y);
      MoveToEx(dc, x, y+r/2, nullptr);
      LineTo(dc, x, y+r);
      MoveToEx(dc, x-r/2, y+r, nullptr);
      LineTo(dc, x+r/2+1, y+r);
    } else if (action == MouseAction::kSegment) {
      RoundRect(dc, x-r, y-r+2, x+r+1, y+r-1, r/2, r/2);
      MoveToEx(dc, x, y-r+2, nullptr);
      LineTo(dc, x, y+r-1);
    } else if (action == MouseAction::kForget) {
      const POINT shape[] = {{x-r,y+2},{x+2,y-r},{x+r,y-2},
                             {x-2,y+r},{x-r,y+2}};
      Polyline(dc, shape, ARRAYSIZE(shape));
      MoveToEx(dc, x-r+3, y-1, nullptr);
      LineTo(dc, x+1, y+r-3);
    } else {
      Ellipse(dc, x-r, y-r, x+r+1, y+r+1);
      const int eye = Scale(3, font_dpi_);
      SetPixelV(dc, x-eye, y-eye, color);
      SetPixelV(dc, x+eye, y-eye, color);
      Arc(dc, x-eye-1, y-eye, x+eye+2, y+eye+2, x-eye-2, y, x+eye+2, y);
    }
    SelectObject(dc, old_brush);
    SelectObject(dc, old_pen);
    DeleteObject(pen);
  };
  icon(layout_.voice_button, MouseAction::kVoice, kSelection);
  icon(layout_.segment_button, MouseAction::kSegment,
       expanded || !can_segment() ? kDisabled : segment_active_ ? kSelection : kText);
  icon(layout_.forget_button, MouseAction::kForget, expanded || !show_forget_ ? kDisabled : kText);
  icon(layout_.emoji_button, MouseAction::kEmoji, kSelection);
  icon(layout_.ai_button, MouseAction::kAi, kSelection);
  icon(layout_.symbol_button, MouseAction::kSymbol, kSelection);
  if (ai_.visible()) {
    client.top = layout_.body_top;
    ai_.Paint(dc, client, font_, detail_font_, font_dpi_);
    SelectObject(dc, old_font);
    return;
  }
  if (voice_.visible()) {
    client.top = layout_.body_top;
    voice_.Paint(dc, client, detail_font_, font_dpi_);
    SelectObject(dc, old_font);
    return;
  }
  if (emoji_.visible()) {
    emoji_.Paint(dc);
    SelectObject(dc, old_font);
    return;
  }
  if (symbol_.visible()) {
    symbol_.Paint(dc);
    SelectObject(dc, old_font);
    return;
  }
  for (size_t i = 0; i < layout_.items.size() && i < items_.size(); ++i) {
    const RECT rect = layout_.items[i];
    const bool selected = static_cast<int>(i) == highlighted_;
    if (selected) FillSolid(dc, rect, kSelection);

    RECT label = rect;
    label.left += metrics_.item_pad_x;
    label.right = (std::min)(rect.right, label.left + label_w_);
    SelectObject(dc, detail_font_);
    SetTextColor(dc, selected ? kSelectedLabel : kDetail);
    constexpr UINT text_flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE |
                                DT_NOPREFIX | DT_END_ELLIPSIS;
    if (label.right > label.left)
      DrawTextW(dc, labels_[i].c_str(), static_cast<int>(labels_[i].size()), &label,
                text_flags);

    RECT text = rect;
    text.left = label.right + metrics_.label_gap;
    text.right -= metrics_.item_pad_x;
    SelectObject(dc, font_);
    SetTextColor(dc, selected ? RGB(0xFF, 0xFF, 0xFF) : kText);
    if (text.right > text.left)
      DrawTextW(dc, items_[i].c_str(), static_cast<int>(items_[i].size()), &text,
                text_flags);
  }
  SelectObject(dc, old_font);
}

void CandidateWindow::UpdateTooltips() {
  if (!tooltip_) return;
  auto update = [&](UINT_PTR id, RECT rect) {
    if (stroke_.visible()) rect = {};
    TOOLINFOW tool{sizeof(tool)};
    tool.hwnd = wnd_;
    tool.uId = id;
    const bool exists = SendMessageW(tooltip_, TTM_GETTOOLINFOW, 0,
                                     reinterpret_cast<LPARAM>(&tool)) != 0;
    if (IsRectEmpty(&rect)) {
      if (exists) SendMessageW(tooltip_, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
      return;
    }
    tool.uFlags = TTF_SUBCLASS;
    tool.rect = rect;
    tool.lpszText = LPSTR_TEXTCALLBACKW;
    SendMessageW(tooltip_, exists ? TTM_NEWTOOLRECTW : TTM_ADDTOOLW, 0,
                 reinterpret_cast<LPARAM>(&tool));
  };
  update(1, !PanelVisible() && can_segment() ? layout_.segment_button : RECT{});
  update(2, !PanelVisible() && show_forget_ ? layout_.forget_button : RECT{});
  update(3, layout_.emoji_button);
  update(4, layout_.symbol_button);
  update(5, layout_.voice_button);
  update(6, layout_.ai_button);
}

void CandidateWindow::CancelPress() {
  stroke_.CancelPress();
#ifndef NDEBUG
  if (wnd_) RemovePropW(wnd_, L"AutoInputFirstPress");
#endif
  pressed_action_ = MouseAction::kNone;
  pressed_version_ = 0;
  pressed_index_ = -1;
  const bool captured = std::exchange(owns_press_capture_, false);
  if (captured && GetCapture() == wnd_) ReleaseCapture();
}

void CandidateWindow::OnPress(POINT pt) {
  CancelPress();
  if (stroke_.visible()) {
    if (stroke_.OnPress(pt)) {
      SetCapture(wnd_);
      owns_press_capture_ = GetCapture() == wnd_;
      if (!owns_press_capture_) stroke_.CancelPress();
    }
    return;
  }
  pressed_version_ = version_;
  if (PtInRect(&layout_.voice_button, pt)) {
    pressed_action_ = MouseAction::kVoice;
    return;
  }
  pressed_index_ = -1;
  if (PanelVisible()) {
    if (PtInRect(&layout_.emoji_button, pt)) {
      pressed_action_ = MouseAction::kEmoji;
    } else if (PtInRect(&layout_.symbol_button, pt)) {
      pressed_action_ = MouseAction::kSymbol;
    } else if (PtInRect(&layout_.ai_button, pt)) {
      pressed_action_ = MouseAction::kAi;
    } else {
      pressed_action_ = MouseAction::kNone;
      if (emoji_.visible()) emoji_.OnPress(pt);
      else if (symbol_.visible()) symbol_.OnPress(pt);
      else if (ai_.visible()) ai_.OnPress(pt);
    }
    return;
  }
  pressed_index_ = HitTestCandidate(layout_, pt);
  if (PtInRect(&layout_.ai_button, pt)) {
    pressed_action_ = MouseAction::kAi;
  } else if (PtInRect(&layout_.symbol_button, pt)) {
    pressed_action_ = MouseAction::kSymbol;
  } else if (PtInRect(&layout_.emoji_button, pt)) {
    pressed_action_ = MouseAction::kEmoji;
  } else if (show_forget_ && PtInRect(&layout_.forget_button, pt)) {
    pressed_action_ = MouseAction::kForget;
  } else if (can_segment() && PtInRect(&layout_.segment_button, pt)) {
    pressed_action_ = MouseAction::kSegment;
  } else {
    pressed_action_ = pressed_index_ >= 0 ? MouseAction::kCandidate : MouseAction::kNone;
#ifndef NDEBUG
    // Let the Debug host prove a real hit before testing stale mouse-up.
    // No text, query or vocabulary identity is exposed.
    if (pressed_index_ == 0 && pressed_version_)
      SetPropW(wnd_, L"AutoInputFirstPress", reinterpret_cast<HANDLE>(1));
#endif
  }
}

void CandidateWindow::OnClick(POINT pt) {
  if (stroke_.visible()) {
    if (owns_press_capture_ && GetCapture() == wnd_) stroke_.OnRelease(pt);
    CancelPress();
    return;
  }
  const auto action = pressed_action_;
  const int index = pressed_index_;
  const uint64_t pressed = pressed_version_;
  CancelPress();
  if (action == MouseAction::kVoice && pressed == version_ && voice_handler_ &&
      PtInRect(&layout_.voice_button, pt)) {
    voice_handler_(pressed);
    return;
  }
  if (PanelVisible()) {
    if (action == MouseAction::kEmoji && PtInRect(&layout_.emoji_button, pt)) {
      if (emoji_.visible()) emoji_.Cancel();
      else if (emoji_handler_) emoji_handler_(version_);
    } else if (action == MouseAction::kSymbol && PtInRect(&layout_.symbol_button, pt)) {
      if (symbol_.visible()) symbol_.Cancel();
      else if (symbol_handler_) symbol_handler_(version_);
    } else if (action == MouseAction::kAi && PtInRect(&layout_.ai_button, pt)) {
      if (!ai_.visible() && ai_handler_) ai_handler_(version_);
    } else if (emoji_.visible()) {
      emoji_.OnRelease(pt);
    } else if (symbol_.visible()) {
      symbol_.OnRelease(pt);
    } else if (ai_.visible()) {
      ai_.OnRelease(pt);
    }
    return;
  }
  if (!pressed || pressed != version_) return;
  if (action == MouseAction::kAi && ai_handler_ &&
      PtInRect(&layout_.ai_button, pt)) {
    ai_handler_(pressed);
  } else if (action == MouseAction::kSymbol && symbol_handler_ &&
      PtInRect(&layout_.symbol_button, pt)) {
    symbol_handler_(pressed);
  } else if (action == MouseAction::kEmoji && emoji_handler_ &&
      PtInRect(&layout_.emoji_button, pt)) {
    emoji_handler_(pressed);
  } else if (action == MouseAction::kForget && show_forget_ && forget_handler_ &&
      PtInRect(&layout_.forget_button, pt)) {
    forget_handler_(highlighted_, pressed);
  } else if (action == MouseAction::kSegment && can_segment() && segment_handler_ &&
             PtInRect(&layout_.segment_button, pt)) {
    segment_handler_(pressed);
  } else if (action == MouseAction::kCandidate && handler_ &&
             index == HitTestCandidate(layout_, pt)) {
    diag::Event("candidate", "click");
    handler_(index, pressed);
  }
}

LRESULT CALLBACK CandidateWindow::WndProc(HWND wnd, UINT msg, WPARAM wparam,
                                          LPARAM lparam) {
  auto* self = reinterpret_cast<CandidateWindow*>(
      GetWindowLongPtrW(wnd, GWLP_USERDATA));
  switch (msg) {
    case WM_NCCREATE: {
      auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
      SetWindowLongPtrW(wnd, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
      return DefWindowProcW(wnd, msg, wparam, lparam);
    }
    case WM_NCDESTROY:
#ifndef NDEBUG
      RemovePropW(wnd, L"AutoInputPageVersion");
#endif
      if (self && self->wnd_ == wnd) {
        self->CancelPress();
        self->voice_.Hide();
        self->emoji_.Hide();
        self->symbol_.Hide();
        self->stroke_.Hide();
        self->ai_.Hide();
        self->visible_ = false;
        self->restore_candidate_ = false;
        self->version_ = 0;
        self->wnd_ = nullptr;
        self->tooltip_ = nullptr;  // Separately owned by the disappearing popup.
      }
      SetWindowLongPtrW(wnd, GWLP_USERDATA, 0);
      break;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(wnd, &ps);
      if (self) self->Paint(dc);
      EndPaint(wnd, &ps);
      return 0;
    }
    case WM_PRINTCLIENT: {
      // Lets the fixture (and any host that prints the window) render the real
      // paint path into a bitmap, so pixels and click rects share one source.
      if (self) self->Paint(reinterpret_cast<HDC>(wparam));
      return 0;
    }
    case WM_LBUTTONUP: {
      const POINTS pts = MAKEPOINTS(lparam);
      if (self) self->OnClick(POINT{pts.x, pts.y});
      return 0;
    }
    case WM_LBUTTONDOWN: {
      const POINTS pts = MAKEPOINTS(lparam);
      if (self) self->OnPress(POINT{pts.x, pts.y});
      return 0;
    }
    case WM_CANCELMODE:
      if (self) self->CancelPress();
      break;
    case WM_CAPTURECHANGED:
      if (self && self->owns_press_capture_ && reinterpret_cast<HWND>(lparam) != wnd)
        self->CancelPress();
      break;
    case WM_MOUSEWHEEL:
      if (self && self->stroke_.visible()) {
        self->stroke_.OnWheel(GET_WHEEL_DELTA_WPARAM(wparam));
        return 0;
      }
      if (self && self->voice_.visible()) {
        self->voice_.Scroll(GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? -1 : 1);
        InvalidateRect(wnd, nullptr, FALSE);
        return 0;
      }
      if (self && self->emoji_.visible()) {
        self->emoji_.OnWheel(GET_WHEEL_DELTA_WPARAM(wparam));
        return 0;
      }
      if (self && self->symbol_.visible()) {
        self->symbol_.OnWheel(GET_WHEEL_DELTA_WPARAM(wparam));
        return 0;
      }
      if (self && self->ai_.visible()) {
        self->ai_.Scroll(GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? -1 : 1);
        InvalidateRect(wnd, nullptr, FALSE);
        return 0;
      }
      break;
    case WM_NOTIFY:
      if (self && reinterpret_cast<NMHDR*>(lparam)->code == TTN_GETDISPINFOW) {
        auto* tip = reinterpret_cast<NMTTDISPINFOW*>(lparam);
        if (tip->hdr.idFrom == 1) tip->lpszText = self->segment_label_.data();
        if (tip->hdr.idFrom == 2) tip->lpszText = kForgetLabel;
        if (tip->hdr.idFrom == 3) tip->lpszText = kEmojiLabel;
        if (tip->hdr.idFrom == 4) tip->lpszText = kSymbolLabel;
        if (tip->hdr.idFrom == 5) tip->lpszText = kVoiceLabel;
        if (tip->hdr.idFrom == 6) tip->lpszText = kAiLabel;
        return 0;
      }
      break;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;  // never steal editor focus
    case WM_TIMER:
      if (self && wparam == kVoiceTimer && self->voice_.visible()) {
        if (self->voice_check_) self->voice_check_();
        if (!self->voice_.visible()) return 0;
        self->voice_.Poll();
        if (self->voice_.visible()) {
          SetPropW(wnd, L"AutoInputVoiceState",
                   reinterpret_cast<HANDLE>(static_cast<INT_PTR>(
                       static_cast<int>(self->voice_.state()))));
        } else {
          RemovePropW(wnd, L"AutoInputVoiceState");
        }
        InvalidateRect(wnd, nullptr, FALSE);
        return 0;
      }
      if (self && wparam == kAiTimer && self->ai_.visible()) {
        if (self->ai_check_) self->ai_check_();
        if (self->ai_.visible()) InvalidateRect(wnd, nullptr, FALSE);
        return 0;
      }
      if (wparam == kPostInputTimer) {
        KillTimer(wnd, wparam);
        const bool force = self && self->refresh_even_if_visible_;
        if (self) self->refresh_even_if_visible_ = false;
        if (self && (force || !self->PanelVisible()) && self->refresh_)
          self->refresh_();
        return 0;
      }
      if (self && wparam == kRepositionTimer && self->visible_ &&
          !self->PanelVisible() && self->refresh_)
        self->refresh_();
      return 0;
    case WM_DPICHANGED:
      InvalidateRect(wnd, nullptr, TRUE);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(wnd, msg, wparam, lparam);
}
