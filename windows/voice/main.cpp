#include "channel.h"

#include <mmsystem.h>
#include <sherpa-onnx/c-api/c-api.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace voice {
namespace {
constexpr int kBlock = kRate / 20;
constexpr int kBuffers = 8;

struct Recorder {
  HWAVEIN device = nullptr;
  WAVEHDR headers[kBuffers]{};
  short pcm[kBuffers][kBlock]{};

  ~Recorder() {
    if (!device) return;
    waveInReset(device);
    for (auto& h : headers)
      if (h.dwFlags & WHDR_PREPARED) waveInUnprepareHeader(device, &h, sizeof(h));
    waveInClose(device);
  }

  int Capture(Channel* channel, std::vector<float>* samples) {
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, kRate, kRate * 2, 2, 16, 0};
    if (waveInOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL)) return kDevice;
    for (int i = 0; i < kBuffers; ++i) {
      auto& h = headers[i];
      h.lpData = reinterpret_cast<char*>(pcm[i]);
      h.dwBufferLength = sizeof(pcm[i]);
      if (waveInPrepareHeader(device, &h, sizeof(h)) ||
          waveInAddBuffer(device, &h, sizeof(h))) return kDevice;
    }
    if (channel->stop) return kQuiet;
    if (waveInStart(device)) return kDevice;
    InterlockedExchange(&channel->recording, 1);
    DWORD start = GetTickCount();
    int i = 0;
    bool done = false;
    while (samples->size() < kRate * kSeconds) {
      const DWORD now = GetTickCount();
      if (now - static_cast<DWORD>(channel->heartbeat) > 2500) return kInvalid;
      if (!done && (channel->stop || now - start >= kSeconds * 1000)) {
        // Return the last partially filled buffer before decoding.
        if (waveInReset(device)) return kDevice;
        done = true;
      }
      auto& h = headers[i];
      if (!(h.dwFlags & WHDR_DONE)) {
        if (done) break;
        Sleep(8);
        continue;
      }
      if (done && !h.dwBytesRecorded) break;
      int peak = 0;
      for (DWORD j = 0; j < h.dwBytesRecorded / sizeof(short); ++j) {
        const int value = pcm[i][j];
        peak = (std::max)(peak, std::abs(value));
        samples->push_back(value / 32768.f);
      }
      InterlockedExchange(&channel->peak, peak);
      InterlockedExchange(&channel->samples, static_cast<LONG>(samples->size()));
      if (done) {
        h.dwBytesRecorded = 0;
      } else if (waveInAddBuffer(device, &h, sizeof(h))) {
        return kDevice;
      }
      i = (i + 1) % kBuffers;
    }
    return kOk;
  }
};

int Decode(const std::vector<float>& audio, int rate, Channel* channel) {
  if (rate <= 0 || rate > 192000 || audio.size() > size_t(rate) * kSeconds) return kInvalid;
  // Reject silence and single clicks before loading the model.
  if (std::count_if(audio.begin(), audio.end(), [](float v) {
        return std::abs(v) > 0.005f;
      }) < rate / 100) return kQuiet;

  SherpaOnnxOfflineRecognizerConfig config{};
  config.feat_config.sample_rate = kRate;
  config.feat_config.feature_dim = 80;
  config.model_config.sense_voice = {"model.int8.onnx", "auto", 1};
  config.model_config.tokens = "tokens.txt";
  config.model_config.num_threads = 2;
  config.model_config.provider = "cpu";
  config.decoding_method = "greedy_search";
  const auto* recognizer = SherpaOnnxCreateOfflineRecognizer(&config);
  if (!recognizer) return kModel;
  int status = kModel;
  if (const auto* stream = SherpaOnnxCreateOfflineStream(recognizer)) {
    SherpaOnnxAcceptWaveformOffline(stream, rate, audio.data(), static_cast<int>(audio.size()));
    SherpaOnnxDecodeOfflineStream(recognizer, stream);
    if (const auto* result = SherpaOnnxGetOfflineStreamResult(stream)) {
      const std::string text = result->text ? result->text : "";
      if (text.find_first_not_of(" \t\r\n") == std::string::npos) status = kQuiet;
      else if (text.size() < sizeof(channel->text)) {
        memcpy(channel->text, text.c_str(), text.size() + 1);
        status = kOk;
      }
      SherpaOnnxDestroyOfflineRecognizerResult(result);
    }
    SherpaOnnxDestroyOfflineStream(stream);
  }
  SherpaOnnxDestroyOfflineRecognizer(recognizer);
  return status;
}
}  // namespace

int Run(int argc, wchar_t** argv) {
  if (argc != 3) return kInvalid;
  std::vector<float> audio;
  if (wcscmp(argv[1], L"--wav") == 0) {
    std::ifstream file(argv[2], std::ios::binary | std::ios::ate);
    if (!file || file.tellg() <= 0 || file.tellg() > 12000000) return kInvalid;
    std::vector<char> bytes(static_cast<size_t>(file.tellg()));
    if (!file.seekg(0).read(bytes.data(), bytes.size())) return kInvalid;
    const auto* wav = SherpaOnnxReadWaveFromBinaryData(bytes.data(), static_cast<int>(bytes.size()));
    if (!wav) return kInvalid;
    const int rate = wav->sample_rate;
    audio.assign(wav->samples, wav->samples + wav->num_samples);
    SherpaOnnxFreeWave(wav);
    Channel result{};
    int status = Decode(audio, rate, &result);
    if (status == kOk) std::puts(result.text);
    return status;
  }
  if (wcscmp(argv[1], L"--capture") != 0) return kInvalid;
  HANDLE mapping = reinterpret_cast<HANDLE>(_wcstoui64(argv[2], nullptr, 10));
  auto* channel = static_cast<Channel*>(
      MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(Channel)));
  if (!channel) return kInvalid;
  audio.reserve(kRate * kSeconds);
  int status = Recorder{}.Capture(channel, &audio);
  InterlockedExchange(&channel->recording, 0);
  if (status == kOk) status = Decode(audio, kRate, channel);
  UnmapViewOfFile(channel);
  CloseHandle(mapping);
  return status;
}
}  // namespace voice

int wmain(int argc, wchar_t** argv) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  return voice::Run(argc, argv);
}
