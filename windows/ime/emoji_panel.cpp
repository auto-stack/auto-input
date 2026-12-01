#include "emoji_panel.h"

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <d2d1.h>
#include <dwrite.h>
#include <string_view>
#include <wrl/client.h>

namespace autoime {
namespace {
using Microsoft::WRL::ComPtr;
constexpr COLORREF kLine = RGB(173, 194, 224);
constexpr COLORREF kText = RGB(24, 37, 54);
constexpr COLORREF kDetail = RGB(89, 107, 128);
constexpr COLORREF kBlue = RGB(38, 99, 232);
constexpr COLORREF kTint = RGB(232, 240, 255);
constexpr COLORREF kGold = RGB(180, 113, 14);
constexpr size_t kQueryLimit = 96;
constexpr EmojiEntry kCatalog[] = {
#include "../../shared/resources/emoji_catalog.inc"
};

bool HasId(const std::string& list, const std::string& id) {
  for (size_t start = 0; start < list.size();) {
    const size_t end = list.find(',', start);
    if (list.compare(start, end == std::string::npos ? end : end - start, id) == 0)
      return true;
    if (end == std::string::npos) break;
    start = end + 1;
  }
  return false;
}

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

struct EmojiDraw {
  const wchar_t* text;
  RECT rect;
};

bool DrawColorEmoji(HDC dc, const RECT& bounds, const std::vector<EmojiDraw>& rows,
                    float size) {
  if (rows.empty()) return true;
  ComPtr<ID2D1Factory> factory;
  ComPtr<IDWriteFactory> writer;
  ComPtr<ID2D1DCRenderTarget> target;
  ComPtr<IDWriteTextFormat> format;
  ComPtr<ID2D1SolidColorBrush> brush;
  const auto props = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
  if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                               factory.GetAddressOf())) ||
      FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown**>(writer.GetAddressOf()))) ||
      FAILED(factory->CreateDCRenderTarget(&props, target.GetAddressOf())) ||
      FAILED(target->BindDC(dc, &bounds)) ||
      FAILED(target->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black),
                                           brush.GetAddressOf())) ||
      FAILED(writer->CreateTextFormat(L"Segoe UI Emoji", nullptr,
          DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
          DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", format.GetAddressOf())))
    return false;
  format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
  format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  target->BeginDraw();
  for (const auto& row : rows) {
    const D2D1_RECT_F rect = D2D1::RectF(
        static_cast<float>(row.rect.left - bounds.left),
        static_cast<float>(row.rect.top - bounds.top),
        static_cast<float>(row.rect.right - bounds.left),
        static_cast<float>(row.rect.bottom - bounds.top));
    target->DrawText(row.text, static_cast<UINT32>(wcslen(row.text)), format.Get(),
                     &rect, brush.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT |
                         D2D1_DRAW_TEXT_OPTIONS_CLIP);
  }
  return SUCCEEDED(target->EndDraw());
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
}  // namespace

std::string EmojiId(const EmojiEntry& entry) {
  constexpr char digits[] = "0123456789abcdef";
  std::string key;
  for (const wchar_t* p = entry.text; *p; ++p) {
    const unsigned code = *p;
    for (int shift = 12; shift >= 0; shift -= 4) key.push_back(digits[(code >> shift) & 15]);
  }
  return key;
}

std::vector<const EmojiEntry*> FindEmoji(int category, const std::wstring& query,
                                        const std::string& favorites) {
  std::vector<const EmojiEntry*> results[5];
  if (category == 0 && query.empty() && favorites.empty()) return {};
  for (const auto& entry : kCatalog) {
    if (category == 1 && entry.kaomoji) continue;
    if (category == 2 && !entry.kaomoji) continue;
    if (query.empty()) {
      if (category != 0 || HasId(favorites, EmojiId(entry))) results[0].push_back(&entry);
    } else {
      const int rank = entry.preferred && Relevance(entry.preferred, query) == 3
          ? 4 : Relevance(entry.keywords, query);
      if (rank) results[rank].push_back(&entry);
    }
  }
  auto found = std::move(results[4]);
  for (int i = 3; i >= 0; --i)
    found.insert(found.end(), results[i].begin(), results[i].end());
  return found;
}

EmojiPanel::~EmojiPanel() {
  if (font_) DeleteObject(font_);
  if (emoji_font_) DeleteObject(emoji_font_);
}

int EmojiPanel::Scale(int value) const { return MulDiv(value, dpi_, 96); }

void EmojiPanel::Show(HWND window, const RECT& body, const RECT& input, UINT dpi,
                      std::string favorites) {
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
    make_font(emoji_font_, 24, FW_NORMAL, L"Segoe UI Emoji");
  }
  favorites_ = std::move(favorites);
  query_.clear();
  status_.clear();
  focus_ = Focus::kSearch;
  SetPage(0);
  visible_ = true;
  Refresh();
}

void EmojiPanel::Hide() {
  pressed_ = false;
  visible_ = false;
  window_ = nullptr;
}

void EmojiPanel::Reflow() {
  pressed_ = false;
  const int pad = Scale(9);
  const LONG tabs_top = (std::max)(body_.top, body_.bottom - Scale(32));
  const int tab_width = (body_.right - body_.left) / 3;
  for (int i = 0; i < 3; ++i)
    tabs_[i] = {body_.left + i * tab_width, tabs_top,
                i == 2 ? body_.right : body_.left + (i + 1) * tab_width, body_.bottom};
  content_ = {body_.left + pad, body_.top + Scale(5), body_.right - pad,
              (std::max)(body_.top + Scale(5), tabs_top - Scale(status_.empty() ? 5 : 25))};
  int y = content_.top;
  const int width = (std::max)(1L, content_.right - content_.left);
  columns_ = std::clamp(width / Scale(34), 1, 8);
  const int cell_width = width / columns_;
  const int gap = Scale(4);
  const int row = Scale(41);
  const auto found = FindEmoji(page_, query_, favorites_);
  cells_.clear();
  for (const bool kaomoji : {false, true}) {
    int col = 0;
    for (const auto* entry : found) {
      if (entry->kaomoji != kaomoji) continue;
      const int x = content_.left + col * cell_width;
      const int right = kaomoji ? content_.right : x + cell_width;
      cells_.push_back({entry, {x, y, right - gap, y + row - gap}});
      if (kaomoji || ++col == columns_) {
        col = 0;
        y += row;
      }
    }
    if (col) y += row;
  }
  max_scroll_ = (std::max)(0, y - static_cast<int>(content_.bottom));
  scroll_ = std::clamp(scroll_, 0, max_scroll_);
  selection_ = cells_.empty() ? 0 :
      std::clamp(selection_, 0, static_cast<int>(cells_.size()) - 1);
}

void EmojiPanel::Refresh() { if (window_) InvalidateRect(window_, nullptr, FALSE); }

void EmojiPanel::SetPage(int page) {
  page_ = page;
  scroll_ = 0;
  selection_ = 0;
  status_.clear();
  Reflow();
  Refresh();
}

void EmojiPanel::Select(int index) {
  if (cells_.empty()) return;
  selection_ = std::clamp(index, 0, static_cast<int>(cells_.size()) - 1);
  const RECT rect = cells_[selection_].rect;
  if (rect.top - scroll_ < content_.top) scroll_ = rect.top - content_.top;
  if (rect.bottom - scroll_ > content_.bottom) scroll_ = rect.bottom - content_.bottom;
  scroll_ = std::clamp(scroll_, 0, max_scroll_);
  Refresh();
}

bool EmojiPanel::IsFavorite(const EmojiEntry& entry) const {
  return HasId(favorites_, EmojiId(entry));
}

void EmojiPanel::MarkFavorite(size_t index) {
  if (index >= cells_.size() || !favorite_) return;
  const auto& entry = *cells_[index].entry;
  std::string saved;
  if (favorite_(EmojiId(entry), !IsFavorite(entry), &saved)) {
    favorites_ = std::move(saved);
    status_.clear();
  } else {
    status_ = L"收藏保存失败";
  }
  Reflow();
  Refresh();
}

void EmojiPanel::Submit() {
  if (!cells_.empty() && submit_) submit_(cells_[selection_].entry->text);
}

bool EmojiPanel::HandleKey(const KeyEvent& key, bool apply) {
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
  const bool letter = (key.vk >= 'A' && key.vk <= 'Z') ||
                      (key.vk >= '0' && key.vk <= '9') || key.vk == VK_SPACE;
  switch (key.vk) {
    case VK_ESCAPE:
      if (apply && cancel_) cancel_();
      return true;
    case VK_TAB:
      if (apply) {
        focus_ = static_cast<Focus>((static_cast<int>(focus_) +
                                    (key.mods.shift ? 3 : 1)) % 4);
        Refresh();
      }
      return true;
    case VK_RETURN:
      if (apply && focus_ == Focus::kStar) MarkFavorite(selection_);
      else if (apply && focus_ == Focus::kTabs) { focus_ = Focus::kItems; Refresh(); }
      else if (apply) Submit();
      return true;
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
    case VK_PRIOR: case VK_NEXT:
      if (apply) {
        const bool backward = key.vk == VK_LEFT || key.vk == VK_UP || key.vk == VK_PRIOR;
        const int dir = backward ? -1 : 1;
        if (focus_ == Focus::kTabs) {
          SetPage((page_ + dir + 3) % 3);
        } else {
          if (focus_ == Focus::kSearch) {
            focus_ = Focus::kItems;
            Select(selection_);
          } else {
            const bool vertical = key.vk == VK_UP || key.vk == VK_DOWN ||
                                  key.vk == VK_PRIOR || key.vk == VK_NEXT;
            const int per_row = vertical && !cells_.empty() &&
                !cells_[selection_].entry->kaomoji ? columns_ : 1;
            const int pages = key.vk == VK_PRIOR || key.vk == VK_NEXT ? 4 : 1;
            Select(selection_ + dir * per_row * pages);
          }
        }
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
      if (!letter || (key.mods.shift && key.vk >= '0' && key.vk <= '9')) return false;
      if (apply && query_.size() < kQueryLimit) {
        query_.push_back(static_cast<wchar_t>(key.vk >= 'A' && key.vk <= 'Z'
                                                ? key.vk - 'A' + 'a' : key.vk));
        focus_ = Focus::kSearch;
        SetPage(page_);
      }
      return true;
  }
}

void EmojiPanel::Click(POINT point) {
  for (int i = 0; i < 3; ++i) {
    if (PtInRect(&tabs_[i], point)) { focus_ = Focus::kTabs; SetPage(i); return; }
  }
  if (PtInRect(&search_, point)) { focus_ = Focus::kSearch; Refresh(); return; }
  if (!PtInRect(&content_, point)) return;
  point.y += scroll_;
  for (size_t i = 0; i < cells_.size(); ++i) {
    const RECT rect = cells_[i].rect;
    if (!PtInRect(&rect, point)) continue;
    selection_ = static_cast<int>(i);
    if (point.x >= rect.right - Scale(18) && point.y < rect.top + Scale(18)) {
      focus_ = Focus::kStar;
      MarkFavorite(i);
    } else {
      Submit();
    }
    return;
  }
}

void EmojiPanel::Paint(HDC dc) {
  if (!visible_) return;
  SetBkMode(dc, TRANSPARENT);
  const HGDIOBJ old = SelectObject(dc, font_);
  const int pad = body_.left + Scale(9);
  RECT rule{body_.left, tabs_[0].top, body_.right, tabs_[0].top + 1};
  HBRUSH divider = CreateSolidBrush(kLine);
  FillRect(dc, &rule, divider);
  DeleteObject(divider);
  constexpr const wchar_t* labels[] = {L"☆  收藏", L"☺  表情符号", L"•ᴗ•  颜文字"};
  for (int i = 0; i < 3; ++i) {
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
    Label(dc, query_.empty() ? L"前往表情符号或颜文字页添加收藏" : L"没有匹配的表情",
          {pad, content_.top, content_.right, content_.top + Scale(42)}, kDetail);
  }
  std::vector<EmojiDraw> glyphs;
  const int saved = SaveDC(dc);
  IntersectClipRect(dc, content_.left, content_.top, content_.right, content_.bottom);
  for (size_t i = 0; i < cells_.size(); ++i) {
    const auto& cell = cells_[i];
    RECT rect = cell.rect;
    OffsetRect(&rect, 0, -scroll_);
    if (rect.bottom <= content_.top || rect.top >= content_.bottom) continue;
    const bool selected = static_cast<int>(i) == selection_;
    if (selected) Box(dc, rect, kTint, kBlue, Scale(7));
    RECT star{rect.right - Scale(18), rect.top, rect.right, rect.top + Scale(18)};
    if (selected && focus_ == Focus::kStar) Box(dc, star, kTint, kBlue, Scale(6));
    const bool starred = IsFavorite(*cell.entry);
    if (selected || starred) {
      Label(dc, starred ? L"★" : L"☆", star, starred ? kGold : kDetail, DT_CENTER | DT_VCENTER);
    }
    if (cell.entry->kaomoji) {
      rect.left += Scale(10);
      rect.right -= Scale(20);
      Label(dc, cell.entry->text, rect, kText);
    } else {
      rect.top += Scale(4);
      glyphs.push_back({cell.entry->text, rect});
    }
  }
  if (!DrawColorEmoji(dc, content_, glyphs, static_cast<float>(Scale(22)))) {
    SelectObject(dc, emoji_font_);
    for (const auto& glyph : glyphs)
      Label(dc, glyph.text, glyph.rect, kText, DT_CENTER | DT_VCENTER);
  }
  RestoreDC(dc, saved);
  if (!status_.empty())
    Label(dc, status_.c_str(), {pad, content_.bottom, content_.right, tabs_[0].top}, kDetail);
  SelectObject(dc, old);
}

void EmojiPanel::OnPress(POINT point) {
  pressed_ = visible_;
  pressed_point_ = point;
}

void EmojiPanel::OnRelease(POINT point) {
  const bool pressed = pressed_;
  pressed_ = false;
  if (visible_ && pressed && std::abs(point.x - pressed_point_.x) <= Scale(4) &&
      std::abs(point.y - pressed_point_.y) <= Scale(4)) Click(point);
}

void EmojiPanel::OnWheel(int delta) {
  pressed_ = false;
  scroll_ = std::clamp(scroll_ - delta * Scale(88) / WHEEL_DELTA, 0, max_scroll_);
  Refresh();
}

}  // namespace autoime
