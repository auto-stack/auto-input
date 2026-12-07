#ifndef AUTOIME_SYMBOL_PANEL_H_
#define AUTOIME_SYMBOL_PANEL_H_

#include <functional>
#include <string>
#include <vector>
#include <windows.h>

#include "key_router.h"

namespace autoime {

struct SymbolEntry {
  const wchar_t* text;
  const wchar_t* name;
  const wchar_t* keywords;
  int category;
  const wchar_t* preferred = nullptr;
};

struct SymbolResult {
  std::wstring text;
  std::wstring label;
};

std::vector<SymbolResult> FindSymbols(int category, const std::wstring& query,
                                      const std::vector<std::wstring>& extra = {});

class SymbolPanel {
 public:
  using LookupHandler =
      std::function<bool(const std::string& code, std::vector<std::wstring>* items)>;

  ~SymbolPanel();
  void Show(HWND window, const RECT& body, const RECT& input, UINT dpi);
  bool FocusInInput() const { return focus_ == Focus::kSearch; }
  const std::wstring& query() const { return query_; }
  int selection() const { return selection_; }
  int columns() const { return columns_; }
  int active_row() const { return columns_ > 0 ? selection_ / columns_ : 0; }
  size_t item_count() const { return cells_.size(); }
  RECT cell_rect(size_t index) const {
    return index < cells_.size() ? cells_[index].rect : RECT{};
  }
  RECT content_rect() const { return content_; }
  void Paint(HDC dc);
  void OnPress(POINT point);
  void OnRelease(POINT point);
  void OnWheel(int delta);
  void Cancel() { if (cancel_) cancel_(); }
  void Hide();
  bool visible() const { return visible_; }
  bool HandleKey(const KeyEvent& key, bool apply);
  void SetSubmit(std::function<void(std::wstring)> callback) { submit_ = std::move(callback); }
  void SetCancel(std::function<void()> callback) { cancel_ = std::move(callback); }
  void SetLookup(LookupHandler callback) { lookup_ = std::move(callback); }

 private:
  struct Cell {
    SymbolResult item;
    RECT rect;
  };
  int Scale(int value) const;
  void Reflow();
  void Refresh();
  void SetPage(int page);
  void Select(int index);
  void Click(POINT point);
  void Submit();
  void UpdateExtraLookup();

  HWND window_ = nullptr;
  HFONT font_ = nullptr;
  HFONT symbol_font_ = nullptr;
  HFONT compact_symbol_font_ = nullptr;
  HFONT index_font_ = nullptr;
  UINT dpi_ = 96;
  bool visible_ = false;
  int page_ = 0;
  int selection_ = 0;
  int scroll_ = 0;
  int max_scroll_ = 0;
  int row_height_ = 40;
  int columns_ = 6;
  enum class Focus { kSearch, kTabs, kItems };
  Focus focus_ = Focus::kSearch;
  POINT pressed_point_{};
  bool pressed_ = false;
  RECT search_{};
  RECT content_{};
  RECT body_{};
  RECT tabs_[5]{};
  std::wstring query_;
  std::string last_lookup_code_;
  std::vector<std::wstring> extra_items_;
  std::vector<Cell> cells_;
  std::function<void(std::wstring)> submit_;
  std::function<void()> cancel_;
  LookupHandler lookup_;
};

}  // namespace autoime

#endif  // AUTOIME_SYMBOL_PANEL_H_
