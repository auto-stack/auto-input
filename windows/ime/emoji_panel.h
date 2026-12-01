#ifndef AUTOIME_EMOJI_PANEL_H_
#define AUTOIME_EMOJI_PANEL_H_

#include <functional>
#include <string>
#include <vector>
#include <windows.h>

#include "key_router.h"

namespace autoime {

struct EmojiEntry {
  const wchar_t* text;
  const wchar_t* keywords;
  bool kaomoji;
  const wchar_t* preferred = nullptr;
};

std::vector<const EmojiEntry*> FindEmoji(int category, const std::wstring& query,
                                        const std::string& favorites);
std::string EmojiId(const EmojiEntry& entry);

class EmojiPanel {
 public:
  ~EmojiPanel();
  bool Show(HWND owner, const RECT& anchor, std::string favorites);
  void Hide();
  bool visible() const { return visible_; }
  bool HandleKey(const KeyEvent& key, bool apply);
  void SetSubmit(std::function<void(std::wstring)> callback) { submit_ = std::move(callback); }
  void SetFavorite(std::function<bool(const std::string&, bool, std::string*)> callback) {
    favorite_ = std::move(callback);
  }
  void SetCancel(std::function<void()> callback) { cancel_ = std::move(callback); }

 private:
  struct Cell {
    const EmojiEntry* entry;
    RECT rect;
  };
  static LRESULT CALLBACK WndProc(HWND window, UINT msg, WPARAM wparam, LPARAM lparam);
  int Scale(int value) const;
  void Reflow();
  void Refresh();
  void SetPage(int page);
  void Select(int index);
  void Paint(HDC dc);
  void Click(POINT point);
  POINT pressed_point_{};
  bool pressed_ = false;
  void MarkFavorite(size_t index);
  void Submit();
  bool IsFavorite(const EmojiEntry& entry) const;

  HWND window_ = nullptr;
  HFONT font_ = nullptr;
  HFONT title_font_ = nullptr;
  HFONT emoji_font_ = nullptr;
  UINT dpi_ = 96;
  bool visible_ = false;
  int page_ = 0;
  int selection_ = 0;
  int scroll_ = 0;
  int max_scroll_ = 0;
  int columns_ = 6;
  enum class Focus { kSearch, kTabs, kItems, kStar };
  Focus focus_ = Focus::kSearch;
  RECT search_{};
  RECT content_{};
  RECT close_{};
  RECT tabs_[3]{};
  std::wstring query_;
  std::wstring status_;
  std::string favorites_;
  std::vector<Cell> cells_;
  std::vector<std::pair<int, bool>> headings_;
  std::function<void(std::wstring)> submit_;
  std::function<bool(const std::string&, bool, std::string*)> favorite_;
  std::function<void()> cancel_;
};

}  // namespace autoime

#endif
