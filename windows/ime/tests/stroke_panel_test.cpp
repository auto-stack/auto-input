// PLAN-020. Real picker, window hit testing, keyboard preview and version gates.
#include "../ime.h"

#include <cstdio>

int TestStrokePanel(int* checks) {
  int failures = 0;
  const auto check = [&](bool ok, const char* label) {
    ++*checks;
    if (!ok) {
      ++failures;
      std::printf("FAIL stroke_panel %s\n", label);
    }
  };
  using Panel = autoime::StrokePanel;
  using Status = Panel::Status;
  g_hInst = GetModuleHandleW(nullptr);
  CandidateWindow window;
  const RECT caret{60, 60, 62, 80};
  const auto open = [&] { return window.OpenPanel(PanelKind::Stroke, nullptr, caret); };
  const HWND focus = GetFocus();
  const HWND active = GetActiveWindow();
  check(open(), "popup");
  if (!window.stroke().visible()) return failures + 1;
  auto& stroke = window.stroke();
  const HWND hwnd = window.hwnd();
  check((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_NOACTIVATE) &&
        SendMessageW(hwnd, WM_MOUSEACTIVATE, 0, 0) == MA_NOACTIVATE &&
        GetPropW(hwnd, L"AutoInputStrokeExpanded") &&
        !window.emoji().visible() && !window.symbol().visible(), "dedicated non-activating surface");
  int queries = 0;
  std::wstring submitted;
  stroke.SetLookup([&](const std::string& code, uint32_t page,
                       std::vector<std::wstring>* items, bool* more) {
    ++queries;
    if (code == "szszh") *items = {L"冋", L"册", L"凹"};
    if (code == "n") *items = {L"𢎜"};
    if (code == "hshz") {
      if (!page) *items = {L"㐊", L"㐋", L"丐", L"圠", L"𠃖"};
      else *items = {L"𢀒", L"𢀓", L"𢀔", L"𢀕", L"𢎜"};
      *more = !page;
    }
    if (code == "p") *items = {std::wstring(1, static_cast<wchar_t>(0xd800))};
    return code != "z";
  });
  stroke.SetSubmit([&](std::wstring text) { submitted += text; });
  stroke.SetCancel([&] { window.ClosePanel(false); });
  const auto press = [&](WPARAM vk) {
    const auto before = stroke.version();
    check(stroke.HandleKey({vk}, false) && stroke.HandleKey({vk}, false) &&
          stroke.version() == before, "TestKeyDown is passive");
    check(stroke.HandleKey({vk}, true), "KeyDown handled");
  };
  const auto mouse = [&](UINT msg, const RECT& r) {
    SendMessageW(hwnd, msg, 0, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
  };
  const auto click = [&](RECT r) {
    mouse(WM_LBUTTONDOWN, r);
    mouse(WM_LBUTTONUP, r);
  };
  const auto& layout = stroke.layout();
  check(stroke.status() == Status::kEmpty && queries == 0 &&
        !stroke.HandleKey({VK_F2}, true) &&
        !stroke.HandleKey({'S', {false, true}}, true), "empty, F2 and Ctrl+S");
  for (int i : {1, 4, 1, 4, 0}) click(layout.keys[i]);
  check(stroke.code() == "szszh" && queries == 5 && submitted.empty() &&
        stroke.items() == std::vector<std::wstring>{L"冋", L"册", L"凹"}, "mouse query");
  RECT client{};
  GetClientRect(hwnd, &client);
  HDC dc = CreateCompatibleDC(nullptr);
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = client.right;
  info.bmiHeader.biHeight = -client.bottom;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HBITMAP bitmap = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
  check(bitmap != nullptr, "render bitmap");
  if (bitmap) {
    const auto old = SelectObject(dc, bitmap);
    SendMessageW(hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    const auto pixel = [&](RECT r) { return GetPixel(dc, r.left, r.top); };
    check(pixel(layout.items[0]) == RGB(38, 99, 232) &&
          pixel(layout.items[2]) == RGB(255, 255, 255) &&
          pixel(layout.sequence) == RGB(24, 37, 54), "render selection and input focus");
    // Optional evidence from the real WM_PRINTCLIENT path. No desktop capture.
    wchar_t output[MAX_PATH]{};
    const auto size = GetEnvironmentVariableW(L"AUTOIME_STROKE_BITMAP", output, MAX_PATH);
    if (size && size < MAX_PATH) {
      BITMAPFILEHEADER header{};
      header.bfType = 0x4d42;
      header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
      const DWORD bytes = client.right * client.bottom * 4;
      header.bfSize = header.bfOffBits + bytes;
      FILE* image = nullptr;
      const bool opened = !_wfopen_s(&image, output, L"wbx");
      GdiFlush();
      check(opened && fwrite(&header, sizeof(header), 1, image) == 1 &&
            fwrite(&info.bmiHeader, sizeof(BITMAPINFOHEADER), 1, image) == 1 &&
            fwrite(bits, bytes, 1, image) == 1, "write isolated rendering");
      if (image) fclose(image);
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
  }
  if (dc) DeleteDC(dc);
  mouse(WM_LBUTTONDOWN, layout.items[2]);
  press(VK_BACK);
  press('H');
  mouse(WM_LBUTTONUP, layout.items[2]);
  check(submitted.empty(), "same pixels after refresh do not validate an old press");
  mouse(WM_LBUTTONDOWN, layout.items[2]);
  SendMessageW(hwnd, WM_CANCELMODE, 0, 0);
  mouse(WM_LBUTTONUP, layout.items[2]);
  check(submitted.empty(), "capture cancel");
  click(layout.items[2]);
  click(layout.items[2]);
  press(VK_RETURN);
  check(submitted == L"凹" && GetFocus() == focus && GetActiveWindow() == active, "exactly one mouse submit");
  window.ClosePanel(false);
  submitted.clear();
  check(open(), "reopen");
  press(VK_TAB); press(VK_RIGHT); press(VK_RETURN);
  check(stroke.code() == "s", "tab, navigate, activate");
  press(VK_DELETE);
  for (char key : std::string("HSHZ")) press(key);
  press(VK_NEXT);
  check(stroke.page() == 1 && !stroke.items().empty() && stroke.items()[0] == L"𢀒", "page next");
  press(VK_PRIOR);
  check(!stroke.page() && !stroke.items().empty() && stroke.items()[0] == L"㐊", "page previous");
  click(layout.clear);
  press('Z');
  check(stroke.status() == Status::kUnavailable && stroke.items().empty(), "resource unavailable");
  press(VK_DELETE); press('P');
  check(stroke.status() == Status::kUnavailable && stroke.items().empty(), "reject broken UTF-16");
  press(VK_DELETE); press('N'); press('A'); press(VK_RETURN);
  check(stroke.status() == Status::kInvalid && submitted.empty(), "invalid key drops candidate");
  press(VK_DELETE);
  for (int i = 0; i < 64; ++i) press('H');
  check(stroke.status() == Status::kNoMatch && stroke.code().size() == 64, "exact limit");
  press('H');
  check(stroke.status() == Status::kTooLong && stroke.items().empty(), "too long");
  press(VK_DELETE); press('N'); press(VK_RETURN);
  check(submitted == L"𢎜" && submitted.size() == 2, "supplementary plane");
  window.ClosePanel(false);
  check(open(), "reopen for cancel");
  press(VK_ESCAPE);
  check(!window.visible() && !GetPropW(hwnd, L"AutoInputStrokeExpanded"), "cancel");
  for (UINT dpi : {96u, 144u, 192u}) {
    const auto scale = [dpi](LONG n) { return MulDiv(n, static_cast<int>(dpi), 96); };
    const RECT work{-scale(290), 0, 0, scale(194)};
    const RECT rect = Panel::Bounds({-2, work.bottom - 20, 0, work.bottom}, work, dpi);
    check(!IsRectEmpty(&rect) && rect.right <= work.right && rect.top >= work.top &&
          rect.left >= work.left && rect.bottom <= work.bottom, "edge clamp");
    Panel narrow;
    narrow.Show(hwnd, {0, 0, rect.right - rect.left, rect.bottom - rect.top}, dpi);
    const auto& l = narrow.layout();
    check(l.keys[0].left > 0 && l.keys[4].right < rect.right - rect.left &&
          l.items[2].top > l.keys[2].bottom && l.previous.top > l.items[2].bottom &&
          l.keys[0].right < l.keys[1].left && l.sequence.right < l.back.left, "narrow layout");
    const auto& key = l.keys[3];
    const POINT pt{key.left + 1, key.top + 1};
    check(narrow.OnPress(pt), "scaled hit");
    narrow.OnRelease(pt);
    check(narrow.code() == "n", "scaled key");
    narrow.Hide();
  }
  return failures;
}
