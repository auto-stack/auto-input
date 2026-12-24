#pragma once

#include <windows.h>

namespace voice {
constexpr int kRate = 16000;
constexpr int kSeconds = 30;
enum ExitCode { kOk, kDevice, kQuiet, kModel, kInvalid };
enum ModelKind { kSenseVoice = 0, kFunAsrNano = 1 };

// One anonymous mapping per utterance. Only read text after the worker exits.
// The worker never receives a window, TSF object or any editor contents.
// Interim partial_text is preview-only and is never committed by the IME.
// hotwords is a local sanitized whitelist CSV; never sent off the machine.
struct Channel {
  volatile LONG stop;
  volatile LONG samples;
  volatile LONG peak;
  volatile LONG recording;
  volatile LONG heartbeat;
  char text[4096];
  volatile LONG device_held;
  volatile LONG session_id;
  volatile LONG enable_stream;
  volatile LONG model_kind;
  volatile LONG use_hotwords;
  volatile LONG preheat;
  volatile LONG partial_seq;
  volatile LONG partial_is_final;
  volatile LONG preheat_ms;
  volatile LONG decode_ms;
  char partial_text[4096];
  char hotwords[512];
  volatile LONG cancel;
  volatile LONG sim_active;
};
}  // namespace voice
