#pragma once

#include "../voice/channel.h"
#include "../voice/policy.h"
#include <string>

namespace autoime {
struct VoiceOptions {
  bool enhanced_offline = false;  // FunASR Nano optional; falls back to SenseVoice
  bool use_hotwords = false;      // explicit local whitelist opt-in
  bool enable_stream = false;     // preview-only interim partials when enabled
  bool preheat = true;            // overlap model load with recording (cancelable)
  std::wstring hotwords;          // raw local setting string; sanitized on use
};

class VoicePanel {
 public:
  enum class State { Hidden, Starting, Recording, Decoding, Preview, Error };
  ~VoicePanel() { Hide(); }
  VoicePanel() = default;
  VoicePanel(const VoicePanel&) = delete;
  VoicePanel& operator=(const VoicePanel&) = delete;

  void SetOptions(const VoiceOptions& options) { options_ = options; }
  const VoiceOptions& options() const { return options_; }
  void Show(const std::wstring& directory);
  void Hide();
  void Cancel();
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
  const std::wstring& original_text() const { return original_text_; }
  // Interim streaming preview (preview-only, never returned by text()).
  const std::wstring& partial_preview() const { return partial_preview_; }
  uint32_t session_id() const { return session_id_; }
  uint64_t last_partial_seq() const { return gate_.last_seq(); }
  bool device_held() const { return channel_ && channel_->device_held != 0; }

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
  std::wstring partial_preview_;
  VoiceOptions options_;
  voice::FragmentGate gate_;
  uint32_t session_id_ = 0;
  int page_ = 0;
  int pages_ = 1;
};
}  // namespace autoime
