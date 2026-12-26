// PLAN-020. Non-activating, exact-code stroke picker owned by CandidateWindow.
#ifndef AUTOIME_STROKE_PANEL_H_
#define AUTOIME_STROKE_PANEL_H_

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "key_router.h"
#include "offline_lookup.h"

namespace autoime {

class StrokePanel {
 public:
  using Lookup = std::function<bool(const std::string&, uint32_t,
                                    std::vector<std::wstring>*, bool*)>;
  struct Layout {
    RECT title{}, close{}, sequence{}, back{}, clear{}, results{};
    std::array<RECT, 5> keys{}, items{};
    RECT previous{}, page{}, next{};
  };
  enum class Status { kEmpty, kResults, kNoMatch, kInvalid, kTooLong, kUnavailable };

  static RECT Bounds(const RECT& caret, const RECT& work, UINT dpi);
  void SetLookup(Lookup fn) { lookup_ = std::move(fn); }
  void SetSubmit(std::function<void(std::wstring)> fn) { submit_ = std::move(fn); }
  void SetCancel(std::function<void()> fn) { cancel_ = std::move(fn); }
  void Show(HWND window, const RECT& client, UINT dpi);
  void Hide();
  bool visible() const { return window_ != nullptr; }
  void Paint(HDC dc) const;
  bool HandleKey(const KeyEvent& key, bool apply);
  bool OnPress(POINT point);
  void CancelPress() { press_ = {}; }
  void OnRelease(POINT point);
  void OnWheel(int delta);

  const Layout& layout() const { return layout_; }
  const std::string& code() const { return code_; }
  const std::vector<std::wstring>& items() const { return items_; }
  Status status() const { return status_; }
  uint32_t page() const { return page_; }
  int selection() const { return selection_; }
  uint64_t version() const { return version_; }

 private:
  enum class Group { kInput, kKeys, kEdit, kItems, kPages, kClose, kNone };
  struct Target {
    Group group = Group::kNone;
    int index = 0;
  };
  struct Press {
    Target target;
    uint64_t version = 0;
  };
  Target Hit(POINT point) const;
  void Activate(Target target);
  void Move(int direction);
  void ChangePage(int direction);
  void Refresh(uint32_t page);
  void ClearResults(Status status);
  void Changed();
  void Commit(int index);

  HWND window_ = nullptr;
  UINT dpi_ = 96;
  Layout layout_;
  Target focus_{Group::kInput};
  Press press_;
  uint64_t version_ = 0;
  bool submitted_ = false;
  Status status_ = Status::kEmpty;
  std::string code_;
  uint32_t page_ = 0;
  bool more_ = false;
  int selection_ = 0;
  std::vector<std::wstring> items_;
  Lookup lookup_;
  std::function<void(std::wstring)> submit_;
  std::function<void()> cancel_;
};

}  // namespace autoime
#endif  // AUTOIME_STROKE_PANEL_H_
