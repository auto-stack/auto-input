#include "symbol_panel.h"

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <string_view>
#include <unordered_set>

#include "offline_lookup.h"

namespace autoime {
namespace {

constexpr COLORREF kLine = RGB(173, 194, 224);
constexpr COLORREF kSoftLine = RGB(212, 224, 240);
constexpr COLORREF kCardBg = RGB(242, 246, 252);
constexpr COLORREF kRowCardBg = RGB(255, 255, 255);
constexpr COLORREF kText = RGB(24, 37, 54);
constexpr COLORREF kDetail = RGB(89, 107, 128);
constexpr COLORREF kBlue = RGB(38, 99, 232);
constexpr COLORREF kTint = RGB(232, 240, 255);
constexpr size_t kQueryLimit = 64;
constexpr SymbolEntry kCatalog[] = {
#include "../../shared/resources/symbol_catalog.inc"
};

int Relevance(std::wstring_view rest, std::wstring_view query) {
  int best = 0;
  while (!rest.empty()) {
    const size_t pipe = rest.find(L" | ");
    const auto word = rest.substr(0, pipe);
    if (word.size() >= query.size()) {
      if (_wcsnicmp(word.data(), query.data(), query.size()) == 0)
        best = (std::max)(best, word.size() == query.size() ? 3 : 2);
      for (size_t i = 1; best == 0 && i + query.size() <= word.size(); ++i) {
        if (_wcsnicmp(word.data() + i, query.data(), query.size()) == 0) best = 1;
      }
    }
    if (pipe == std::wstring_view::npos) break;
    rest.remove_prefix(pipe + 3);
  }
  return best;
}

std::wstring NormalizeQuery(std::wstring_view query) {
  if (!query.empty() && query.front() == L'/') query.remove_prefix(1);
  return std::wstring(query);
}

std::string AsciiCodeFromQuery(std::wstring_view query) {
  if (!query.empty() && query.front() == L'/') query.remove_prefix(1);
  if (query.empty() || query.size() > kOfflineLookupMaxCodeLength) return {};
  std::string code;
  code.reserve(query.size());
  for (wchar_t ch : query) {
    if ((ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z') ||
        (ch >= L'0' && ch <= L'9')) {
      code.push_back(static_cast<char>(ch));
    } else {
      return {};
    }
  }
  return code;
}

void Box(HDC dc, RECT r, COLORREF fill, COLORREF line, int radius) {
  HBRUSH brush = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, 1, line);
  auto old_brush = SelectObject(dc, brush);
  auto old_pen = SelectObject(dc, pen);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
  SelectObject(dc, old_pen);
  SelectObject(dc, old_brush);
  DeleteObject(pen);
  DeleteObject(brush);
}

void Label(HDC dc, const wchar_t* text, RECT rect, COLORREF color,
           UINT flags = DT_LEFT | DT_VCENTER) {
  SetTextColor(dc, color);
  DrawTextW(dc, text, -1, &rect, flags | DT_NOPREFIX | DT_SINGLELINE | DT_END_ELLIPSIS);
}

std::wstring ClipboardQuery(HWND owner) {
  if (!OpenClipboard(owner)) return {};
  HANDLE data = GetClipboardData(CF_UNICODETEXT);
  std::wstring result;
  if (data) {
    const auto* text = static_cast<const wchar_t*>(GlobalLock(data));
    if (text) {
      const size_t capacity = GlobalSize(data) / sizeof(wchar_t);
      for (size_t i = 0; i < (std::min)(capacity, kQueryLimit); ++i) {
        if (text[i] < L' ') break;
        result.push_back(text[i]);
      }
      GlobalUnlock(data);
    }
  }
  CloseClipboard();
  return result;
}

int RowNumberDigit(const KeyEvent& key) {
  if (key.mods.shift || key.mods.ctrl || key.mods.alt || key.mods.win) return -1;
  if (key.vk >= '1' && key.vk <= '6') return static_cast<int>(key.vk - '1');
  if (key.vk >= VK_NUMPAD1 && key.vk <= VK_NUMPAD6)
    return static_cast<int>(key.vk - VK_NUMPAD1);
  return -1;
}

}  // namespace

std::vector<SymbolResult> FindSymbols(int category, const std::wstring& raw_query,
                                      const std::vector<std::wstring>& extra) {
  const std::wstring query = NormalizeQuery(raw_query);
  std::vector<SymbolResult> buckets[5];
  std::unordered_set<std::wstring> seen;
  for (const auto& entry : kCatalog) {
    if (query.empty()) {
      if (entry.category == category) {
        buckets[0].push_back({entry.text, entry.name});
      }
      continue;
    }
    if (category != 0 && entry.category != category) continue;
    const int rank = entry.preferred && Relevance(entry.preferred, query) == 3
                         ? 4
                         : Relevance(entry.keywords, query);
    if (rank) {
      buckets[rank].push_back({entry.text, entry.name});
    }
  }

  std::vector<SymbolResult> found;
  for (int i = 4; i >= 0; --i) {
    for (auto& item : buckets[i]) {
      if (seen.insert(item.text).second) found.push_back(std::move(item));
    }
  }
  if (!query.empty()) {
    const std::wstring suffix = L"分类 · " + query;
    for (const auto& item : extra) {
      if (!item.empty() && seen.insert(item).second) {
        found.push_back({item, suffix});
      }
    }
  }
  return found;
}

SymbolPanel::~SymbolPanel() {
  if (font_) DeleteObject(font_);
  if (symbol_font_) DeleteObject(symbol_font_);
  if (compact_symbol_font_) DeleteObject(compact_symbol_font_);
  if (index_font_) DeleteObject(index_font_);
}

int SymbolPanel::Scale(int value) const { return MulDiv(value, dpi_, 96); }

void SymbolPanel::Show(HWND window, const RECT& body, const RECT& input, UINT dpi) {
  window_ = window;
  body_ = body;
  search_ = input;
  if (!font_ || (dpi && dpi != dpi_)) {
    dpi_ = dpi ? dpi : 96;
    auto make_font = [&](HFONT& font, int size, int weight, const wchar_t* face) {
      if (font) DeleteObject(font);
      font = CreateFontW(-Scale(size), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    make_font(font_, 14, FW_NORMAL, L"Microsoft YaHei UI");
    make_font(symbol_font_, 18, FW_NORMAL, L"Segoe UI Symbol");
    make_font(compact_symbol_font_, 13, FW_NORMAL, L"Segoe UI Symbol");
    make_font(index_font_, 11, FW_SEMIBOLD, L"Microsoft YaHei UI");
  }
  query_.clear();
  last_lookup_code_.clear();
  extra_items_.clear();
  focus_ = Focus::kSearch;
  SetPage(0);
  visible_ = true;
  Refresh();
}

void SymbolPanel::Hide() {
  pressed_ = false;
  visible_ = false;
  window_ = nullptr;
}

void SymbolPanel::UpdateExtraLookup() {
  const std::string code = AsciiCodeFromQuery(query_);
  if (code.empty()) {
    last_lookup_code_.clear();
    extra_items_.clear();
    return;
  }
  if (code == last_lookup_code_) return;
  last_lookup_code_ = code;
  extra_items_.clear();
  if (lookup_) lookup_(code, &extra_items_);
}

void SymbolPanel::Reflow() {
  pressed_ = false;
  const int pad = Scale(9);
  const LONG tabs_top = (std::max)(body_.top, body_.bottom - Scale(30));
  const int tab_width = (body_.right - body_.left) / 5;
  for (int i = 0; i < 5; ++i) {
    tabs_[i] = {body_.left + i * tab_width, tabs_top,
                i == 4 ? body_.right : body_.left + (i + 1) * tab_width, body_.bottom};
  }
  const int status_h = Scale(22);
  const int top = body_.top + Scale(5);
  const int max_bottom = (std::max)(top, static_cast<int>(tabs_top) - status_h);
  row_height_ = Scale(40);
  const int visible_rows = (std::max)(1, (max_bottom - top) / row_height_);
  const int snapped_bottom = (std::min)(max_bottom, top + visible_rows * row_height_);
  content_ = {body_.left + pad, top, body_.right - pad, snapped_bottom};

  int y = content_.top;
  const int width = (std::max)(1L, content_.right - content_.left);
  columns_ = std::clamp(width / Scale(50), 1, 6);
  const int gap = Scale(4);
  const int cell_width = (width + gap) / columns_;
  UpdateExtraLookup();
  const auto found = FindSymbols(page_, query_, extra_items_);
  cells_.clear();
  int col = 0;
  for (const auto& item : found) {
    const int x = content_.left + col * cell_width;
    const int right = (col + 1 == columns_) ? content_.right : x + cell_width - gap;
    cells_.push_back({item, {x, y, right, y + row_height_ - gap}});
    if (++col == columns_) {
      col = 0;
      y += row_height_;
    }
  }
  if (col) y += row_height_;
  max_scroll_ = (std::max)(0, y - static_cast<int>(content_.bottom));
  scroll_ = std::clamp(scroll_, 0, max_scroll_);
  selection_ = cells_.empty() ? 0 :
      std::clamp(selection_, 0, static_cast<int>(cells_.size()) - 1);
}

void SymbolPanel::Refresh() { if (window_) InvalidateRect(window_, nullptr, FALSE); }

void SymbolPanel::SetPage(int page) {
  page_ = page;
  scroll_ = 0;
  selection_ = 0;
  Reflow();
  Refresh();
}

void SymbolPanel::Select(int index) {
  if (cells_.empty()) return;
  selection_ = std::clamp(index, 0, static_cast<int>(cells_.size()) - 1);
  const int row = selection_ / columns_;
  const int row_top = content_.top + row * row_height_;
  const int row_bottom = row_top + row_height_;
  if (row_top - scroll_ < content_.top) scroll_ = row_top - content_.top;
  if (row_bottom - scroll_ > content_.bottom) scroll_ = row_bottom - content_.bottom;
  scroll_ = std::clamp(scroll_, 0, max_scroll_);
  Refresh();
}

void SymbolPanel::Submit() {
  if (!cells_.empty() && submit_) submit_(cells_[selection_].item.text);
}

bool SymbolPanel::HandleKey(const KeyEvent& key, bool apply) {
  if (!visible_ || key.mods.win || key.mods.alt) return false;
  if (key.mods.ctrl) {
    if (key.vk != 'V' || key.mods.shift) return false;
    if (apply) {
      query_ = ClipboardQuery(window_);
      focus_ = Focus::kSearch;
      SetPage(page_);
    }
    return true;
  }

  const int row_digit = RowNumberDigit(key);
  if (row_digit >= 0) {
    if (apply && !cells_.empty()) {
      const int row_start = active_row() * columns_;
      const int target = row_start + row_digit;
      if (target >= 0 && target < static_cast<int>(cells_.size())) {
        selection_ = target;
        Submit();
      }
    }
    return true;
  }

  const bool row_prev = !key.mods.shift &&
      (key.vk == VK_PRIOR || key.vk == VK_OEM_COMMA || key.vk == VK_OEM_MINUS);
  const bool row_next = !key.mods.shift &&
      (key.vk == VK_NEXT || key.vk == VK_OEM_PERIOD || key.vk == VK_OEM_PLUS);
  if (row_prev || row_next) {
    if (apply && !cells_.empty()) {
      focus_ = Focus::kItems;
      const int total_rows = (static_cast<int>(cells_.size()) + columns_ - 1) / columns_;
      const int next_row = std::clamp(active_row() + (row_prev ? -1 : 1), 0, total_rows - 1);
      Select(next_row * columns_);
    }
    return true;
  }

  const bool slash = key.vk == VK_OEM_2 && !key.mods.shift;
  const bool digit = (key.vk >= '0' && key.vk <= '9') && !key.mods.shift;
  const bool letter = (key.vk >= 'A' && key.vk <= 'Z') || digit;
  switch (key.vk) {
    case VK_ESCAPE:
      if (apply && cancel_) cancel_();
      return true;
    case VK_TAB:
      if (apply) {
        focus_ = static_cast<Focus>((static_cast<int>(focus_) +
                                     (key.mods.shift ? 2 : 1)) % 3);
        Refresh();
      }
      return true;
    case VK_SPACE:
      if (focus_ == Focus::kTabs) {
        if (apply) { focus_ = Focus::kItems; Refresh(); }
      } else {
        if (apply) Submit();
      }
      return true;
    case VK_RETURN:
      if (apply && focus_ == Focus::kTabs) { focus_ = Focus::kItems; Refresh(); }
      else if (apply) Submit();
      return true;
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
      if (apply) {
        const bool backward = key.vk == VK_LEFT || key.vk == VK_UP;
        const int dir = backward ? -1 : 1;
        if (focus_ == Focus::kTabs) {
          SetPage((page_ + dir + 5) % 5);
        } else {
          focus_ = Focus::kItems;
          if (!cells_.empty()) {
            const bool vertical = key.vk == VK_UP || key.vk == VK_DOWN;
            if (vertical) {
              const int total_rows = (static_cast<int>(cells_.size()) + columns_ - 1) / columns_;
              const int cur_row = active_row();
              const int col = selection_ % columns_;
              const int next_row = std::clamp(cur_row + dir, 0, total_rows - 1);
              Select((std::min)(next_row * columns_ + col,
                                static_cast<int>(cells_.size()) - 1));
            } else {
              Select(selection_ + dir);
            }
          }
        }
      }
      return true;
    case VK_DELETE:
      if (apply && !query_.empty()) {
        query_.clear();
        focus_ = Focus::kSearch;
        SetPage(page_);
      }
      return true;
    case VK_BACK:
      if (apply && !query_.empty()) {
        if (query_.back() >= 0xdc00 && query_.back() <= 0xdfff && query_.size() >= 2 &&
            query_[query_.size() - 2] >= 0xd800 && query_[query_.size() - 2] <= 0xdbff)
          query_.pop_back();
        query_.pop_back();
        focus_ = Focus::kSearch;
        SetPage(page_);
      }
      return true;
    default:
      if (!letter && !slash) return false;
      if (digit && (query_.empty() || query_.front() != L'/')) return true;
      if (apply && query_.size() < kQueryLimit) {
        wchar_t ch = L'\0';
        if (slash) ch = L'/';
        else if (key.vk >= 'A' && key.vk <= 'Z')
          ch = static_cast<wchar_t>(key.mods.shift ? key.vk : key.vk - 'A' + 'a');
        else
          ch = static_cast<wchar_t>(key.vk);
        query_.push_back(ch);
        focus_ = Focus::kSearch;
        SetPage(page_);
      }
      return true;
  }
}

void SymbolPanel::Click(POINT point) {
  for (int i = 0; i < 5; ++i) {
    if (PtInRect(&tabs_[i], point)) { focus_ = Focus::kTabs; SetPage(i); return; }
  }
  if (PtInRect(&search_, point)) { focus_ = Focus::kSearch; Refresh(); return; }
  if (!PtInRect(&content_, point)) return;
  point.y += scroll_;
  for (size_t i = 0; i < cells_.size(); ++i) {
    if (!PtInRect(&cells_[i].rect, point)) continue;
    selection_ = static_cast<int>(i);
    Submit();
    return;
  }
}

void SymbolPanel::Paint(HDC dc) {
  if (!visible_) return;
  SetBkMode(dc, TRANSPARENT);
  const HGDIOBJ old = SelectObject(dc, font_);
  const int pad = body_.left + Scale(9);
  RECT rule{body_.left, tabs_[0].top, body_.right, tabs_[0].top + 1};
  HBRUSH divider = CreateSolidBrush(kLine);
  FillRect(dc, &rule, divider);
  DeleteObject(divider);
  constexpr const wchar_t* labels[] = {L"常用", L"标点", L"数学", L"序号", L"图形"};
  for (int i = 0; i < 5; ++i) {
    if (i == page_) {
      Box(dc, tabs_[i], kTint, focus_ == Focus::kTabs ? kBlue : kTint, Scale(4));
      RECT active = tabs_[i];
      active.top = active.bottom - Scale(2);
      HBRUSH accent = CreateSolidBrush(kBlue);
      FillRect(dc, &active, accent);
      DeleteObject(accent);
    }
    Label(dc, labels[i], tabs_[i], i == page_ ? kBlue : kText, DT_CENTER | DT_VCENTER);
  }
  if (cells_.empty()) {
    Label(dc, query_.empty() ? L"暂无符号" : L"没有匹配的符号",
          {pad, content_.top, content_.right, content_.top + Scale(40)}, kDetail);
  }
  const int saved = SaveDC(dc);
  IntersectClipRect(dc, content_.left, content_.top, content_.right, content_.bottom);
  const int cur_row = active_row();
  for (size_t i = 0; i < cells_.size(); ++i) {
    RECT rect = cells_[i].rect;
    OffsetRect(&rect, 0, -scroll_);
    if (rect.bottom <= content_.top || rect.top >= content_.bottom) continue;
    const int row = static_cast<int>(i) / columns_;
    const int col = static_cast<int>(i) % columns_;
    const bool selected = static_cast<int>(i) == selection_;
    const bool on_active_row = row == cur_row;
    if (selected) {
      Box(dc, rect, kTint, kBlue, Scale(6));
    } else if (on_active_row) {
      Box(dc, rect, kRowCardBg, kLine, Scale(6));
    } else {
      Box(dc, rect, kCardBg, kSoftLine, Scale(6));
    }
    if (on_active_row) {
      wchar_t num[2] = {static_cast<wchar_t>(L'1' + col), L'\0'};
      SelectObject(dc, index_font_);
      RECT idx_rect{rect.left + Scale(4), rect.top + Scale(2),
                    rect.left + Scale(15), rect.top + Scale(15)};
      Label(dc, num, idx_rect, selected ? kBlue : kDetail, DT_LEFT | DT_TOP);
    }
    const std::wstring& text = cells_[i].item.text;
    SelectObject(dc, text.size() >= 2 ? compact_symbol_font_ : symbol_font_);
    RECT glyph_rect = rect;
    if (on_active_row) glyph_rect.left += Scale(4);
    Label(dc, text.c_str(), glyph_rect, kText, DT_CENTER | DT_VCENTER);
  }
  RestoreDC(dc, saved);
  SelectObject(dc, font_);
  const RECT status_rect{pad, content_.bottom, content_.right - pad, tabs_[0].top};
  if (!cells_.empty()) {
    const std::wstring status =
        cells_[selection_].item.label + L"  |  1-6选词 · ,/.换行";
    Label(dc, status.c_str(), status_rect, kDetail);
  } else {
    Label(dc, L"Esc 收起 · Backspace/Del 清除", status_rect, kDetail);
  }
  SelectObject(dc, old);
}

void SymbolPanel::OnPress(POINT point) {
  pressed_ = visible_;
  pressed_point_ = point;
}

void SymbolPanel::OnRelease(POINT point) {
  const bool pressed = pressed_;
  pressed_ = false;
  if (visible_ && pressed && std::abs(point.x - pressed_point_.x) <= Scale(4) &&
      std::abs(point.y - pressed_point_.y) <= Scale(4))
    Click(point);
}

void SymbolPanel::OnWheel(int delta) {
  pressed_ = false;
  scroll_ = std::clamp(scroll_ - delta * row_height_ / WHEEL_DELTA, 0, max_scroll_);
  Refresh();
}

}  // namespace autoime
