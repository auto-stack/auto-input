// AutoInput notification-area entry (PLAN-003 T-03).
//
// One icon per interactive user session, hosted by the engine owner process, so
// two TSF hosts never leave two icons behind. The menu carries the same entries
// as the TSF language-bar menu (windows/ime/lang_bar_item.cpp): quick add,
// input settings, the mode hint and engine exit.
#include "engine_ui.h"

#include <windows.h>
#include <shellapi.h>

#include <atomic>
#include <thread>

#include "engine_dialogs.h"
#include "../ime/diag.h"

namespace autoime {
namespace {

// Window messages used by the tray icon and by RequestUi.
constexpr UINT kTrayCallback = WM_APP + 1;
constexpr UINT kOpenUiMessage = WM_APP + 2;
constexpr UINT kStopUiMessage = WM_APP + 3;
constexpr UINT kTrayIconId = 1;
constexpr wchar_t kTrayWindowClass[] = L"AutoInputTrayWindow";

enum MenuId : UINT {
  kMenuQuickAdd = 1,
  kMenuSettings = 2,
  kMenuModeHint = 3,
  kMenuExit = 4,
  kMenuProgrammer = 5,
};

std::atomic<HWND> g_window{nullptr};
HICON g_icon = nullptr;
UiHost g_host;
std::function<void()> g_on_quit;
std::thread g_thread;
std::atomic<bool> g_running{false};
HANDLE g_ready_event = nullptr;

std::wstring IconPath(const std::string& module_dir) {
  if (module_dir.empty()) return std::wstring();
  std::wstring dir(module_dir.begin(), module_dir.end());
  for (wchar_t& c : dir) {
    if (c == L'/') c = L'\\';
  }
  return dir + L"\\autoime.ico";
}

std::wstring Utf8ToWide(const std::string& text) {
  if (text.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                    static_cast<int>(text.size()), nullptr, 0);
  std::wstring wide(static_cast<size_t>(n), wchar_t());
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                      &wide[0], n);
  return wide;
}

// Windows 11 keeps the icon of a new application in the tray overflow and no
// application can pin itself there, so a first run says where the entry went.
// One balloon per profile: the marker sits next to settings.ini.
void ShowFirstRunHint(HWND window, NOTIFYICONDATAW* data) {
  (void)window;
  // Forward slashes only: the Win32 file APIs accept them, and the sequence
  // avoids an escaped separator in a string literal (which once collapsed to
  // a lone '/', so a backslash path never found its directory).
  std::string settings = DefaultSettingsPath();
  for (char& c : settings) {
    if (c == '\\') c = '/';
  }
  const size_t slash = settings.find_last_of('/');
  if (slash == std::string::npos) return;
  const std::string dir = settings.substr(0, slash);
  CreateDirectoryW(Utf8ToWide(dir).c_str(), nullptr);
  const std::string marker = dir + "/.tray-hint-shown";
  if (GetFileAttributesW(Utf8ToWide(marker).c_str()) !=
      INVALID_FILE_ATTRIBUTES)
    return;
  data->uFlags = NIF_INFO;
  data->dwInfoFlags = NIIF_INFO;
  wcsncpy_s(data->szInfoTitle, L"AutoInput 输入法已就绪", _TRUNCATE);
  wcsncpy_s(data->szInfo,
            L"图标在任务栏右侧的 ︿ 中。可在「设置 > 个性化 > 任务栏 > "
            L"其他系统托盘图标」把它固定到可见区域。",
            _TRUNCATE);
  data->uTimeout = 10000;
  const BOOL shown = Shell_NotifyIconW(NIM_MODIFY, data);
  diag::Event("tray", shown ? "hint_shown" : "hint_quiet");
  data->uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  HANDLE handle = CreateFileW(Utf8ToWide(marker).c_str(), GENERIC_WRITE, 0,
                              nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
  if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
}

HICON LoadBrandIcon(const std::string& module_dir) {
  HICON icon = nullptr;
  const std::wstring path = IconPath(module_dir);
  if (!path.empty())
    icon = static_cast<HICON>(
        LoadImageW(nullptr, path.c_str(), IMAGE_ICON, 16, 16, LR_LOADFROMFILE));
  if (!icon) icon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));  // IDI_APPLICATION
  return icon;
}

void ShowMenu(HWND window) {
  POINT cursor{};
  GetCursorPos(&cursor);
  HMENU menu = CreatePopupMenu();
  if (!menu) return;
  AppendMenuW(menu, MF_STRING, kMenuQuickAdd, L"添加到个人词库…");
  AppendMenuW(menu, MF_STRING, kMenuSettings, L"输入设置…");
  UserSettings settings;
  std::string detail;
  if (g_host.load_settings && g_host.toggle_programmer_mode &&
      g_host.load_settings(&settings, &detail)) {
    AppendMenuW(menu, MF_STRING | (settings.programmer_mode ? MF_CHECKED : 0),
                kMenuProgrammer, L"程序员模式");
  }
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  // The independent state icon and its toast belong to PLAN-002; this entry only
  // states where the mode is changed from a plain tray menu.
  AppendMenuW(menu, MF_STRING | MF_GRAYED, kMenuModeHint,
              L"中/英文切换：单击 Shift 或语言栏图标");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kMenuExit, L"退出 AutoInput 引擎");
  // A foreground window is required or the popup menu vanishes on the first
  // click outside it.
  SetForegroundWindow(window);
  const UINT command = TrackPopupMenu(
      menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, cursor.x, cursor.y, 0, window,
      nullptr);
  DestroyMenu(menu);
  switch (command) {
    case kMenuQuickAdd:
      ShowQuickAddDialog(window, g_host);
      break;
    case kMenuSettings:
      ShowSettingsDialog(window, g_host);
      break;
    case kMenuProgrammer:
      if (g_host.toggle_programmer_mode) g_host.toggle_programmer_mode();
      break;
    case kMenuExit:
      if (g_on_quit) g_on_quit();
      break;
    default:
      break;
  }
}

LRESULT CALLBACK TrayWndProc(HWND window, UINT message, WPARAM wparam,
                             LPARAM lparam) {
  switch (message) {
    case kTrayCallback:
      if (LOWORD(lparam) == WM_RBUTTONUP || LOWORD(lparam) == WM_CONTEXTMENU) {
        ShowMenu(window);
      } else if (LOWORD(lparam) == WM_LBUTTONDBLCLK) {
        ShowSettingsDialog(window, g_host);
      }
      return 0;
    case kOpenUiMessage:
      if (wparam == static_cast<WPARAM>(UiKind::kQuickAdd))
        ShowQuickAddDialog(window, g_host);
      else if (wparam == static_cast<WPARAM>(UiKind::kEnglishPhrases))
        ShowEnglishPhrasesDialog(window, g_host);
      else
        ShowSettingsDialog(window, g_host);
      return 0;
    case kStopUiMessage:
      PostQuitMessage(0);
      return 0;
    case WM_ENDSESSION:
      PostQuitMessage(0);
      return 0;
    default:
      return DefWindowProcW(window, message, wparam, lparam);
  }
}

void UiThreadMain(std::string module_dir, bool show_tray) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = TrayWndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kTrayWindowClass;
  RegisterClassExW(&wc);
  HWND window = CreateWindowExW(0, kTrayWindowClass, L"AutoInput", 0, 0, 0, 0,
                                0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
  if (!window) {
    if (g_ready_event) SetEvent(g_ready_event);
    return;
  }
  NOTIFYICONDATAW data{};
  bool tray_added = false;
  if (show_tray) {
    g_icon = LoadBrandIcon(module_dir);
    data.cbSize = sizeof(data);
    data.hWnd = window;
    data.uID = kTrayIconId;
    data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    data.uCallbackMessage = kTrayCallback;
    data.hIcon = g_icon;
    wcsncpy_s(data.szTip, L"AutoInput 输入法", _TRUNCATE);
    tray_added = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    if (tray_added) {
      ShowFirstRunHint(window, &data);
    } else {
      diag::Failure("tray_add", static_cast<long>(GetLastError()));
    }
  }
  g_window.store(window);
  g_running.store(true);
  if (g_ready_event) SetEvent(g_ready_event);

  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (RouteEnglishPhraseDialogMessage(&msg)) continue;
    if (RouteProgrammingVocabularyDialogMessage(&msg)) continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  CloseDialogs();
  if (tray_added) Shell_NotifyIconW(NIM_DELETE, &data);
  if (g_icon) {
    DestroyIcon(g_icon);
    g_icon = nullptr;
  }
  g_window.store(nullptr);
  DestroyWindow(window);
  UnregisterClassW(kTrayWindowClass, wc.hInstance);
  g_running.store(false);
}

}  // namespace

bool StartUiThread(const std::string& module_dir, const UiHost& host,
                   std::function<void()> on_quit, bool show_tray) {
  if (g_running.load()) return true;
  g_host = host;
  g_on_quit = std::move(on_quit);
  g_ready_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  g_thread = std::thread(UiThreadMain, module_dir, show_tray);
  if (g_ready_event) {
    WaitForSingleObject(g_ready_event, 5000);
    CloseHandle(g_ready_event);
    g_ready_event = nullptr;
  }
  return g_running.load();
}

bool RequestUi(UiKind kind) {
  HWND window = g_window.load();
  if (!window) return false;
  return PostMessageW(window, kOpenUiMessage, static_cast<WPARAM>(kind), 0) != 0;
}

void StopUiThread() {
  HWND window = g_window.load();
  if (window) PostMessageW(window, kStopUiMessage, 0, 0);
  if (g_thread.joinable()) g_thread.join();
}

}  // namespace autoime
