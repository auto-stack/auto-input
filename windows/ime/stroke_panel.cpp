#include "stroke_panel.h"

#include <algorithm>

namespace autoime {
namespace {
constexpr char kCodes[] = "hspnz";
constexpr wchar_t kGlyphs[] = L"一丨丿丶乙";
constexpr const wchar_t* kNames[] = {L"横", L"竖", L"撇", L"点/捺", L"折"};
constexpr COLORREF kInk = RGB(24, 37, 54);
constexpr COLORREF kBlue = RGB(38, 99, 232);
constexpr COLORREF kMuted = RGB(76, 93, 118);
constexpr COLORREF kPaper = RGB(255, 255, 255);
constexpr COLORREF kDisabled = RGB(202, 218, 240);

int Scale(int dip, UINT dpi) { return MulDiv(dip, static_cast<int>(dpi ? dpi : 96), 96); }

void Fill(HDC dc, RECT r, COLORREF color) {
  SetDCBrushColor(dc, color);
  FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void Label(HDC dc, HFONT font, RECT r, const std::wstring& text, COLORREF color,
           UINT align = DT_CENTER) {
  SelectObject(dc, font);
  SetTextColor(dc, color);
  DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &r,
            DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | align);
}

// A valid owner result is one complete UTF-16 scalar, including Extension B.
bool OneCharacter(const std::wstring& item) {
  return (item.size() == 1 && item[0] >= 0x3000 &&
          (item[0] < 0xd800 || item[0] > 0xdfff)) ||
         (item.size() == 2 && IS_HIGH_SURROGATE(item[0]) && IS_LOW_SURROGATE(item[1]));
}
}  // namespace

RECT StrokePanel::Bounds(const RECT& caret, const RECT& work, UINT dpi) {
  const LONG width = (std::min)(work.right - work.left, static_cast<LONG>(Scale(396, dpi)));
  const LONG height = (std::min)(work.bottom - work.top, static_cast<LONG>(Scale(224, dpi)));
  // Do not show a panel if the five named controls cannot be distinguished.
  if (width < Scale(280, dpi) || height < Scale(190, dpi)) return {};
  const LONG x = std::clamp(caret.left, work.left, work.right - width);
  const int gap = Scale(3, dpi);
  LONG y = caret.bottom + gap;
  if (y + height > work.bottom) y = caret.top - gap - height;
  y = std::clamp(y, work.top, work.bottom - height);
  return {x, y, x + width, y + height};
}

void StrokePanel::Show(HWND window, const RECT& client, UINT dpi) {
  Hide();
  window_ = window;
  dpi_ = dpi;
  submitted_ = false;
  const int gap = Scale(3, dpi);
  const LONG left = client.left + Scale(10, dpi);
  const LONG right = client.right - Scale(10, dpi);
  const LONG width = right - left;
  const auto y = [&](int pct) { return client.top + (client.bottom - client.top) * pct / 100; };
  const int action_width = Scale(46, dpi);
  auto& l = layout_;
  l.title = {left, y(2), right - action_width, y(17)};
  l.close = {right - action_width, y(3), right, y(16)};
  l.sequence = {left, y(18), right - 2 * (action_width + gap), y(34)};
  l.back = {l.sequence.right + gap, y(18), right - action_width - gap, y(34)};
  l.clear = {right - action_width, y(18), right, y(34)};
  l.results = {left, y(60), right, y(81)};
  for (int i = 0; i < 5; ++i) {
    const LONG x1 = left + (width + gap) * i / 5;
    const LONG x2 = left + (width + gap) * (i + 1) / 5 - gap;
    l.keys[i] = {x1, y(36), x2, y(58)};
    l.items[i] = {x1, l.results.top, x2, l.results.bottom};
  }
  l.previous = {left, y(83), left + width / 4, y(97)};
  l.next = {right - width / 4, y(83), right, y(97)};
  l.page = {l.previous.right, y(83), l.next.left, y(97)};
  Changed();
}

void StrokePanel::Hide() {
  window_ = nullptr;
  focus_ = {Group::kInput};
  code_.clear();
  ClearResults(Status::kEmpty);
}

void StrokePanel::Changed() {
  ++version_;
  CancelPress();
  if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void StrokePanel::ClearResults(Status status) {
  status_ = status;
  page_ = 0;
  selection_ = 0;
  more_ = false;
  items_.clear();
  Changed();
}

void StrokePanel::Refresh(uint32_t page) {
  ClearResults(Status::kEmpty);
  if (code_.empty()) return;
  const auto version = version_;
  const auto query = code_;
  std::vector<std::wstring> results;
  bool more = false;
  const bool ok = lookup_ && lookup_(query, page, &results, &more);
  // A synchronous owner call can re-enter TSF and close or replace the picker.
  if (!visible() || version_ != version) return;
  if (!ok || results.size() > kOfflineLookupPageSize ||
      (more && results.size() != kOfflineLookupPageSize) ||
      !std::all_of(results.begin(), results.end(), OneCharacter)) {
    ClearResults(Status::kUnavailable);
    return;
  }
  items_ = std::move(results);
  page_ = page;
  more_ = more;
  status_ = items_.empty() ? Status::kNoMatch : Status::kResults;
  Changed();
}

void StrokePanel::ChangePage(int direction) {
  if (direction < 0 && page_ > 0) Refresh(page_ - 1);
  else if (direction > 0 && more_) Refresh(page_ + 1);
  else return;
  focus_ = {Group::kItems};
}

void StrokePanel::Move(int direction) {
  if (focus_.group == Group::kInput || focus_.group == Group::kItems) {
    if (items_.empty()) return;
    selection_ = std::clamp(selection_ + direction, 0, static_cast<int>(items_.size()) - 1);
    focus_ = {Group::kItems};
  } else {
    const int count = focus_.group == Group::kKeys ? 5 : 2;
    focus_.index = (focus_.index + direction + count) % count;
  }
  Changed();
}

void StrokePanel::Commit(int index) {
  if (submitted_ || !submit_ || index < 0 || static_cast<size_t>(index) >= items_.size())
    return;
  submitted_ = true;
  Changed();
  submit_(items_[index]);  // by value before a callback can destroy the current page
}

void StrokePanel::Activate(Target target) {
  switch (target.group) {
    case Group::kKeys:
      if (code_.size() == kOfflineLookupMaxCodeLength) {
        ClearResults(Status::kTooLong);
        return;
      }
      code_.push_back(kCodes[target.index]);
      Refresh(0);
      break;
    case Group::kEdit:
      if (target.index) code_.clear();
      else if (!code_.empty()) code_.pop_back();
      Refresh(0);
      break;
    case Group::kItems: Commit(target.index); break;
    case Group::kPages: ChangePage(target.index ? 1 : -1); break;
    case Group::kClose: if (cancel_) cancel_(); break;
    case Group::kInput:
      focus_ = {Group::kInput};
      Changed();
      break;
    default: break;
  }
}

bool StrokePanel::HandleKey(const KeyEvent& key, bool apply) {
  if (!visible() || key.mods.ctrl || key.mods.alt || key.mods.win) return false;
  const WPARAM vk = key.vk;
  const bool printable = (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') ||
      (vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) || (vk >= VK_OEM_1 && vk <= VK_OEM_3) ||
      (vk >= VK_OEM_4 && vk <= VK_OEM_8) || vk == VK_SPACE;
  if (!printable && vk != VK_ESCAPE && vk != VK_RETURN && vk != VK_TAB &&
      vk != VK_BACK && vk != VK_DELETE && vk != VK_NEXT && vk != VK_PRIOR &&
      vk != VK_LEFT && vk != VK_RIGHT && vk != VK_UP && vk != VK_DOWN)
    return false;
  if (!apply || submitted_ || (key.repeat && (vk == VK_RETURN || vk == VK_ESCAPE))) return true;
  CancelPress();
  switch (vk) {
    case VK_ESCAPE: Activate({Group::kClose}); break;
    case VK_RETURN:
      if (focus_.group == Group::kInput || focus_.group == Group::kItems) Commit(selection_);
      else Activate(focus_);
      break;
    case VK_TAB: {
      constexpr int groups = static_cast<int>(Group::kClose);
      const int next = (static_cast<int>(focus_.group) + (key.mods.shift ? -1 : 1) + groups) % groups;
      focus_ = {static_cast<Group>(next)};
      Changed();
      break;
    }
    case VK_LEFT: case VK_UP: Move(-1); break;
    case VK_RIGHT: case VK_DOWN: Move(1); break;
    case VK_PRIOR: case VK_NEXT: ChangePage(vk == VK_PRIOR ? -1 : 1); break;
    case VK_BACK: case VK_DELETE:
      focus_ = {Group::kInput};
      Activate({Group::kEdit, vk == VK_DELETE ? 1 : 0});
      break;
    default: {
      focus_ = {Group::kInput};
      const size_t index = vk >= 'A' && vk <= 'Z'
          ? std::string_view(kCodes).find(static_cast<char>(vk - 'A' + 'a'))
          : std::string_view::npos;
      if (index == std::string_view::npos) ClearResults(Status::kInvalid);
      else Activate({Group::kKeys, static_cast<int>(index)});
      break;
    }
  }
  return true;
}

StrokePanel::Target StrokePanel::Hit(POINT point) const {
  const auto& l = layout_;
  if (PtInRect(&l.close, point)) return {Group::kClose};
  if (PtInRect(&l.sequence, point)) return {Group::kInput};
  if (PtInRect(&l.back, point)) return {Group::kEdit, 0};
  if (PtInRect(&l.clear, point)) return {Group::kEdit, 1};
  if (PtInRect(&l.previous, point) && page_) return {Group::kPages, 0};
  if (PtInRect(&l.next, point) && more_) return {Group::kPages, 1};
  for (int i = 0; i < 5; ++i) {
    if (PtInRect(&l.keys[i], point)) return {Group::kKeys, i};
    if (static_cast<size_t>(i) < items_.size() && PtInRect(&l.items[i], point))
      return {Group::kItems, i};
  }
  return {};
}

bool StrokePanel::OnPress(POINT point) {
  if (!visible() || submitted_) return false;
  press_ = {Hit(point), version_};
  return press_.target.group != Group::kNone;
}

void StrokePanel::OnRelease(POINT point) {
  const auto press = std::exchange(press_, Press{});
  if (!visible() || submitted_ || press.version != version_) return;
  const Target target = Hit(point);
  if (press.target.group != target.group || press.target.index != target.index) return;
  focus_ = {Group::kInput};
  Activate(target);
}

void StrokePanel::OnWheel(int delta) {
  if (visible() && !submitted_ && delta) ChangePage(delta > 0 ? -1 : 1);
}

void StrokePanel::Paint(HDC dc) const {
  if (!visible()) return;
  const int state = SaveDC(dc);
  if (!state) return;
  const auto make_font = [&](int dip, int weight) {
    return CreateFontW(-Scale(dip, dpi_), 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
  };
  const HFONT body = make_font(14, FW_NORMAL);
  const HFONT heading = make_font(17, FW_SEMIBOLD);
  const HFONT han = make_font(23, FW_MEDIUM);
  SetBkMode(dc, TRANSPARENT);
  const auto& l = layout_;
  const auto frame = [&](RECT box, Group group, int index, bool active = false,
                         bool disabled = false) {
    const bool focused = focus_.group == group &&
        (group == Group::kItems ? selection_ == index : focus_.index == index);
    if (focused) {
      Fill(dc, box, kInk);
      InflateRect(&box, -Scale(2, dpi_), -Scale(2, dpi_));
    }
    Fill(dc, box, active ? kBlue : disabled ? kDisabled : kPaper);
  };
  Label(dc, heading, l.title, L"笔画查字", kInk, DT_LEFT);
  RECT hint = l.title;
  hint.left += Scale(78, dpi_);
  Label(dc, body, hint, L"点击或按字母键", kMuted, DT_LEFT);
  frame(l.close, Group::kClose, 0);
  Label(dc, body, l.close, L"关闭", kInk);
  frame(l.sequence, Group::kInput, 0);
  RECT seq = l.sequence;
  seq.left += Scale(6, dpi_);
  seq.right -= Scale(6, dpi_);
  std::wstring glyphs;
  for (const char c : code_) glyphs.push_back(kGlyphs[std::string_view(kCodes).find(c)]);
  const auto count = std::to_wstring(code_.size()) + L" 笔";
  const size_t slots = static_cast<size_t>((std::max)(3L,
      (seq.right - seq.left - Scale(50, dpi_)) / Scale(17, dpi_)));
  if (glyphs.size() > slots) glyphs = L"…" + glyphs.substr(glyphs.size() - slots + 1);
  Label(dc, heading, seq, glyphs.empty() ? L"输入笔画" : glyphs, kInk, DT_LEFT);
  Label(dc, body, seq, count, kMuted, DT_RIGHT);
  frame(l.back, Group::kEdit, 0);
  frame(l.clear, Group::kEdit, 1);
  Label(dc, body, l.back, L"删除", kInk);
  Label(dc, body, l.clear, L"清空", kInk);
  for (int i = 0; i < 5; ++i) {
    frame(l.keys[i], Group::kKeys, i);
    RECT top = l.keys[i], bottom = top;
    top.bottom = bottom.top = (top.top + top.bottom) / 2;
    Label(dc, body, top, kNames[i], kInk);
    Label(dc, body, bottom, std::wstring(1, kGlyphs[i]) + L"  " +
          static_cast<wchar_t>(kCodes[i] - 'a' + 'A'), kBlue);
  }
  const wchar_t* message = nullptr;
  switch (status_) {
    case Status::kEmpty: message = L"试试 竖、折、竖、折、横"; break;
    case Status::kNoMatch: message = L"没有整码匹配，继续输入或删除"; break;
    case Status::kInvalid: message = L"只接受 H、S、P、N、Z"; break;
    case Status::kTooLong: message = L"最多 64 笔，请删除或清空"; break;
    case Status::kUnavailable: message = L"离线笔画词典不可用"; break;
    case Status::kResults: break;
  }
  if (message) {
    frame(l.results, Group::kItems, 0);
    Label(dc, body, l.results, message, kMuted);
  }
  for (int i = 0; i < static_cast<int>(items_.size()); ++i) {
    const bool active = i == selection_;
    frame(l.items[i], Group::kItems, i, active);
    Label(dc, han, l.items[i], items_[i], active ? kPaper : kInk);
  }
  frame(l.previous, Group::kPages, 0, false, page_ == 0);
  frame(l.next, Group::kPages, 1, false, !more_);
  Label(dc, body, l.previous, L"上一页", page_ ? kBlue : kMuted);
  Label(dc, body, l.next, L"下一页", more_ ? kBlue : kMuted);
  Label(dc, body, l.page, items_.empty() ? L"Esc 取消" :
        L"第 " + std::to_wstring(page_ + 1) + L" 页 · 回车确认", kInk);
  RestoreDC(dc, state);
  DeleteObject(han);
  DeleteObject(heading);
  DeleteObject(body);
}

}  // namespace autoime
