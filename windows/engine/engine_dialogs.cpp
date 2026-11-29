// AutoInput desktop dialogs - implementation (PLAN-003 T-03, PLAN-004 T-02).
//
// Two small native windows: "添加到个人词库" (paste one entry, save once) and
// "输入设置" (简体/繁体, 半角/全角, 中文/英文标点). Both are created on the
// engine owner's UI thread and talk to the engine through UiHost, so the window
// layer never touches librime or the personal tables directly.
#include "engine_dialogs.h"

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <string>
#include <vector>

namespace autoime {
namespace {

constexpr wchar_t kQuickAddClass[] = L"AutoInputQuickAddWindow";
constexpr wchar_t kSettingsClass[] = L"AutoInputSettingsWindow";

enum QuickAddId : int {
  kIdTextLabel = 100,
  kIdTextEdit = 101,
  kIdReadingLabel = 102,
  kIdReadingList = 103,
  kIdStatus = 104,
  kIdSave = 110,
  kIdRemove = 111,
  kIdCancel = 112,
};

enum SettingsId : int {
  kIdSimplified = 200,
  kIdTraditional = 201,
  kIdHalfShape = 202,
  kIdFullShape = 203,
  kIdCnPunct = 204,
  kIdEnPunct = 205,
  kIdProgrammer = 206,
  kIdSettingsStatus = 207,
  kIdSettingsSave = 220,
  kIdSettingsClose = 221,
};

std::wstring Wide(const std::string& utf8) {
  if (utf8.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                    static_cast<int>(utf8.size()), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), static_cast<int>(utf8.size()),
                      &out[0], n);
  return out;
}

std::string Utf8(const std::wstring& wide) {
  if (wide.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(),
                                    static_cast<int>(wide.size()), nullptr, 0,
                                    nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()),
                      &out[0], n, nullptr, nullptr);
  return out;
}

// Layout unit: 1 = one 96-dpi pixel. The dialogs are laid out for 96 dpi and
// scaled once at creation, which is enough for the two small windows.
int ScaleUnit(HWND window) {
  HDC dc = GetDC(window);
  if (!dc) return 1;
  const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
  ReleaseDC(window, dc);
  return dpi <= 0 ? 1 : (dpi * 4 + 191) / 384;  // round(dpi/96) in quarter-steps
}

int S(HWND window, int value) { return value * ScaleUnit(window); }

void SetStatus(HWND status, const std::wstring& text) {
  if (status) SetWindowTextW(status, text.c_str());
}

HFONT DialogFont(HWND window) {
  (void)window;
  NONCLIENTMETRICSW metrics{};
  metrics.cbSize = sizeof(metrics);
  if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics,
                            0)) {
    HFONT font = CreateFontIndirectW(&metrics.lfMessageFont);
    if (font) return font;
  }
  return static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
}

void ApplyFont(HWND control, HFONT font) {
  if (control && font) SendMessageW(control, WM_SETFONT,
                                    reinterpret_cast<WPARAM>(font), TRUE);
}

// ---------------------------------------------------------------- quick add

struct QuickAddState {
  const UiHost* host = nullptr;
  HWND window = nullptr;
  HWND text_label = nullptr;
  HWND edit = nullptr;
  HWND reading_label = nullptr;
  HWND list = nullptr;
  HWND status = nullptr;
  HWND save = nullptr;
  HWND remove = nullptr;
  HWND cancel = nullptr;
  HFONT font = nullptr;
  // Readings offered for `resolved_text`; the second 保存 click stores the
  // selected one. Empty when nothing needed confirmation.
  std::wstring resolved_text;
  std::vector<ReadingOption> options;
};

QuickAddState* g_quick_add = nullptr;

// Positions every child inside the CURRENT client area (the window is fixed
// size; WM_SIZE only matters for DPI changes).
void QuickAddLayout(QuickAddState* state) {
  RECT rc{};
  GetClientRect(state->window, &rc);
  const int width = rc.right;
  const int height = rc.bottom;
  const int pad = S(state->window, 12);
  const int label_h = S(state->window, 18);
  const int edit_h = S(state->window, 24);
  const int button_w = S(state->window, 96);
  const int button_h = S(state->window, 28);
  const int list_y = pad + label_h * 2 + edit_h + S(state->window, 18);
  const int button_y = height - pad - button_h;
  MoveWindow(state->text_label, pad, pad, width - pad * 2, label_h, TRUE);
  MoveWindow(state->edit, pad, pad + label_h + S(state->window, 4),
             width - pad * 2, edit_h, TRUE);
  MoveWindow(state->reading_label, pad, pad + label_h + edit_h + S(state->window, 12),
             width - pad * 2, label_h, TRUE);
  MoveWindow(state->list, pad, list_y, width - pad * 2,
             (std::max)(S(state->window, 72),
                      button_y - label_h - S(state->window, 24) - list_y),
             TRUE);
  MoveWindow(state->status, pad, button_y - label_h - S(state->window, 6),
             width - pad * 2, label_h, TRUE);
  MoveWindow(state->remove, pad, button_y, button_w + S(state->window, 12),
             button_h, TRUE);
  MoveWindow(state->save, width - pad - button_w * 2 - S(state->window, 8),
             button_y, button_w, button_h, TRUE);
  MoveWindow(state->cancel, width - pad - button_w, button_y, button_w,
             button_h, TRUE);
}

void QuickAddCommit(QuickAddState* state, const std::wstring& text,
                    const ReadingOption& option) {
  if (!state->host || !state->host->add_personal) return;
  bool already = false;
  std::string detail;
  const std::string text_utf8 = Utf8(text);
  const bool ok =
      state->host->add_personal(text_utf8, option.reading, &already, &detail);
  if (ok && already) {
    SetStatus(state->status,
              Wide("已存在相同词条（幂等）：" + text_utf8 + " / " +
                   option.reading));
  } else if (ok) {
    SetStatus(state->status,
              Wide("已加入个人词库并核验召回：" + text_utf8 + " / " +
                   option.reading + "（" + option.detail + "）"));
    SetWindowTextW(state->edit, L"");
    state->options.clear();
    state->resolved_text.clear();
    SetWindowTextW(state->reading_label, L"读音：保存时自动判定（多音字会请你确认）");
    ShowWindow(state->list, SW_HIDE);
  } else {
    SetStatus(state->status,
              Wide("保存失败：" + (detail.empty() ? std::string("未知原因")
                                                 : detail) +
                   "（草稿已保留）"));
  }
}

void QuickAddSave(QuickAddState* state) {
  wchar_t buffer[256] = {};
  GetWindowTextW(state->edit, buffer, 256);
  const std::wstring text(buffer);
  if (text.empty()) {
    SetStatus(state->status, L"请先输入或粘贴词条");
    SetFocus(state->edit);
    return;
  }
  const std::string text_utf8 = Utf8(text);
  // Second click with a chosen reading for the same text: store that one.
  if (!state->options.empty() && state->resolved_text == text) {
    const int selected = static_cast<int>(
        SendMessageW(state->list, LB_GETCURSEL, 0, 0));
    if (selected >= 0 &&
        static_cast<size_t>(selected) < state->options.size()) {
      QuickAddCommit(state, text, state->options[static_cast<size_t>(selected)]);
      return;
    }
  }
  if (!state->host || !state->host->resolve) return;
  const ReadingResult result = state->host->resolve(text_utf8);
  state->options.clear();
  state->resolved_text.clear();
  SendMessageW(state->list, LB_RESETCONTENT, 0, 0);
  ShowWindow(state->list, SW_HIDE);
  if (!result.ok) {
    SetStatus(state->status,
              Wide("无法判定读音：" +
                   (result.error.empty() ? std::string("未知原因") : result.error)));
    SetWindowTextW(state->reading_label, L"读音：—");
    return;
  }
  if (result.options.size() == 1) {
    SetWindowTextW(state->reading_label,
                   Wide("读音：" + result.options[0].reading + "（" +
                        result.options[0].detail + "）")
                       .c_str());
    QuickAddCommit(state, text, result.options[0]);
    return;
  }
  // Genuine ambiguity: only the reading is asked, in this same window.
  state->options = result.options;
  state->resolved_text = text;
  for (const ReadingOption& option : result.options) {
    const std::wstring line = Wide(option.reading + "　（" + option.detail + "）");
    SendMessageW(state->list, LB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(line.c_str()));
  }
  SendMessageW(state->list, LB_SETCURSEL, 0, 0);
  ShowWindow(state->list, SW_SHOW);
  SetWindowTextW(
      state->reading_label,
      Wide("读音：该词有多种合理读音（" +
           std::to_string(result.options.size()) + " 条），请选择后再次点击保存")
          .c_str());
  SetStatus(state->status, L"已列出可能的读音，确认后即保存");
}

void QuickAddRemove(QuickAddState* state) {
  wchar_t buffer[256] = {};
  GetWindowTextW(state->edit, buffer, 256);
  const std::wstring text(buffer);
  if (text.empty()) {
    SetStatus(state->status, L"请先输入要删除的词条");
    return;
  }
  const std::wstring question = L"从个人词库删除「" + text + L"」的全部记录？";
  if (MessageBoxW(state->window, question.c_str(), L"删除个人词条",
                  MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES)
    return;
  if (!state->host || !state->host->remove_personal) return;
  int removed = 0;
  std::string detail;
  if (state->host->remove_personal(Utf8(text), std::string(), &removed,
                                   &detail)) {
    SetStatus(state->status,
              Wide(removed > 0
                       ? "已删除 " + std::to_string(removed) + " 条个人记录"
                       : std::string("个人词库没有该记录（内置词典不受影响）")));
  } else {
    SetStatus(state->status,
              Wide("删除失败：" +
                   (detail.empty() ? std::string("未知原因") : detail)));
  }
}

LRESULT CALLBACK QuickAddProc(HWND window, UINT message, WPARAM wparam,
                              LPARAM lparam) {
  auto* state =
      reinterpret_cast<QuickAddState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
  switch (message) {
    case WM_CREATE: {
      auto* created = new QuickAddState();
      created->window = window;
      created->font = DialogFont(window);
      const int pad = S(window, 12);
      const int label_h = S(window, 18);
      const int edit_h = S(window, 24);
      const int button_w = S(window, 96);
      const int button_h = S(window, 28);
      const int width = S(window, 496);
      const int height = S(window, 336);
      created->text_label = CreateWindowExW(
          0, L"STATIC", L"词条（可直接粘贴完整文本）：", WS_CHILD | WS_VISIBLE,
          pad, pad, width - pad * 2, label_h, window, nullptr,
          GetModuleHandleW(nullptr), nullptr);
      created->edit = CreateWindowExW(
          WS_EX_CLIENTEDGE, L"EDIT", L"",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, pad,
          pad + label_h + S(window, 4), width - pad * 2, edit_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdTextEdit)),
          GetModuleHandleW(nullptr), nullptr);
      SendMessageW(created->edit, EM_SETCUEBANNER, TRUE,
                   reinterpret_cast<LPARAM>(L"例如：奥司他韦"));
      created->reading_label = CreateWindowExW(
          0, L"STATIC", L"读音：保存时自动判定（多音字会请你确认）",
          WS_CHILD | WS_VISIBLE, pad, pad + label_h + edit_h + S(window, 12),
          width - pad * 2, label_h, window, nullptr, GetModuleHandleW(nullptr),
          nullptr);
      created->list = CreateWindowExW(
          WS_EX_CLIENTEDGE, L"LISTBOX", L"",
          WS_CHILD | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY, pad,
          pad + label_h * 2 + edit_h + S(window, 18), width - pad * 2,
          S(window, 108), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdReadingList)),
          GetModuleHandleW(nullptr), nullptr);
      const int button_y = height - pad - button_h;
      created->status = CreateWindowExW(
          0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_PATHELLIPSIS, pad,
          button_y - label_h - S(window, 6), width - pad * 2, label_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStatus)),
          GetModuleHandleW(nullptr), nullptr);
      HWND save = CreateWindowExW(
          0, L"BUTTON", L"保存", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
          width - pad - button_w * 2 - S(window, 8), button_y, button_w,
          button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSave)),
          GetModuleHandleW(nullptr), nullptr);
      HWND remove = CreateWindowExW(
          0, L"BUTTON", L"删除该记录", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
          pad, button_y, button_w + S(window, 12), button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdRemove)),
          GetModuleHandleW(nullptr), nullptr);
      HWND cancel = CreateWindowExW(
          0, L"BUTTON", L"关闭", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
          width - pad - button_w, button_y, button_w, button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdCancel)),
          GetModuleHandleW(nullptr), nullptr);
      created->save = save;
      created->remove = remove;
      created->cancel = cancel;
      for (HWND control : {created->text_label, created->edit,
                           created->reading_label, created->list,
                           created->status, save, remove, cancel}) {
        ApplyFont(control, created->font);
      }
      QuickAddLayout(created);
      SetWindowLongPtrW(window, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(created));
      return 0;
    }
    case WM_SIZE:
      if (state) QuickAddLayout(state);
      return 0;
    case WM_SHOWWINDOW:
      if (state && wparam) SetFocus(state->edit);
      return 0;
    case WM_COMMAND: {
      if (!state) break;
      const int id = LOWORD(wparam);
      if (id == kIdSave) {
        QuickAddSave(state);
        return 0;
      }
      if (id == kIdRemove) {
        QuickAddRemove(state);
        return 0;
      }
      if (id == kIdCancel) {
        DestroyWindow(window);
        return 0;
      }
      if (id == kIdTextEdit && HIWORD(wparam) == EN_CHANGE) {
        // A new text invalidates the offered readings.
        wchar_t buffer[256] = {};
        GetWindowTextW(state->edit, buffer, 256);
        if (state->resolved_text != std::wstring(buffer)) {
          state->options.clear();
          state->resolved_text.clear();
          SendMessageW(state->list, LB_RESETCONTENT, 0, 0);
          ShowWindow(state->list, SW_HIDE);
        }
        return 0;
      }
      break;
    }
    case WM_CLOSE:
      DestroyWindow(window);
      return 0;
    case WM_DESTROY:
      if (state) {
        if (state->font) DeleteObject(state->font);
        if (g_quick_add == state) g_quick_add = nullptr;
        delete state;
      }
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

// ----------------------------------------------------------------- settings

struct SettingsState {
  const UiHost* host = nullptr;
  HWND window = nullptr;
  HWND simplified = nullptr;
  HWND traditional = nullptr;
  HWND half_shape = nullptr;
  HWND full_shape = nullptr;
  HWND cn_punct = nullptr;
  HWND en_punct = nullptr;
  HWND programmer = nullptr;
  HWND status = nullptr;
  HFONT font = nullptr;
  UserSettings settings;
};

SettingsState* g_settings = nullptr;

void SettingsLoadInto(SettingsState* state) {
  std::string error;
  if (state->host && state->host->load_settings)
    state->host->load_settings(&state->settings, &error);
  SendMessageW(state->traditional, BM_SETCHECK,
               state->settings.traditional ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(state->simplified, BM_SETCHECK,
               state->settings.traditional ? BST_UNCHECKED : BST_CHECKED, 0);
  SendMessageW(state->full_shape, BM_SETCHECK,
               state->settings.full_width ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(state->half_shape, BM_SETCHECK,
               state->settings.full_width ? BST_UNCHECKED : BST_CHECKED, 0);
  SendMessageW(state->en_punct, BM_SETCHECK,
               state->settings.ascii_punct ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(state->cn_punct, BM_SETCHECK,
               state->settings.ascii_punct ? BST_UNCHECKED : BST_CHECKED, 0);
  SendMessageW(state->programmer, BM_SETCHECK,
               state->settings.programmer_mode ? BST_CHECKED : BST_UNCHECKED, 0);
}

bool IsChecked(HWND control) {
  return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void SettingsSave(SettingsState* state) {
  UserSettings next = state->settings;
  next.traditional = IsChecked(state->traditional) != 0;
  next.full_width = IsChecked(state->full_shape) != 0;
  next.ascii_punct = IsChecked(state->en_punct) != 0;
  next.programmer_mode = IsChecked(state->programmer) != 0;
  std::string error;
  if (!state->host || !state->host->save_settings) {
    SetStatus(state->status, L"保存不可用");
    return;
  }
  if (!state->host->save_settings(&next, &error)) {
    SetStatus(state->status,
              Wide("保存失败：" +
                   (error.empty() ? std::string("未知原因") : error) +
                   "（保留上一次有效设置）"));
    return;
  }
  state->settings = next;
  // "已保存" and "待应用": the value is durable now; a live composition keeps
  // the configuration it started with and the next input reads the new one.
  SetStatus(state->status,
            L"已保存。已打开窗口的下一次输入生效；正在编辑的组合按原设置完成。");
}

LRESULT CALLBACK SettingsProc(HWND window, UINT message, WPARAM wparam,
                              LPARAM lparam) {
  auto* state = reinterpret_cast<SettingsState*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  switch (message) {
    case WM_CREATE: {
      auto* created = new SettingsState();
      created->window = window;
      created->font = DialogFont(window);
      const int pad = S(window, 14);
      const int row = S(window, 30);
      const int label_w = S(window, 92);
      const int option_w = S(window, 108);
      const int width = S(window, 468);
      const int height = S(window, 292);
      int y = pad;
      auto make_label = [&](const wchar_t* text) {
        HWND control = CreateWindowExW(0, L"STATIC", text,
                                       WS_CHILD | WS_VISIBLE, pad, y + S(window, 4),
                                       label_w, S(window, 18), window, nullptr,
                                       GetModuleHandleW(nullptr), nullptr);
        ApplyFont(control, created->font);
        return control;
      };
      auto make_radio = [&](const wchar_t* text, int id, int x, int w,
                            bool group_start = false) {
        // WS_GROUP opens a new radio group; without it every auto radio button
        // in the dialog shares one group and choosing 全角 would clear 繁体.
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON;
        if (group_start) style |= WS_GROUP;
        HWND control = CreateWindowExW(
            0, L"BUTTON", text, style, x, y + S(window, 2), w, S(window, 22),
            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        ApplyFont(control, created->font);
        return control;
      };
      make_label(L"字形：");
      created->simplified =
          make_radio(L"简体", kIdSimplified, pad + label_w, option_w, true);
      created->traditional = make_radio(L"繁体", kIdTraditional,
                                        pad + label_w + option_w, option_w);
      y += row;
      make_label(L"字宽：");
      created->half_shape =
          make_radio(L"半角", kIdHalfShape, pad + label_w, option_w, true);
      created->full_shape = make_radio(
          L"全角（＋）", kIdFullShape, pad + label_w + option_w, option_w);
      y += row;
      make_label(L"标点：");
      created->cn_punct = make_radio(L"中文（；）", kIdCnPunct, pad + label_w,
                                     option_w, true);
      created->en_punct = make_radio(L"英文（;）", kIdEnPunct,
                                     pad + label_w + option_w, option_w);
      y += row;
      created->programmer = CreateWindowExW(
          0, L"BUTTON", L"程序员模式（空闲中文直接提交 ASCII 标点）",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, pad, y,
          width - pad * 2, S(window, 22), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdProgrammer)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(created->programmer, created->font);
      y += row + S(window, 6);
      created->status = CreateWindowExW(
          0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, pad, y, width - pad * 2,
          S(window, 34), window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSettingsStatus)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(created->status, created->font);
      const int button_w = S(window, 96);
      const int button_h = S(window, 28);
      const int button_y = height - pad - button_h;
      HWND save = CreateWindowExW(
          0, L"BUTTON", L"保存",
          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
          width - pad - button_w * 2 - S(window, 8), button_y, button_w,
          button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSettingsSave)),
          GetModuleHandleW(nullptr), nullptr);
      HWND close = CreateWindowExW(
          0, L"BUTTON", L"关闭", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
          width - pad - button_w, button_y, button_w, button_h, window,
          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSettingsClose)),
          GetModuleHandleW(nullptr), nullptr);
      ApplyFont(save, created->font);
      ApplyFont(close, created->font);
      SetWindowLongPtrW(window, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(created));
      SettingsLoadInto(created);
      return 0;
    }
    case WM_COMMAND: {
      if (!state) break;
      const int id = LOWORD(wparam);
      if (id == kIdSettingsSave) {
        SettingsSave(state);
        return 0;
      }
      if (id == kIdSettingsClose) {
        DestroyWindow(window);
        return 0;
      }
      break;
    }
    case WM_CLOSE:
      DestroyWindow(window);
      return 0;
    case WM_DESTROY:
      if (state) {
        if (state->font) DeleteObject(state->font);
        if (g_settings == state) g_settings = nullptr;
        delete state;
      }
      SetWindowLongPtrW(window, GWLP_USERDATA, 0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

bool EnsureClass(const wchar_t* name, WNDPROC proc) {
  WNDCLASSEXW existing{};
  existing.cbSize = sizeof(existing);
  if (GetClassInfoExW(GetModuleHandleW(nullptr), name, &existing)) return true;
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
  wc.lpszClassName = name;
  return RegisterClassExW(&wc) != 0;
}

// Centers a top-level window on the monitor of `owner`.
void PlaceWindow(HWND window, HWND owner, int width, int height) {
  RECT area{};
  if (owner && GetWindowRect(owner, &area)) {
    HMONITOR monitor = MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (monitor && GetMonitorInfoW(monitor, &info)) area = info.rcWork;
  } else {
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
  }
  const int x = area.left + ((area.right - area.left) - width) / 2;
  const int y = area.top + ((area.bottom - area.top) - height) / 2;
  SetWindowPos(window, HWND_TOP, x, y, width, height, SWP_SHOWWINDOW);
}

// A top-level window sized so its CLIENT area is exactly client_w x client_h
// (the dialogs lay their controls out in client coordinates).
HWND CreateSizedWindow(HWND owner, const wchar_t* class_name,
                       const wchar_t* title, int client_w, int client_h) {
  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
  RECT rect{0, 0, client_w, client_h};
  AdjustWindowRectEx(&rect, style, FALSE, WS_EX_DLGMODALFRAME);
  const int width = rect.right - rect.left;
  const int height = rect.bottom - rect.top;
  HWND window = CreateWindowExW(
      WS_EX_DLGMODALFRAME, class_name, title, style, CW_USEDEFAULT,
      CW_USEDEFAULT, width, height, owner, nullptr, GetModuleHandleW(nullptr),
      nullptr);
  if (!window) return nullptr;
  PlaceWindow(window, owner, width, height);
  return window;
}

}  // namespace

void ShowQuickAddDialog(HWND owner, const UiHost& host) {
  if (g_quick_add && g_quick_add->window) {
    SetForegroundWindow(g_quick_add->window);
    SetFocus(g_quick_add->edit);
    return;
  }
  if (!EnsureClass(kQuickAddClass, QuickAddProc)) return;
  HWND window = CreateSizedWindow(owner, kQuickAddClass, L"添加到个人词库",
                                  S(owner, 496), S(owner, 336));
  if (!window) return;
  g_quick_add = reinterpret_cast<QuickAddState*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  if (g_quick_add) g_quick_add->host = &host;
  SetForegroundWindow(window);
}

void ShowSettingsDialog(HWND owner, const UiHost& host) {
  if (g_settings && g_settings->window) {
    SetForegroundWindow(g_settings->window);
    return;
  }
  if (!EnsureClass(kSettingsClass, SettingsProc)) return;
  HWND window = CreateSizedWindow(owner, kSettingsClass, L"输入设置",
                                  S(owner, 468), S(owner, 292));
  if (!window) return;
  g_settings = reinterpret_cast<SettingsState*>(
      GetWindowLongPtrW(window, GWLP_USERDATA));
  if (g_settings) {
    g_settings->host = &host;
    SettingsLoadInto(g_settings);
  }
  SetForegroundWindow(window);
}

void CloseDialogs() {
  if (g_quick_add && g_quick_add->window) DestroyWindow(g_quick_add->window);
  if (g_settings && g_settings->window) DestroyWindow(g_settings->window);
}

}  // namespace autoime
