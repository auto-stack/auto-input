#pragma once

#include "../voice/channel.h"
#include <string>

namespace autoime {
class VoicePanel {
 public:
  enum class State { Hidden, Starting, Recording, Decoding, Preview, Error };
  ~VoicePanel() { Hide(); }
  VoicePanel() = default;
  VoicePanel(const VoicePanel&) = delete;
  VoicePanel& operator=(const VoicePanel&) = delete;

  void Show(const std::wstring& directory);
  void Hide();
  void Stop();
  void Poll();
  void Paint(HDC dc, RECT body, HFONT detail, UINT dpi);
  void Scroll(int direction);
  // PLAN-026: return AI-rewritten text to voice preview without recording and
  // keep the original transcript recoverable via RestoreOriginal().
  void ShowPreview(const std::wstring& text, const std::wstring& original);
  bool RestoreOriginal();
  bool has_original() const { return !original_text_.empty(); }
  bool visible() const { return state_ != State::Hidden; }
  State state() const { return state_; }
  const std::wstring& text() const { return text_; }

 private:
  bool Start(const std::wstring& directory);
  void Release();
  void Error(const wchar_t* message);
  HANDLE process_ = nullptr;
  voice::Channel* channel_ = nullptr;
  DWORD start_ = 0;
  State state_ = State::Hidden;
  std::wstring text_;
  std::wstring original_text_;
  int page_ = 0;
  int pages_ = 1;
};
}  // namespace autoime
