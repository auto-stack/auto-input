#pragma once

#include <windows.h>

namespace voice {
constexpr int kRate = 16000;
constexpr int kSeconds = 30;
enum ExitCode { kOk, kDevice, kQuiet, kModel, kInvalid };

// One anonymous mapping per utterance. Only read text after the worker exits.
// The worker never receives a window, TSF object or any editor contents.
struct Channel {
  volatile LONG stop;
  volatile LONG samples;
  volatile LONG peak;
  volatile LONG recording;
  volatile LONG heartbeat;
  char text[4096];
};
}  // namespace voice
