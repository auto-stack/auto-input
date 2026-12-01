// AutoIME - native Win32 candidate window implementation (PLAN-069 T-03,
// PLAN-070 T-03/F4, PLAN-078 T-06: horizontal candidates, shared rects).
#include "candidate_window.h"

#include <algorithm>
#include <commctrl.h>

#include "diag.h"
#include "ime.h"

namespace {
constexpr wchar_t kWndClass[] = L"AutoIMECandidateWindow";
constexpr COLORREF kBackground = RGB(0xFA, 0xFC, 0xFF);
constexpr COLORREF kFrame = RGB(0xD9, 0xE3, 0xF1);
constexpr COLORREF kSelection = RGB(0x28, 0x65, 0xDC);
constexpr COLORREF kSelectedLabel = RGB(0xE2, 0xED, 0xFF);
constexpr COLORREF kText = RGB(0x18, 0x25, 0x36);
constexpr COLORREF kDetail = RGB(0x59, 0x6B, 0x80);
constexpr COLORREF kAction = RGB(0x28, 0x59, 0xA8);
constexpr COLORREF kActionBackground = RGB(0xE8, 0xF0, 0xFF);
constexpr UINT kRepositionTimer = 1;
constexpr UINT kPostInputTimer = 2;
constexpr UINT kRepositionMs = 250;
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
    SetWindowLongPtrW(wnd_, GWLP_HWNDPARENT,
                      reinterpret_cast<LONG_PTR>(owner));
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
      ? (snap.segment_local ? L"取消分词" : L"分词") : L"";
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
    std::wstring label =
        (i < snap.labels.size() && !snap.labels[i].empty())
            ? snap.labels[i]
            : std::to_wstring(i + 1);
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

  layout_ = ComputeCandidateLayout(item_sizes_, label_max, has_preedit_,
                                   preedit_w, metrics_, max_width, !segment_label_.empty(),
                                   show_forget_, static_cast<bool>(emoji_handler_));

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
  SetWindowPos(wnd_, HWND_TOPMOST, x, y, layout_.width, layout_.height,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
  // PLAN-078 follow-up: rounded popup corners (radius ~4 px, DPI scaled). The
  // window owns the region after SetWindowRgn.
  const int diameter = metrics_.corner_radius * 2;
  auto rounded_region = [&](const RECT& r) {
    return CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1,
                               diameter, diameter);
  };
  HRGN region = rounded_region(layout_.card);
  if (region && !IsRectEmpty(&layout_.toolbar)) {
    HRGN toolbar = rounded_region(layout_.toolbar);
    if (toolbar) {
      CombineRgn(region, region, toolbar, RGN_OR);
      DeleteObject(toolbar);
    }
  }
  if (region && !SetWindowRgn(wnd_, region, TRUE)) DeleteObject(region);
  UpdateTooltips();
  visible_ = true;
}

void CandidateWindow::Show(const RimeEngine::Snapshot& snap,
                           const RECT& caret) {
  if (!wnd_ || snap.candidates.empty()) {
    Hide();
    return;
  }
  version_ = snap.version;
  Layout(snap, caret);
  SetTimer(wnd_, kRepositionTimer, kRepositionMs, nullptr);
  InvalidateRect(wnd_, nullptr, TRUE);
}

void CandidateWindow::RefreshAfterInput() {
  if (wnd_) SetTimer(wnd_, kPostInputTimer, 16, nullptr);
}

void CandidateWindow::Hide() {
  if (wnd_) {
    KillTimer(wnd_, kRepositionTimer);
    KillTimer(wnd_, kPostInputTimer);
    if (visible_) ShowWindow(wnd_, SW_HIDE);
  }
  visible_ = false;
  pressed_version_ = 0;
}

void CandidateWindow::Paint(HDC dc) {
  const int border = metrics_.border;
  const int diameter = metrics_.corner_radius * 2;
  auto surface = [&](RECT rect) {
    if (IsRectEmpty(&rect)) return;
    FillRounded(dc, rect, diameter, kFrame);
    InflateRect(&rect, -border, -border);
    FillRounded(dc, rect, (std::max)(diameter - border * 2, 0), kBackground);
  };
  surface(layout_.card);
  surface(layout_.toolbar);
  SetBkMode(dc, TRANSPARENT);
  const HGDIOBJ old_font = SelectObject(dc, detail_font_);

  if (has_preedit_ && layout_.preedit.right > layout_.preedit.left) {
    RECT clip = layout_.preedit;
    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);
    const int text_y = clip.top + (metrics_.preedit_h - tm.tmHeight) / 2;
    int x = clip.left + metrics_.item_pad_x;
    auto draw_span = [&](int start, int end, COLORREF color) {
      if (start >= end) return;
      SetTextColor(dc, color);
      const wchar_t* text = preedit_.data() + start;
      ExtTextOutW(dc, x, text_y, ETO_CLIPPED, &clip, text, end - start, nullptr);
      SIZE width{};
      GetTextExtentPoint32W(dc, text, end - start, &width);
      x += width.cx;
    };
    draw_span(0, segment_prefix_end_, kText);
    const int local_start = (std::max)(segment_prefix_end_, segment_start_);
    const int local_end = (std::max)(local_start, segment_end_);
    draw_span(segment_prefix_end_, local_start, kDetail);
    draw_span(local_start, local_end, kAction);
    draw_span(local_end, static_cast<int>(preedit_.size()), kDetail);
  }

  const int item_diameter = metrics_.item_radius * 2;
  auto icon = [&](const RECT& button, MouseAction action, COLORREF color) {
    if (IsRectEmpty(&button)) return;
    if ((action == MouseAction::kSegment && segment_active_) ||
        action == MouseAction::kEmoji)
      FillRounded(dc, button, item_diameter, kActionBackground);
    const int x = (button.left + button.right) / 2;
    const int y = (button.top + button.bottom) / 2;
    const int r = Scale(8, font_dpi_);
    HPEN pen = CreatePen(PS_SOLID, Scale(2, font_dpi_), color);
    HGDIOBJ old_pen = SelectObject(dc, pen);
    HGDIOBJ old_brush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
    if (action == MouseAction::kSegment) {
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
  icon(layout_.segment_button, MouseAction::kSegment, segment_active_ ? kSelection : kText);
  icon(layout_.forget_button, MouseAction::kForget, kDetail);
  icon(layout_.emoji_button, MouseAction::kEmoji, kSelection);
  for (size_t i = 0; i < layout_.items.size() && i < items_.size(); ++i) {
    const RECT rect = layout_.items[i];
    const bool selected = static_cast<int>(i) == highlighted_;
    if (selected) FillRounded(dc, rect, item_diameter, kSelection);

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
  update(1, layout_.segment_button);
  update(2, layout_.forget_button);
  update(3, layout_.emoji_button);
}

void CandidateWindow::OnPress(POINT pt) {
  pressed_version_ = version_;
  pressed_index_ = HitTestCandidate(layout_, pt);
  if (PtInRect(&layout_.emoji_button, pt)) {
    pressed_action_ = MouseAction::kEmoji;
  } else if (PtInRect(&layout_.forget_button, pt)) {
    pressed_action_ = MouseAction::kForget;
  } else if (PtInRect(&layout_.segment_button, pt)) {
    pressed_action_ = MouseAction::kSegment;
  } else {
    pressed_action_ = pressed_index_ >= 0 ? MouseAction::kCandidate : MouseAction::kNone;
  }
}

void CandidateWindow::OnClick(POINT pt) {
  const uint64_t pressed = pressed_version_;
  pressed_version_ = 0;
  if (!pressed || pressed != version_) return;
  if (pressed_action_ == MouseAction::kEmoji && emoji_handler_ &&
      PtInRect(&layout_.emoji_button, pt)) {
    emoji_handler_(pressed);
  } else if (pressed_action_ == MouseAction::kForget && forget_handler_ &&
      PtInRect(&layout_.forget_button, pt)) {
    forget_handler_(highlighted_, pressed);
  } else if (pressed_action_ == MouseAction::kSegment && segment_handler_ &&
             PtInRect(&layout_.segment_button, pt)) {
    segment_handler_(pressed);
  } else if (pressed_action_ == MouseAction::kCandidate && handler_ &&
             pressed_index_ == HitTestCandidate(layout_, pt)) {
    diag::Event("candidate", "click");
    handler_(pressed_index_, pressed);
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
    case WM_NOTIFY:
      if (self && reinterpret_cast<NMHDR*>(lparam)->code == TTN_GETDISPINFOW) {
        auto* tip = reinterpret_cast<NMTTDISPINFOW*>(lparam);
        if (tip->hdr.idFrom == 1) tip->lpszText = self->segment_label_.data();
        if (tip->hdr.idFrom == 2) tip->lpszText = kForgetLabel;
        if (tip->hdr.idFrom == 3) tip->lpszText = self->emoji_tooltip_.data();
        return 0;
      }
      break;
    case WM_MOUSEACTIVATE:
      return MA_NOACTIVATE;  // never steal editor focus
    case WM_TIMER:
      if (wparam == kPostInputTimer) {
        KillTimer(wnd, wparam);
        if (self && self->refresh_) self->refresh_();
        return 0;
      }
      if (self && wparam == kRepositionTimer && self->visible_ &&
          self->refresh_)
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
