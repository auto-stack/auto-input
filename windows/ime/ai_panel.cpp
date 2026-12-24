#include "ai_panel.h"

#include <algorithm>

namespace autoime {
namespace {

int Scale(int v, UINT dpi) { return MulDiv(v, static_cast<int>(dpi ? dpi : 96), 96); }

COLORREF ColorBg() { return RGB(0xFF, 0xFF, 0xFF); }
COLORREF ColorBorder() { return RGB(0xB9, 0xCC, 0xEA); }
COLORREF ColorText() { return RGB(0x18, 0x25, 0x36); }
COLORREF ColorDetail() { return RGB(0x59, 0x6B, 0x80); }
COLORREF ColorAccent() { return RGB(0x26, 0x63, 0xE8); }

void DrawButton(HDC dc, const RECT& r, const wchar_t* label, bool enabled,
                bool highlight, HFONT font, UINT dpi) {
  if (IsRectEmpty(&r)) return;
  HBRUSH fill = CreateSolidBrush(enabled ? (highlight ? ColorAccent() : RGB(0xEC, 0xF2, 0xFE)) : RGB(0xEE, 0xF1, 0xF6));
  RECT tmp = r;
  InflateRect(&tmp, -1, -1);
  FillRect(dc, &tmp, fill);
  DeleteObject(fill);
  FrameRect(dc, &r, reinterpret_cast<HBRUSH>(GetStockObject(LTGRAY_BRUSH)));
  SelectObject(dc, font);
  SetBkMode(dc, TRANSPARENT);
  SetTextColor(dc, enabled ? (highlight ? RGB(255, 255, 255) : ColorAccent()) : RGB(0x99, 0xA6, 0xB8));
  DrawTextW(dc, label, -1, const_cast<RECT*>(&r), DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  (void)dpi;
}
}  // namespace

AiPanelLayout ComputeAiPanelLayout(const RECT& body, UINT dpi) {
  AiPanelLayout out;
  RECT b = body;
  InflateRect(&b, -Scale(12, dpi), -Scale(8, dpi));
  if (b.right - b.left < Scale(80, dpi)) b.right = b.left + Scale(80, dpi);
  const int w = b.right - b.left;
  const int gap = Scale(5, dpi);

  int y = b.top;
  const int loc_w = (std::min)(Scale(112, dpi), w / 3);
  out.location_button = {b.right - loc_w, y, b.right, y + Scale(23, dpi)};
  out.location_text = {b.left, y, out.location_button.left - gap, y + Scale(22, dpi)};
  if (out.location_text.right < b.left) out.location_text.right = b.left;
  y += Scale(27, dpi);

  const int btn_gap = Scale(4, dpi);
  const int six_total = w - btn_gap * 5;
  int bx = b.left;
  for (int i = 0; i < 6; ++i) {
    const int bw = six_total > 0 ? six_total / 6 : 0;
    out.action[i] = {bx, y, bx + bw, y + Scale(28, dpi)};
    bx += bw + btn_gap;
  }
  if (bx - btn_gap < b.right) out.action[5].right = b.right;
  y += Scale(34, dpi);

  const int footer_h = Scale(28, dpi);
  const int input_h = Scale(62, dpi);
  const int bottom_limit = b.bottom - footer_h - gap;
  out.input = {b.left, y, b.right, y + input_h};
  out.result = {b.left, out.input.bottom + gap, b.right, bottom_limit};
  if (out.result.bottom < out.result.top + Scale(20, dpi))
    out.result.bottom = out.result.top + Scale(20, dpi);
  y = bottom_limit + gap;

  // Footer: hint/status on the left, up to 4 command buttons on the right.
  const int cmd_h = Scale(26, dpi);
  const int btn_w = (std::max)(Scale(64, dpi), (w * 2 / 5) / 4);
  const int cmd_right = b.right;
  out.cancel = {cmd_right - btn_w, y, cmd_right, y + cmd_h};
  out.copy = {out.cancel.left - gap - btn_w, y, out.cancel.left - gap, y + cmd_h};
  out.insert = {out.copy.left - gap - btn_w, y, out.copy.left - gap, y + cmd_h};
  out.accept = {out.insert.left - gap - btn_w, y, out.insert.left - gap, y + cmd_h};
  if (out.accept.left < b.left) {
    const int avail = (std::max)(w - gap * 3, 0);
    const int unit = avail / 4;
    int x = b.left;
    RECT* row[4] = {&out.accept, &out.insert, &out.copy, &out.cancel};
    for (RECT* r : row) {
      *r = {x, y, x + unit, y + cmd_h};
      x += unit + gap;
    }
    out.cancel.right = cmd_right;
  }
  out.footer_hint = {b.left, y, out.accept.left - gap, y + cmd_h};
  if (out.footer_hint.right < b.left) out.footer_hint.right = b.left;
  return out;
}

void AiPanel::Hide() {
  state_ = State::Hidden;
  input_.clear();
  result_.clear();
  diff_display_.clear();
  has_diff_display_ = false;
  status_.clear();
  ime_preedit_.clear();
  ime_candidates_.clear();
  pressed_hit_ = HitNone;
  page_ = 0;
  pages_ = 1;
}

void AiPanel::Begin(AiSource source, const std::wstring& input,
                    AiLocation location, const std::wstring& source_label) {
  Hide();
  source_ = source;
  input_ = input;
  input_cursor_ = input_.size();
  location_ = location;
  source_label_ = source_label;
  focus_input_ = source == AiSource::kQuestion;
  state_ = State::Ready;
  location_text_ = location == AiLocation::kLocal
                       ? L"处理位置：本地（Ctrl+L 切换位置）"
                       : L"处理位置：远程（用户已许可，Ctrl+L 切换）";
  status_ = source == AiSource::kQuestion
                ? L"选择动作或输入问题；打开不发送请求"
                : (source == AiSource::kVoicePreview
                       ? L"按 7 或「整理(7)」整理当前定稿；打开不发送，Esc 返回语音预览"
                       : L"选择下方动作后发送；打开与预览不上屏");
  ClearImePreview();
}

void AiPanel::SetSourceInput(const std::wstring& input) {
  input_ = input;
  input_cursor_ = input_.size();
}

void AiPanel::SetLocation(AiLocation location, const std::wstring& location_text) {
  location_ = location;
  if (!location_text.empty()) location_text_ = location_text;
}

void AiPanel::SetStatus(const std::wstring& status) {
  status_ = status;
}

void AiPanel::SetReadyStatus(const std::wstring& status) {
  if (!visible()) return;
  state_ = State::Ready;
  result_.clear();
  diff_display_.clear();
  has_diff_display_ = false;
  pages_ = 1;
  page_ = 0;
  status_ = status;
}

void AiPanel::SetDiffDisplay(const std::wstring& text) {
  diff_display_ = text;
  has_diff_display_ = !text.empty();
}

void AiPanel::ShowRunning(const std::wstring& location_text) {
  state_ = State::Running;
  result_.clear();
  diff_display_.clear();
  has_diff_display_ = false;
  pages_ = 1;
  page_ = 0;
  if (!location_text.empty()) location_text_ = location_text;
  status_ = L"正在处理… Esc 取消请求并保留原稿";
}

void AiPanel::ShowResult(const std::wstring& text, const std::wstring& location_text) {
  state_ = State::Preview;
  result_ = text;
  diff_display_.clear();
  has_diff_display_ = false;
  page_ = 0;
  if (!location_text.empty()) location_text_ = location_text;
  status_ = source_ == AiSource::kVoicePreview
                ? L"Enter 回填语音预览（不直接上屏）   Esc 返回原预览"
                : L"";
  if (source_ == AiSource::kQuestion) {
    status_ = L"回答默认只读：Enter/复制 仅复制，Ctrl+Enter 才插入，Esc 放弃";
  } else if (source_ != AiSource::kVoicePreview) {
    status_ = L"Enter 采用一次   Ctrl+C 复制   Esc 恢复原稿";
  }
}

void AiPanel::ShowError(const std::wstring& message) {
  state_ = State::Error;
  result_.clear();
  diff_display_.clear();
  has_diff_display_ = false;
  status_ = message;
}

void AiPanel::SetImePreview(const std::wstring& preedit, int preedit_cursor,
                            const std::vector<std::wstring>& candidates,
                            int highlighted) {
  ime_preedit_ = preedit;
  ime_cursor_ = preedit_cursor;
  ime_candidates_ = candidates;
  ime_highlighted_ = highlighted;
}

void AiPanel::ClearImePreview() {
  ime_preedit_.clear();
  ime_cursor_ = 0;
  ime_candidates_.clear();
  ime_highlighted_ = 0;
}

void AiPanel::InsertText(const std::wstring& text) {
  if (source_ == AiSource::kVoicePreview || text.empty()) return;
  if (input_.size() + text.size() > 32768) return;
  if (input_cursor_ > input_.size()) input_cursor_ = input_.size();
  input_.insert(input_cursor_, text);
  input_cursor_ += text.size();
  if (edit_cb_) edit_cb_();
}

void AiPanel::Backspace() {
  if (source_ == AiSource::kVoicePreview) return;
  if (input_cursor_ == 0 || input_.empty()) return;
  if (input_cursor_ > input_.size()) input_cursor_ = input_.size();
  size_t at = input_cursor_ - 1;
  if (at > 0 && input_[at] >= 0xDC00 && input_[at] <= 0xDFFF &&
      input_[at - 1] >= 0xD800 && input_[at - 1] <= 0xDBFF) {
    --at;
  }
  input_.erase(at, input_cursor_ - at);
  input_cursor_ = at;
  if (edit_cb_) edit_cb_();
}

void AiPanel::Scroll(int direction) {
  page_ = std::clamp(page_ + direction, 0, pages_ - 1);
}

void AiPanel::ActivateHit(int hit) {
  if (!visible()) return;
  if (hit >= HitAction0 && hit < HitAction0 + static_cast<int>(kAiActionCount)) {
    if (action_cb_) action_cb_(static_cast<AiAction>(hit - HitAction0));
    return;
  }
  switch (hit) {
    case HitAccept: if (accept_cb_) accept_cb_(); break;
    case HitInsert:
      if (source_ == AiSource::kQuestion && insert_cb_) insert_cb_();
      break;
    case HitCopy: if (copy_cb_) copy_cb_(); break;
    case HitCancel: if (cancel_cb_) cancel_cb_(); break;
    case HitLocation: if (location_cb_) location_cb_(); break;
    case HitTidy:
      if (source_ == AiSource::kVoicePreview && state_ != State::Running && action_cb_)
        action_cb_(AiAction::kVoiceTidy);
      break;
    case HitInput:
      if (source_ == AiSource::kVoicePreview) {
        focus_input_ = false;
        break;
      }
      focus_input_ = !focus_input_;
      if (focus_cb_) focus_cb_(focus_input_);
      break;
    default: break;
  }
}

bool AiPanel::HandleKey(const KeyEvent& key, bool apply) {
  if (!visible()) return false;
  const bool plain = !key.mods.shift && !key.mods.ctrl && !key.mods.alt && !key.mods.win;
  if (plain && key.vk == VK_ESCAPE) {
    if (apply && !key.repeat) ActivateHit(HitCancel);
    return true;
  }
  if (key.vk == VK_RETURN && key.mods.ctrl && !key.mods.alt && !key.mods.win && !key.mods.shift) {
    if (apply && !key.repeat) ActivateHit(HitInsert);
    return true;
  }
  if (plain && key.vk == VK_RETURN) {
    if (apply && !key.repeat) ActivateHit(HitAccept);
    return true;
  }
  if (key.vk == 'L' && key.mods.ctrl && !key.mods.alt && !key.mods.win && !key.mods.shift) {
    if (apply && !key.repeat) ActivateHit(HitLocation);
    return true;
  }
  if (key.vk == 'C' && key.mods.ctrl && !key.mods.alt && !key.mods.win) {
    if (apply && !key.repeat) ActivateHit(HitCopy);
    return true;
  }
  if (plain && key.vk == VK_TAB) {
    if (apply && !key.repeat) ActivateHit(HitInput);
    return true;
  }
  if (plain && (key.vk == VK_UP || key.vk == VK_DOWN)) {
    if (apply && !key.repeat) Scroll(key.vk == VK_UP ? -1 : 1);
    return true;
  }
  if (plain && focus_input_ && key.vk == VK_BACK) {
    if (apply && !key.repeat) Backspace();
    return true;
  }
  if (plain && !focus_input_ && key.vk >= '1' && key.vk <= '6') {
    if (apply && !key.repeat) ActivateHit(HitAction0 + static_cast<int>(key.vk - '1'));
    return true;
  }
  if (plain && !focus_input_ && key.vk == '7' && source_ == AiSource::kVoicePreview) {
    if (apply && !key.repeat) ActivateHit(HitTidy);
    return true;
  }
  return false;
}

int AiPanel::HitTest(POINT pt) const {
  if (!IsRectEmpty(&layout_.tidy) && PtInRect(&layout_.tidy, pt)) return HitTidy;
  if (PtInRect(&layout_.location_button, pt)) return HitLocation;
  for (int i = 0; i < 6; ++i)
    if (PtInRect(&layout_.action[i], pt)) return HitAction0 + i;
  if (PtInRect(&layout_.accept, pt)) return HitAccept;
  if (source_ == AiSource::kQuestion && PtInRect(&layout_.insert, pt)) return HitInsert;
  if (PtInRect(&layout_.copy, pt)) return HitCopy;
  if (PtInRect(&layout_.cancel, pt)) return HitCancel;
  if (PtInRect(&layout_.input, pt)) return HitInput;
  return HitNone;
}

void AiPanel::Layout(const RECT& body, UINT dpi) {
  layout_ = ComputeAiPanelLayout(body, dpi);
  if (source_ == AiSource::kVoicePreview) {
    const int bw = Scale(78, dpi ? dpi : 96);
    const int gap = Scale(5, dpi ? dpi : 96);
    const int right = layout_.location_button.left - gap;
    layout_.tidy = {right - bw, layout_.location_text.top, right, layout_.location_text.bottom};
    layout_.location_text.right = layout_.tidy.left - gap;
    if (layout_.location_text.right < layout_.location_text.left)
      layout_.location_text.right = layout_.location_text.left;
  }
}

bool AiPanel::OnPress(POINT pt) {
  pressed_hit_ = HitTest(pt);
  return pressed_hit_ != HitNone;
}

void AiPanel::OnRelease(POINT pt) {
  const int pressed = pressed_hit_;
  pressed_hit_ = HitNone;
  if (pressed != HitNone && HitTest(pt) == pressed) ActivateHit(pressed);
}

void AiPanel::Paint(HDC dc, const RECT& body, HFONT font, HFONT detail, UINT dpi) {
  Layout(body, dpi);
  SetBkMode(dc, TRANSPARENT);

  SelectObject(dc, detail);
  SetTextColor(dc, ColorDetail());
  DrawTextW(dc, location_text_.c_str(), -1, &layout_.location_text,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  DrawButton(dc, layout_.location_button,
             location_ == AiLocation::kLocal ? L"位置：本地" : L"位置：远程", true, false, detail, dpi);

  for (int i = 0; i < 6; ++i) {
    DrawButton(dc, layout_.action[i], AiActionLabel(static_cast<AiAction>(i)), true, false, font, dpi);
  }
  if (!IsRectEmpty(&layout_.tidy))
    DrawButton(dc, layout_.tidy, L"整理(7)", state_ != State::Running, true, detail, dpi);

  {
    HBRUSH fill = CreateSolidBrush(ColorBg());
    RECT box = layout_.input;
    InflateRect(&box, -1, -1);
    FillRect(dc, &box, fill);
    DeleteObject(fill);
    HBRUSH border = CreateSolidBrush(focus_input_ ? ColorAccent() : ColorBorder());
    FrameRect(dc, &layout_.input, border);
    DeleteObject(border);
  }

  RECT text_r = layout_.input;
  InflateRect(&text_r, -Scale(8, dpi), -Scale(5, dpi));
  SelectObject(dc, font);
  SetTextColor(dc, ColorText());
  const std::wstring shown = input_.empty() && !focus_input_ ? L"（空输入，可选动作提问）" : input_;
  RECT input_line = text_r;
  input_line.bottom = input_line.top + Scale(24, dpi);
  DrawTextW(dc, shown.c_str(), -1, &input_line, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

  SelectObject(dc, detail);
  if (!ime_preedit_.empty()) {
    std::wstring ime_line = ime_preedit_ + L"  ";
    for (size_t i = 0; i < ime_candidates_.size() && i < 5; ++i) {
      ime_line += std::to_wstring(i + 1) + L"." + ime_candidates_[i] + L"  ";
    }
    SetTextColor(dc, ColorAccent());
    RECT ime_rect = text_r;
    ime_rect.top = input_line.bottom;
    ime_rect.bottom = text_r.bottom;
    DrawTextW(dc, ime_line.c_str(), -1, &ime_rect, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  } else if (focus_input_) {
    SetTextColor(dc, ColorDetail());
    RECT hint_rect = text_r;
    hint_rect.top = input_line.bottom;
    hint_rect.bottom = text_r.bottom;
    DrawTextW(dc, L"独立拼音会话（不写入编辑器）", -1, &hint_rect, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);
  }

  const std::wstring& shown_result = has_diff_display_ ? diff_display_ : result_;
  if (!shown_result.empty()) {
    RECT result_r = layout_.result;
    TEXTMETRICW tm{};
    SelectObject(dc, font);
    GetTextMetricsW(dc, &tm);
    const int line_h = (std::max)(1L, tm.tmHeight);
    const int visible_h = (std::max)(static_cast<int>(line_h), static_cast<int>(result_r.bottom - result_r.top));
    const int page_step = (visible_h / line_h) * line_h;
    RECT measure = result_r;
    measure.bottom = measure.top + 32768;
    constexpr UINT flags = DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL;
    DrawTextW(dc, shown_result.c_str(), -1, &measure, flags | DT_CALCRECT);
    pages_ = (std::max)(1, static_cast<int>((measure.bottom - measure.top + page_step - 1) / page_step));
    page_ = (std::min)(page_, pages_ - 1);
    SelectObject(dc, font);
    SetTextColor(dc, ColorText());
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, result_r.left, result_r.top, result_r.right, result_r.top + page_step);
    result_r.top -= page_ * page_step;
    DrawTextW(dc, shown_result.c_str(), -1, &result_r, flags);
    RestoreDC(dc, saved);
  } else {
    SelectObject(dc, detail);
    SetTextColor(dc, ColorDetail());
    RECT r = layout_.result;
    DrawTextW(dc, state_ == State::Running ? L"等待模型返回…" : L"建议结果将显示在这里", -1, &r,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
  }

  // Bottom row: status text on the left, action buttons on the right.
  RECT accept_r = layout_.accept;
  DrawButton(dc, accept_r, source_ == AiSource::kQuestion ? L"复制答案(Enter)" : L"采用(Enter)", true, true, detail, dpi);
  if (source_ == AiSource::kQuestion)
    DrawButton(dc, layout_.insert, L"插入(Ctrl+Enter)", !result_.empty(), false, detail, dpi);
  DrawButton(dc, layout_.copy, L"复制(Ctrl+C)", true, false, detail, dpi);
  DrawButton(dc, layout_.cancel, L"取消(Esc)", true, false, detail, dpi);

  SelectObject(dc, detail);
  SetTextColor(dc, ColorDetail());
  std::wstring hint = status_;
  if (pages_ > 1) {
    hint += L"  [" + std::to_wstring(page_ + 1) + L"/" + std::to_wstring(pages_) + L"]";
  }
  RECT hint_r = layout_.accept;
  // Place status above buttons if space is tight, else to their left.
  if (layout_.footer_hint.right - layout_.footer_hint.left >= Scale(120, dpi)) {
    DrawTextW(dc, hint.c_str(), -1, &layout_.footer_hint, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  } else {
    RECT above = layout_.result;
    above.top = above.bottom - Scale(20, dpi);
    DrawTextW(dc, hint.c_str(), -1, &above, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
  }
}

}  // namespace autoime
