#include "voice_panel.h"

#include <algorithm>
#include <vector>

namespace autoime {
namespace {
// Pass only the anonymous channel to this worker. Never inherit the editor's
// standard streams or other handles, and never put a transcript on argv.
HANDLE Launch(const std::wstring& directory, HANDLE mapping) {
#ifdef AUTOIME_VOICE_FIXTURE
  const auto exe = directory + L"\\autoime_fixture.exe";
#else
  const auto exe = directory + L"\\autoime_voice.exe";
#endif
  std::wstring command = L"\"" + exe + L"\" --capture " +
                         std::to_wstring(reinterpret_cast<uintptr_t>(mapping));
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
  std::vector<BYTE> storage(size);
  STARTUPINFOEXW info{};
  info.StartupInfo.cb = sizeof(info);
  info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  if (!InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &size)) return nullptr;
  PROCESS_INFORMATION worker{};
  if (UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                &mapping, sizeof(mapping), nullptr, nullptr) &&
      CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
                     EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr,
                     directory.c_str(), &info.StartupInfo, &worker))
    CloseHandle(worker.hThread);
  DeleteProcThreadAttributeList(info.lpAttributeList);
  return worker.hProcess;
}
}  // namespace

bool VoicePanel::Start(const std::wstring& directory) {
  SECURITY_ATTRIBUTES attributes{sizeof(attributes), nullptr, TRUE};
  HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, &attributes, PAGE_READWRITE,
                                      0, sizeof(voice::Channel), nullptr);
  if (!mapping) return false;
  channel_ = static_cast<voice::Channel*>(
      MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(voice::Channel)));
  if (channel_) {
    start_ = GetTickCount();
    InterlockedExchange(&channel_->heartbeat, start_);
    process_ = Launch(directory, mapping);
  }
  CloseHandle(mapping);
  return process_ != nullptr;
}

void VoicePanel::Show(const std::wstring& directory) {
  Hide();
  state_ = State::Starting;
#ifdef AUTOIME_VOICE_FIXTURE
  // Even in a fully provisioned build the fixture must never open a microphone.
  if (directory.empty()) return Error(L"未找到离线语音包");
  wchar_t module[MAX_PATH]{};
  GetModuleFileNameW(nullptr, module, MAX_PATH);
  std::wstring root = module;
  root.resize(root.find_last_of(L'\\'));
  if (!Start(root)) Error(L"模拟进程启动失败");
#else
  for (const auto* name : {L"autoime_voice.exe", L"tokens.txt", L"model.int8.onnx",
                           L"sherpa-onnx-c-api.dll", L"onnxruntime.dll"}) {
    if (directory.empty() ||
        GetFileAttributesW((directory + L"\\" + name).c_str()) == INVALID_FILE_ATTRIBUTES) {
      Error(L"未找到离线语音包，请安装语音组件");
      return;
    }
  }
  if (!Start(directory)) Error(L"无法启动离线语音，请检查安装");
#endif
}

void VoicePanel::Release() {
  if (process_) {
    if (WaitForSingleObject(process_, 0) == WAIT_TIMEOUT)
      TerminateProcess(process_, voice::kInvalid);
    CloseHandle(process_);
    process_ = nullptr;
  }
  if (channel_) {
    UnmapViewOfFile(channel_);
    channel_ = nullptr;
  }
}

void VoicePanel::Hide() {
  Release();
  state_ = State::Hidden;
  text_.clear();
  original_text_.clear();
  page_ = 0;
  pages_ = 1;
}

void VoicePanel::ShowPreview(const std::wstring& text, const std::wstring& original) {
  Release();
  state_ = State::Preview;
  text_ = text;
  original_text_ = original;
  page_ = 0;
  pages_ = 1;
}

bool VoicePanel::RestoreOriginal() {
  if (state_ != State::Preview || original_text_.empty()) return false;
  text_ = original_text_;
  page_ = 0;
  return true;
}

void VoicePanel::Error(const wchar_t* message) {
  Release();
  state_ = State::Error;
  text_ = message;
}

void VoicePanel::Stop() {
  if (state_ != State::Starting && state_ != State::Recording) return;
  InterlockedExchange(&channel_->stop, 1);
  state_ = State::Decoding;
  start_ = GetTickCount();
}

void VoicePanel::Poll() {
  if (!process_) return;
  const DWORD now = GetTickCount();
  InterlockedExchange(&channel_->heartbeat, now);
  if (WaitForSingleObject(process_, 0) == WAIT_TIMEOUT) {
    if (state_ == State::Starting && channel_->recording) {
      state_ = State::Recording;
      start_ = now;
    } else if (state_ == State::Recording && (!channel_->recording ||
               now - start_ >= voice::kSeconds * 1000)) {
      Stop();
    }
    if (state_ != State::Recording && now - start_ > 15000) Error(L"语音处理超时");
    return;
  }
  DWORD result = voice::kInvalid;
  GetExitCodeProcess(process_, &result);
  if (result == voice::kDevice) return Error(L"无法录音，请检查麦克风和系统权限");
  if (result == voice::kQuiet) return Error(L"没有听清，请重试");
  if (result != voice::kOk) return Error(L"离线识别失败，请检查语音包");
  channel_->text[sizeof(channel_->text) - 1] = 0;
  wchar_t wide[4096]{};
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, channel_->text, -1,
                          wide, ARRAYSIZE(wide)) <= 1) return Error(L"未获得识别结果");
  text_ = wide;
  state_ = State::Preview;
  Release();
}

void VoicePanel::Scroll(int direction) {
  page_ = std::clamp(page_ + direction, 0, pages_ - 1);
}

void VoicePanel::Paint(HDC dc, RECT body, HFONT detail, UINT dpi) {
  auto px = [dpi](int n) { return MulDiv(n, dpi, 96); };
  InflateRect(&body, -px(14), -px(9));
  RECT footer = body;
  footer.top = footer.bottom - px(23);
  body.bottom = footer.top - px(6);
  const bool recording = state_ == State::Recording;
  const bool preview = state_ == State::Preview;
  std::wstring line = text_;
  std::wstring hint = L"Esc 取消";
  if (state_ == State::Starting) line = L"正在打开麦克风…";
  if (state_ == State::Decoding) line = L"正在离线识别…";
  if (state_ == State::Error) hint = L"F1 重试     Esc 返回";
  if (recording) {
    const int seconds = channel_->samples / voice::kRate;
    line = L"正在聆听   " + std::to_wstring(seconds) + L" / 30 秒";
    hint = L"F1 停止并识别     Esc 取消";
    RECT meter = {body.left, body.bottom - px(10), body.right, body.bottom - px(5)};
    SetDCBrushColor(dc, RGB(203, 218, 240));
    FillRect(dc, &meter, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    meter.right = meter.left + MulDiv(meter.right - meter.left,
                                      (std::min)(static_cast<LONG>(channel_->peak), 12000L), 12000);
    SetDCBrushColor(dc, RGB(38, 99, 232));
    FillRect(dc, &meter, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
  }
  SetTextColor(dc, RGB(24, 37, 54));
  if (preview) {
    hint = L"Enter 上屏     Esc 取消";
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    int height = (std::max)(1L, metrics.tmHeight);
    int step = (std::max)(1L, (body.bottom - body.top) / height) * height;
    RECT measure = body;
    constexpr UINT flags = DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL;
    DrawTextW(dc, line.data(), -1, &measure, flags | DT_CALCRECT);
    pages_ = (std::max)(1L, (measure.bottom - measure.top + step - 1) / step);
    page_ = (std::min)(page_, pages_ - 1);
    if (has_original()) hint += L"     F2 恢复原稿";
    if (pages_ > 1)
      hint += L"     ↑↓ " + std::to_wstring(page_ + 1) + L"/" + std::to_wstring(pages_);
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, body.left, body.top, body.right, body.top + step);
    body.top -= page_ * step;
    body.bottom = measure.bottom;
    DrawTextW(dc, line.data(), -1, &body, flags);
    RestoreDC(dc, saved);
  } else {
    DrawTextW(dc, line.data(), -1, &body, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
  }
  SelectObject(dc, detail);
  SetTextColor(dc, RGB(40, 89, 168));
  DrawTextW(dc, hint.data(), -1, &footer, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
}
}  // namespace autoime
