// Developer probe for trying the exact microphone worker and preview UI
// without installing the TSF DLL or writing to any editor.
#include "../ime/voice_panel.h"

namespace {
autoime::VoicePanel panel;
autoime::VoiceOptions trial_opts;
std::wstring directory;
std::wstring output;
using State = autoime::VoicePanel::State;

std::wstring OptionsSummary() {
  return std::wstring(L"选项：增强模型 ") + (trial_opts.enhanced_offline ? L"开" : L"关") +
         L"  热词 " + (trial_opts.use_hotwords ? L"开" : L"关") +
         L"  流式预览 " + (trial_opts.enable_stream ? L"开" : L"关") +
         L"  预热 " + (trial_opts.preheat ? L"开" : L"关") +
         L"\nM 切换增强模型   H 切换热词   S 切换流式   P 切换预热";
}

LRESULT CALLBACK TrialProc(HWND window, UINT message, WPARAM key, LPARAM data) {
  switch (message) {
    case WM_KEYDOWN:
      if (data & (1L << 30)) return 0;
      if (key == VK_ESCAPE) {
        panel.Hide();
        output.clear();
      } else if (key == VK_F1) {
        if (!panel.visible() || panel.state() == State::Error) {
          output.clear();
          panel.SetOptions(trial_opts);
          panel.Show(directory);
        } else if (panel.state() == State::Preview) {
          panel.Hide();
        } else panel.Stop();
      } else if (key == VK_RETURN) {
        if (panel.state() == State::Preview) {
          output = panel.text();
          panel.Hide();
        } else panel.Stop();
      } else if (key == 'M' || key == 'H' || key == 'S' || key == 'P') {
        // Options apply on the next F1 session, never mid-recording.
        if (!panel.visible()) {
          if (key == 'M') trial_opts.enhanced_offline = !trial_opts.enhanced_offline;
          if (key == 'H') trial_opts.use_hotwords = !trial_opts.use_hotwords;
          if (key == 'S') trial_opts.enable_stream = !trial_opts.enable_stream;
          if (key == 'P') trial_opts.preheat = !trial_opts.preheat;
          panel.SetOptions(trial_opts);
        }
      } else if (key == VK_UP || key == VK_DOWN) {
        panel.Scroll(key == VK_UP ? -1 : 1);
      }
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    case WM_TIMER:
      if (panel.visible()) {
        panel.Poll();
        InvalidateRect(window, nullptr, FALSE);
      }
      return 0;
    case WM_KILLFOCUS:
      panel.Hide();
      InvalidateRect(window, nullptr, FALSE);
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT paint{};
      HDC dc = BeginPaint(window, &paint);
      RECT body{};
      GetClientRect(window, &body);
      SetDCBrushColor(dc, RGB(231, 238, 248));
      FillRect(dc, &body, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
      SetBkMode(dc, TRANSPARENT);
      SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
      if (panel.visible()) {
        panel.Paint(dc, body, static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT)),
                    GetDpiForWindow(window));
      } else {
        InflateRect(&body, -20, -18);
        SetTextColor(dc, RGB(24, 37, 54));
        std::wstring text = OptionsSummary() + L"\n\n";
        if (output.empty()) {
          text += L"按 F1 开始说话，再按 F1 停止并识别。\n\n"
                  L"录音最长 30 秒，仅在本机处理。Esc 或切换窗口取消。\n"
                  L"试用结果只显示在此窗口。";
        } else {
          text += output;
        }
        DrawTextW(dc, text.c_str(), -1, &body, DT_WORDBREAK);
      }
      EndPaint(window, &paint);
      return 0;
    }
    case WM_DESTROY:
      panel.Hide();
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(window, message, key, data);
}
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int show) {
  trial_opts.hotwords = L"AutoInput,AutoLang,LLVM,Cargo";
  wchar_t path[MAX_PATH]{};
  if (GetModuleFileNameW(nullptr, path, MAX_PATH) >= MAX_PATH) return 1;
  directory = path;
  directory.resize(directory.find_last_of(L'\\') + 1);
  directory += L"voice";
  WNDCLASSW cls{};
  cls.hInstance = instance;
  cls.lpfnWndProc = TrialProc;
  cls.lpszClassName = L"AutoInputVoiceTrial";
  cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  if (!RegisterClassW(&cls)) return 1;
  HWND window = CreateWindowW(cls.lpszClassName, L"AutoInput  ·  离线语音试用    F1 开始 / 停止",
                              WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                              520, 285, nullptr, nullptr, instance, nullptr);
  if (!window || !SetTimer(window, 1, 80, nullptr)) return 1;
  ShowWindow(window, show);
  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  return 0;
}
