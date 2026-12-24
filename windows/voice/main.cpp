#include "channel.h"
#include "policy.h"

#include <mmsystem.h>
#include <psapi.h>
#include <sherpa-onnx/c-api/c-api.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#pragma comment(lib, "psapi.lib")

namespace voice {
namespace {
constexpr int kBlock = kRate / 20;
constexpr int kBuffers = 8;

uint64_t NowMs() { return GetTickCount64(); }

std::wstring ExeDir() {
  wchar_t path[MAX_PATH]{};
  const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring s(path, n);
  const size_t pos = s.find_last_of(L'\\');
  return pos == std::wstring::npos ? std::wstring() : s.substr(0, pos);
}

std::wstring DirOf(const std::wstring& p) {
  const size_t pos = p.find_last_of(L"\\/");
  return pos == std::wstring::npos ? std::wstring() : p.substr(0, pos);
}

std::string WideToUtf8(const std::wstring& w) {
  if (w.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                    nullptr, 0, nullptr, nullptr);
  if (n <= 0) return std::string();
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                      &out[0], n, nullptr, nullptr);
  return out;
}

std::wstring Utf8ToWide(const std::string& s) {
  if (s.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                    static_cast<int>(s.size()), nullptr, 0);
  if (n <= 0) return std::wstring();
  std::wstring out(static_cast<size_t>(n), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                          static_cast<int>(s.size()), &out[0], n) != n)
    return std::wstring();
  return out;
}

std::string WidePathToUtf8(const std::wstring& p) {
  std::wstring forward = p;
  std::replace(forward.begin(), forward.end(), L'\\', L'/');
  return WideToUtf8(forward);
}

[[maybe_unused]] bool FileExistsW(const std::wstring& p) {
  const DWORD attr = GetFileAttributesW(p.c_str());
  return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool FileExactSizeW(const std::wstring& p, unsigned long long expected_bytes) {
  WIN32_FILE_ATTRIBUTE_DATA d{};
  if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d) ||
      (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
    return false;
  const unsigned long long sz =
      (static_cast<unsigned long long>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
  return sz == expected_bytes;
}

// Frozen T-01 byte sizes (also SHA-256 locked by prepare.ps1) prevent feeding
// truncated/corrupt model files into onnxruntime which could abort the worker.
bool ParaformerFilesOk(const std::wstring& dir) {
  return FileExactSizeW(dir + L"\\encoder.int8.onnx", 165462184ULL) &&
         FileExactSizeW(dir + L"\\decoder.int8.onnx", 71664561ULL) &&
         FileExactSizeW(dir + L"\\tokens.txt", 75756ULL);
}

std::string JsonEscape(const std::string& s) {
  static const char hex[] = "0123456789abcdef";
  std::string out;
  out.reserve(s.size() + 16);
  for (unsigned char c : s) {
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if (c < 0x20) {
      out += "\\u00";
      out.push_back(hex[c >> 4]);
      out.push_back(hex[c & 15]);
    } else {
      out.push_back(static_cast<char>(c));
    }
  }
  return out;
}

double PeakWsMb() {
  PROCESS_MEMORY_COUNTERS pmc{};
  pmc.cb = sizeof(pmc);
  if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
    return static_cast<double>(pmc.PeakWorkingSetSize) / (1024.0 * 1024.0);
  return 0.0;
}

std::string SanitizedHotwordsCsv(const std::wstring& raw) {
  return WideToUtf8(JoinHotwords(SanitizeHotwordList(raw)));
}

struct PcmBuffer {
  std::vector<float> samples;
  int rate = kRate;
  bool Load(const std::wstring& path) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    _fseeki64(f, 0, SEEK_END);
    const long long sz = _ftelli64(f);
    if (sz <= 0 || sz > 12000000) { fclose(f); return false; }
    _fseeki64(f, 0, SEEK_SET);
    std::vector<char> bytes(static_cast<size_t>(sz));
    const size_t got = fread(bytes.data(), 1, bytes.size(), f);
    fclose(f);
    if (got != bytes.size()) return false;
    const SherpaOnnxWave* wave =
        SherpaOnnxReadWaveFromBinaryData(bytes.data(), static_cast<int>(bytes.size()));
    if (!wave || wave->sample_rate <= 0 || wave->num_samples <= 0) {
      if (wave) SherpaOnnxFreeWave(wave);
      return false;
    }
    rate = wave->sample_rate;
    samples.assign(wave->samples, wave->samples + wave->num_samples);
    SherpaOnnxFreeWave(wave);
    return true;
  }
};

std::string FunAsrUserPrompt() {
  // UTF-8 of "语音转写：" written as hex bytes to avoid source charset issues.
  return std::string("\xe8\xaf\xad\xe9\x9f\xb3\xe8\xbd\xac\xe5\x86\x99\xef\xbc\x9a");
}

struct OfflineConfigHolder {
  const SherpaOnnxOfflineRecognizer* rec = nullptr;
  std::string encoder_adaptor, llm, embedding, tokenizer, sv_model, sv_tokens, hotwords;
  std::string sys_prompt, user_prompt, language;

  ~OfflineConfigHolder() {
    if (rec) SherpaOnnxDestroyOfflineRecognizer(rec);
  }

  bool Init(int model_kind, const std::wstring& sv_dir,
            const std::wstring& funasr_dir, const std::string& hotwords_csv) {
    hotwords = hotwords_csv;
    sys_prompt = "You are a helpful assistant.";
    user_prompt = FunAsrUserPrompt();
    language.clear();
    SherpaOnnxOfflineRecognizerConfig config{};
    config.feat_config.sample_rate = kRate;
    config.feat_config.feature_dim = 80;
    config.model_config.num_threads = 2;
    config.model_config.provider = "cpu";
    config.decoding_method = "greedy_search";
    if (model_kind == kFunAsrNano) {
      encoder_adaptor = WidePathToUtf8(funasr_dir + L"\\encoder_adaptor.int8.onnx");
      llm = WidePathToUtf8(funasr_dir + L"\\llm.int8.onnx");
      embedding = WidePathToUtf8(funasr_dir + L"\\embedding.int8.onnx");
      tokenizer = WidePathToUtf8(funasr_dir + L"\\Qwen3-0.6B");
      if (!FileExactSizeW(funasr_dir + L"\\encoder_adaptor.int8.onnx", 238277200ULL) ||
          !FileExactSizeW(funasr_dir + L"\\llm.int8.onnx", 600339316ULL) ||
          !FileExactSizeW(funasr_dir + L"\\embedding.int8.onnx", 155583106ULL) ||
          !FileExactSizeW(funasr_dir + L"\\Qwen3-0.6B\\tokenizer.json", 11422654ULL) ||
          !FileExactSizeW(funasr_dir + L"\\Qwen3-0.6B\\vocab.json", 2776833ULL) ||
          !FileExactSizeW(funasr_dir + L"\\Qwen3-0.6B\\merges.txt", 1671853ULL))
        return false;
      config.model_config.tokens = "";
      auto& f = config.model_config.funasr_nano;
      f.encoder_adaptor = encoder_adaptor.c_str();
      f.llm = llm.c_str();
      f.embedding = embedding.c_str();
      f.tokenizer = tokenizer.c_str();
      f.system_prompt = sys_prompt.c_str();
      f.user_prompt = user_prompt.c_str();
      f.max_new_tokens = 512;
      f.temperature = 1e-6f;
      f.top_p = 0.8f;
      f.seed = 42;
      f.language = language.c_str();
      f.itn = 1;
      f.hotwords = hotwords.c_str();
    } else {
      if (!FileExactSizeW(sv_dir + L"\\model.int8.onnx", 239233841ULL) ||
          !FileExactSizeW(sv_dir + L"\\tokens.txt", 315894ULL))
        return false;
      sv_model = WidePathToUtf8(sv_dir + L"\\model.int8.onnx");
      sv_tokens = WidePathToUtf8(sv_dir + L"\\tokens.txt");
      config.model_config.sense_voice = {sv_model.c_str(), "auto", 1};
      config.model_config.tokens = sv_tokens.c_str();
    }
    rec = SherpaOnnxCreateOfflineRecognizer(&config);
    return rec != nullptr;
  }
};

bool IsQuietAudio(const std::vector<float>& audio, int rate) {
  return std::count_if(audio.begin(), audio.end(), [](float v) {
           return std::abs(v) > 0.005f;
         }) < rate / 100;
}

int DecodeWithHolder(const OfflineConfigHolder& h, const std::vector<float>& audio,
                     int rate, std::string* out_text, uint64_t* decode_ms) {
  if (rate <= 0 || rate > 192000 || audio.size() > size_t(rate) * kSeconds) return kInvalid;
  if (IsQuietAudio(audio, rate)) return kQuiet;
  const uint64_t t0 = NowMs();
  int status = kModel;
  if (h.rec) {
    if (const auto* stream = SherpaOnnxCreateOfflineStream(h.rec)) {
      SherpaOnnxAcceptWaveformOffline(stream, rate, audio.data(), static_cast<int>(audio.size()));
      SherpaOnnxDecodeOfflineStream(h.rec, stream);
      if (const auto* result = SherpaOnnxGetOfflineStreamResult(stream)) {
        const std::string text = result->text ? result->text : "";
        if (text.find_first_not_of(" \t\r\n") != std::string::npos) {
          *out_text = text;
          status = text.size() < 4096 ? kOk : kModel;
        } else {
          status = kQuiet;
        }
        SherpaOnnxDestroyOfflineRecognizerResult(result);
      }
      SherpaOnnxDestroyOfflineStream(stream);
    }
  }
  if (decode_ms) *decode_ms = NowMs() - t0;
  return status;
}

struct OnlineStreamSession {
  const SherpaOnnxOnlineRecognizer* rec = nullptr;
  const SherpaOnnxOnlineStream* stream = nullptr;
  std::string encoder_u8, decoder_u8, tokens_u8;

  ~OnlineStreamSession() {
    if (stream) SherpaOnnxDestroyOnlineStream(stream);
    if (rec) SherpaOnnxDestroyOnlineRecognizer(rec);
  }

  bool Create(const std::wstring& dir) {
    encoder_u8 = WidePathToUtf8(dir + L"\\encoder.int8.onnx");
    decoder_u8 = WidePathToUtf8(dir + L"\\decoder.int8.onnx");
    tokens_u8 = WidePathToUtf8(dir + L"\\tokens.txt");
    if (!ParaformerFilesOk(dir)) return false;
    SherpaOnnxOnlineRecognizerConfig cfg{};
    cfg.feat_config.sample_rate = kRate;
    cfg.feat_config.feature_dim = 80;
    cfg.model_config.paraformer.encoder = encoder_u8.c_str();
    cfg.model_config.paraformer.decoder = decoder_u8.c_str();
    cfg.model_config.tokens = tokens_u8.c_str();
    cfg.model_config.num_threads = 2;
    cfg.model_config.provider = "cpu";
    cfg.decoding_method = "greedy_search";
    cfg.enable_endpoint = 0;
    rec = SherpaOnnxCreateOnlineRecognizer(&cfg);
    if (!rec) return false;
    stream = SherpaOnnxCreateOnlineStream(rec);
    return stream != nullptr;
  }

  bool Push(const float* data, int n, bool input_finished, std::string* text,
            uint64_t* decode_wall_ms) {
    if (!rec || !stream) return false;
    if (data && n > 0) {
      SherpaOnnxOnlineStreamAcceptWaveform(stream, kRate, data, n);
    }
    if (input_finished) SherpaOnnxOnlineStreamInputFinished(stream);
    const uint64_t t0 = NowMs();
    while (SherpaOnnxIsOnlineStreamReady(rec, stream))
      SherpaOnnxDecodeOnlineStream(rec, stream);
    if (decode_wall_ms) *decode_wall_ms = NowMs() - t0;
    const auto* r = SherpaOnnxGetOnlineStreamResult(rec, stream);
    if (r && r->text) *text = r->text;
    if (r) SherpaOnnxDestroyOnlineRecognizerResult(r);
    return true;
  }
};

struct Recorder {
  HWAVEIN device = nullptr;
  WAVEHDR headers[kBuffers]{};
  short pcm[kBuffers][kBlock]{};

  void CloseDevice(Channel* channel) {
    if (device) {
      waveInReset(device);
      for (auto& h : headers)
        if (h.dwFlags & WHDR_PREPARED) waveInUnprepareHeader(device, &h, sizeof(h));
      waveInClose(device);
      device = nullptr;
    }
    if (channel) {
      InterlockedExchange(&channel->device_held, 0);
      InterlockedExchange(&channel->recording, 0);
    }
  }

  ~Recorder() { CloseDevice(nullptr); }

  int Capture(Channel* channel, std::vector<float>* samples,
              std::deque<float>* stream_in, std::mutex* stream_mu,
              std::condition_variable* stream_cv) {
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, kRate, kRate * 2, 2, 16, 0};
    if (waveInOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL)) {
      device = nullptr;
      return kDevice;
    }
    InterlockedExchange(&channel->device_held, 1);
    for (int i = 0; i < kBuffers; ++i) {
      auto& h = headers[i];
      h.lpData = reinterpret_cast<char*>(pcm[i]);
      h.dwBufferLength = sizeof(pcm[i]);
      if (waveInPrepareHeader(device, &h, sizeof(h)) ||
          waveInAddBuffer(device, &h, sizeof(h))) {
        CloseDevice(channel);
        return kDevice;
      }
    }
    if (channel->stop || channel->cancel) {
      CloseDevice(channel);
      return kQuiet;
    }
    if (waveInStart(device)) {
      CloseDevice(channel);
      return kDevice;
    }
    InterlockedExchange(&channel->recording, 1);
    DWORD start = GetTickCount();
    int i = 0;
    bool done = false;
    while (samples->size() < kRate * kSeconds) {
      const DWORD now = GetTickCount();
      if (now - static_cast<DWORD>(channel->heartbeat) > kHeartbeatTimeoutMs) {
        CloseDevice(channel);
        return kInvalid;
      }
      if (channel->cancel) {
        CloseDevice(channel);
        return kQuiet;
      }
      if (!done && (channel->stop || now - start >= kSeconds * 1000)) {
        if (waveInReset(device)) { CloseDevice(channel); return kDevice; }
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
        if (stream_in && stream_mu) {
          std::lock_guard<std::mutex> lk(*stream_mu);
          stream_in->push_back(value / 32768.f);
        }
      }
      if (stream_cv) stream_cv->notify_one();
      InterlockedExchange(&channel->peak, peak);
      InterlockedExchange(&channel->samples, static_cast<LONG>(samples->size()));
      if (done) {
        h.dwBytesRecorded = 0;
      } else if (waveInAddBuffer(device, &h, sizeof(h))) {
        CloseDevice(channel);
        return kDevice;
      }
      i = (i + 1) % kBuffers;
    }
    CloseDevice(channel);
    return kOk;
  }
};

struct LiveStreamWorker {
  std::thread th;
  std::mutex mu;
  std::condition_variable cv;
  std::deque<float> queue;
  bool finished = false;

  void Start(Channel* channel, const std::wstring& dir) {
    const uint32_t sess = static_cast<uint32_t>(channel->session_id);
    th = std::thread([this, channel, dir, sess] {
      OnlineStreamSession s;
      if (!s.Create(dir)) return;
      std::string text;
      while (true) {
        {
          std::unique_lock<std::mutex> lk(mu);
          cv.wait(lk, [&] { return !queue.empty() || finished; });
          if (queue.empty() && finished) break;
          const size_t take = (std::min)(queue.size(), static_cast<size_t>(kRate / 10));
          std::vector<float> chunk(queue.begin(), queue.begin() + take);
          queue.erase(queue.begin(), queue.begin() + take);
          lk.unlock();
          uint64_t wms = 0;
          s.Push(chunk.data(), static_cast<int>(chunk.size()), false, &text, &wms);
        }
        if (channel->cancel || channel->session_id != static_cast<LONG>(sess)) return;
        if (text.find_first_not_of(" \t\r\n") != std::string::npos) {
          InterlockedIncrement(&channel->partial_seq);
          std::memset(channel->partial_text, 0, sizeof(channel->partial_text));
          const size_t copy_n = (std::min)(text.size(), sizeof(channel->partial_text) - 1);
          std::memcpy(channel->partial_text, text.data(), copy_n);
          InterlockedExchange(&channel->partial_is_final, 0);
          InterlockedIncrement(&channel->partial_seq);
        }
      }
      std::vector<float> rest;
      {
        std::lock_guard<std::mutex> lk(mu);
        rest.assign(queue.begin(), queue.end());
        queue.clear();
      }
      if (!rest.empty()) s.Push(rest.data(), static_cast<int>(rest.size()), true, &text, nullptr);
      else s.Push(nullptr, 0, true, &text, nullptr);
      if (!channel->cancel && !text.empty() &&
          text.find_first_not_of(" \t\r\n") != std::string::npos) {
        InterlockedIncrement(&channel->partial_seq);
        std::memset(channel->partial_text, 0, sizeof(channel->partial_text));
        const size_t copy_n = (std::min)(text.size(), sizeof(channel->partial_text) - 1);
        std::memcpy(channel->partial_text, text.data(), copy_n);
        InterlockedExchange(&channel->partial_is_final, 0);
        InterlockedIncrement(&channel->partial_seq);
      }
    });
  }

  void StopAndJoin() {
    {
      std::lock_guard<std::mutex> lk(mu);
      finished = true;
    }
    cv.notify_one();
    if (th.joinable()) th.join();
  }

  ~LiveStreamWorker() { StopAndJoin(); }
};

int RunWavMode(int argc, wchar_t** argv) {
  const std::wstring wav_path = argv[2];
  std::wstring model_dir = L".\\funasr-nano";
  std::wstring sv_dir = L".";
  std::string model_name = "sensevoice";
  std::wstring hotwords_raw;
  bool json = false;
  int repeat = 1;
  for (int i = 3; i < argc; ++i) {
    const std::wstring a = argv[i];
    auto next = [&]() -> std::wstring { return (i + 1 < argc) ? argv[++i] : std::wstring(); };
    if (a == L"--model") model_name = WideToUtf8(next());
    else if (a == L"--model-dir") model_dir = next();
    else if (a == L"--sv-dir") sv_dir = next();
    else if (a == L"--hotwords") hotwords_raw = next();
    else if (a == L"--repeat") repeat = (std::max)(1, (std::min)(50, _wtoi(next().c_str())));
    else if (a == L"--json") json = true;
  }
  const int kind = (model_name == "funasr-nano") ? kFunAsrNano : kSenseVoice;
  PcmBuffer pcm;
  if (!pcm.Load(wav_path)) return kInvalid;
  if (pcm.rate != kRate || pcm.samples.size() > size_t(pcm.rate) * kSeconds) return kInvalid;
  if (IsQuietAudio(pcm.samples, pcm.rate)) {
    if (json)
      std::printf("{\"model\":\"%s\",\"exit_code\":2,\"load_ms\":0,\"decode_ms\":0,\"peak_ws_mb\":%.2f,\"repeats\":[],\"text\":\"\"}\n",
                  model_name.c_str(), PeakWsMb());
    return kQuiet;
  }

  const std::string hot_csv = (kind == kFunAsrNano) ? SanitizedHotwordsCsv(hotwords_raw) : std::string();
  const uint64_t load_t0 = NowMs();
  OfflineConfigHolder h;
  if (!h.Init(kind, sv_dir, model_dir, hot_csv)) return kModel;
  const uint64_t load_ms = NowMs() - load_t0;

  if (json) {
    std::string reps = "[";
    std::string last_text;
    uint64_t last_decode_ms = 0;
    int final_status = kOk;
    for (int r = 0; r < repeat; ++r) {
      std::string text;
      uint64_t dec_ms = 0;
      const uint64_t wall_t0 = NowMs();
      const int st = DecodeWithHolder(h, pcm.samples, pcm.rate, &text, &dec_ms);
      const uint64_t wall_ms = NowMs() - wall_t0;
      if (st != kOk) final_status = st;
      last_text = text;
      last_decode_ms = dec_ms;
      if (r) reps += ",";
      reps += "{\"decode_ms\":" + std::to_string(dec_ms) + ",\"wall_ms\":" +
              std::to_string(wall_ms) + ",\"status\":" + std::to_string(st) +
              ",\"text\":\"" + JsonEscape(text) + "\"}";
    }
    reps += "]";
    std::printf("{\"model\":\"%s\",\"exit_code\":%d,\"load_ms\":%llu,\"decode_ms\":%llu,\"hotword_count\":%zu,\"peak_ws_mb\":%.2f,\"text\":\"%s\",\"repeats\":%s}\n",
                model_name.c_str(), final_status,
                static_cast<unsigned long long>(load_ms),
                static_cast<unsigned long long>(last_decode_ms),
                SanitizeHotwordList(hotwords_raw).size(), PeakWsMb(),
                JsonEscape(last_text).c_str(), reps.c_str());
    return final_status;
  } else {
    std::string text;
    const int st = DecodeWithHolder(h, pcm.samples, pcm.rate, &text, nullptr);
    if (st == kOk) std::puts(text.c_str());
    return st;
  }
}

int RunStreamWavMode(int argc, wchar_t** argv) {
  const std::wstring wav_path = argv[2];
  std::wstring pa_dir = L".\\paraformer";
  int chunk_ms = 100;
  for (int i = 3; i < argc; ++i) {
    const std::wstring a = argv[i];
    if (a == L"--model-dir" && i + 1 < argc) pa_dir = argv[++i];
    else if (a == L"--chunk-ms" && i + 1 < argc) chunk_ms = _wtoi(argv[++i]);
  }
  if (chunk_ms < 20 || chunk_ms > 1000) return kInvalid;
  PcmBuffer pcm;
  if (!pcm.Load(wav_path)) return kInvalid;
  if (pcm.rate != kRate) return kInvalid;
  const uint64_t load_t0 = NowMs();
  OnlineStreamSession s;
  if (!s.Create(pa_dir)) return kModel;
  const uint64_t load_ms = NowMs() - load_t0;

  const int chunk = kRate * chunk_ms / 1000;
  const uint64_t t_start = NowMs();
  std::string latest;
  uint64_t first_partial_sim_ms = 0, first_partial_wall_ms = 0;
  bool first_partial = true;
  uint64_t fed_samples = 0;
  uint64_t partial_count = 0;
  for (size_t pos = 0; pos < pcm.samples.size(); pos += static_cast<size_t>(chunk)) {
    const int n = static_cast<int>((std::min)(pcm.samples.size() - pos, static_cast<size_t>(chunk)));
    std::string prev = latest;
    s.Push(pcm.samples.data() + pos, n, false, &latest, nullptr);
    fed_samples += static_cast<uint64_t>(n);
    if (latest != prev) ++partial_count;
    if (first_partial && !latest.empty()) {
      first_partial = false;
      first_partial_sim_ms = fed_samples * 1000 / kRate;
      first_partial_wall_ms = NowMs() - t_start;
    }
  }
  const uint64_t tail_t0 = NowMs();
  std::vector<float> tail_silence(kRate * 3 / 5, 0.0f);  // 600ms simulated release tail
  s.Push(tail_silence.data(), static_cast<int>(tail_silence.size()), true, &latest, nullptr);
  const uint64_t tail_decode_ms = NowMs() - tail_t0;
  std::printf("{\"model\":\"paraformer\",\"exit_code\":0,\"load_ms\":%llu,\"partial_count\":%llu,\"first_partial_sim_ms\":%llu,\"first_partial_wall_ms\":%llu,\"tail_decode_ms\":%llu,\"wall_ms\":%llu,\"peak_ws_mb\":%.2f,\"text\":\"%s\"}\n",
              static_cast<unsigned long long>(load_ms),
              static_cast<unsigned long long>(partial_count),
              static_cast<unsigned long long>(first_partial_sim_ms),
              static_cast<unsigned long long>(first_partial_wall_ms),
              static_cast<unsigned long long>(tail_decode_ms),
              static_cast<unsigned long long>(NowMs() - t_start), PeakWsMb(),
              JsonEscape(latest).c_str());
  return latest.empty() ? kQuiet : kOk;
}

struct PreheatShared {
  std::mutex mu;
  std::condition_variable cv;
  std::unique_ptr<OfflineConfigHolder> rec;
  bool done = false;
  bool ok = false;
  uint64_t ms = 0;
};

int RunCapture(int argc, wchar_t** argv) {
  if (argc < 3) return kInvalid;
  HANDLE mapping = reinterpret_cast<HANDLE>(_wcstoui64(argv[2], nullptr, 10));
  auto* channel = static_cast<Channel*>(
      MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(Channel)));
  if (!channel) return kInvalid;
  const std::wstring base = L".";
  const int model_kind = (channel->model_kind == kFunAsrNano) ? kFunAsrNano : kSenseVoice;
  const std::wstring funasr_dir = L".\\funasr-nano";
  const std::wstring para_dir = L".\\paraformer";
  (void)base;

  std::string hot_csv;
  if (channel->use_hotwords && model_kind == kFunAsrNano) {
    channel->hotwords[sizeof(channel->hotwords) - 1] = 0;
    hot_csv = SanitizedHotwordsCsv(Utf8ToWide(channel->hotwords));
  }
  SecureZeroMemory(channel->hotwords, sizeof(channel->hotwords));

  auto preheat_state = std::make_shared<PreheatShared>();
  std::thread preheat_th;
  if (channel->preheat) {
    const std::string hw = hot_csv;
    preheat_th = std::thread([preheat_state, model_kind, hw] {
      const uint64_t t0 = NowMs();
      auto h = std::make_unique<OfflineConfigHolder>();
      const bool ok = h->Init(model_kind, L".", L".\\funasr-nano",
                              model_kind == kFunAsrNano ? hw : std::string());
      std::unique_ptr<OfflineConfigHolder> keep = std::move(h);
      {
        std::lock_guard<std::mutex> lk(preheat_state->mu);
        preheat_state->ms = NowMs() - t0;
        if (keep && ok) preheat_state->rec = std::move(keep);
        preheat_state->ok = ok;
        preheat_state->done = true;
      }
      preheat_state->cv.notify_all();
    });
  }

  std::unique_ptr<LiveStreamWorker> stream_worker;
  if (channel->enable_stream && ParaformerFilesOk(para_dir)) {
    stream_worker = std::make_unique<LiveStreamWorker>();
    stream_worker->Start(channel, para_dir);
  }

  std::vector<float> audio;
  audio.reserve(kRate * kSeconds);
  int status = kOk;
  // Test/staging injection of an authorized WAV into the REAL worker pipeline
  // without opening a microphone. Never writes audio to disk or network. When
  // set and unreadable, fails explicitly (never silently falls back to mic).
  wchar_t sim_wav[MAX_PATH]{};
  const DWORD sim_n = GetEnvironmentVariableW(L"AUTOIME_VOICE_SIM_WAV", sim_wav, MAX_PATH);
  // Any non-empty SIM_WAV env setting (including overlong value that did not fit
  // the probe buffer) selects simulated mode and NEVER opens a real mic.
  if (sim_n > 0) {
    InterlockedExchange(&channel->sim_active, 1);
    PcmBuffer pcm;
    const bool loaded = (sim_n < MAX_PATH) && pcm.Load(sim_wav) && pcm.rate == kRate;
    if (!loaded) {
      if (stream_worker) stream_worker->StopAndJoin();
      if (preheat_th.joinable()) preheat_th.detach();
      InterlockedExchange(&channel->recording, 0);
      InterlockedExchange(&channel->device_held, 0);
      SecureZeroMemory(channel->text, sizeof(channel->text));
      UnmapViewOfFile(channel);
      CloseHandle(mapping);
      ExitProcess(kInvalid);
    }
    int speed_ms_per_block = 6;  // 50ms audio per simulated block, 6ms wall feed
    wchar_t spbuf[16]{};
    if (GetEnvironmentVariableW(L"AUTOIME_VOICE_SIM_STEP_MS", spbuf, 16) > 0)
      speed_ms_per_block = (std::max)(1, (std::min)(50, _wtoi(spbuf)));
    InterlockedExchange(&channel->recording, 1);
    timeBeginPeriod(1);
    const uint64_t feed_t0 = NowMs();
    size_t pos = 0;
    const size_t block = kRate / 20;
    int cancel_rc = 0;
    while (pos < pcm.samples.size() && audio.size() < kRate * kSeconds) {
      if (channel->cancel) { cancel_rc = 1; break; }
      const uint64_t real_now = NowMs();
      if (real_now - static_cast<uint64_t>(channel->heartbeat) > kHeartbeatTimeoutMs &&
          channel->heartbeat > 0) {
        cancel_rc = 2;  // heartbeat lost -> release session immediately
        break;
      }
      if (channel->stop && pos > 0) break;  // user pressed stop early
      const size_t n = (std::min)(block, pcm.samples.size() - pos);
      audio.insert(audio.end(), pcm.samples.begin() + pos, pcm.samples.begin() + pos + n);
      if (stream_worker) {
        {
          std::lock_guard<std::mutex> lk(stream_worker->mu);
          for (size_t k = 0; k < n; ++k)
            stream_worker->queue.push_back(pcm.samples[pos + k]);
        }
        stream_worker->cv.notify_one();
      }
      pos += n;
      InterlockedExchange(&channel->samples, static_cast<LONG>(audio.size()));
      // step_ms<=2 means unpaced fast-forward simulated clock feed (avoids the
      // 15.6ms Windows timer tick quantizing 600 blocks to ~9.4s wall).
      if (speed_ms_per_block > 2) Sleep(static_cast<DWORD>(speed_ms_per_block));
    }
    timeEndPeriod(1);
    (void)feed_t0;
    // Simulated capture released BEFORE final decode (device never opened).
    InterlockedExchange(&channel->recording, 0);
    InterlockedExchange(&channel->device_held, 0);
    if (stream_worker) stream_worker->StopAndJoin();
    if (cancel_rc) {
      if (preheat_th.joinable()) preheat_th.detach();
      UnmapViewOfFile(channel);
      CloseHandle(mapping);
      ExitProcess(static_cast<UINT>(cancel_rc == 2 ? kInvalid : kQuiet));
    }
    const bool capped_or_done =
        (audio.size() >= size_t(kRate) * kSeconds) || (pos >= pcm.samples.size());
    status = (channel->stop || capped_or_done) ? kOk : kQuiet;
  } else {
    Recorder rec;
    status = rec.Capture(channel, &audio,
                         stream_worker ? &stream_worker->queue : nullptr,
                         stream_worker ? &stream_worker->mu : nullptr,
                         stream_worker ? &stream_worker->cv : nullptr);
    if (stream_worker) stream_worker->StopAndJoin();
  }
  if (stream_worker) stream_worker->StopAndJoin();

  const bool cancelled = (status != kOk) || channel->cancel != 0;
  if (cancelled && preheat_th.joinable()) {
    // Detach: worker process exits right after unmap; shared state keeps
    // background load safe until ExitProcess reclaims everything.
    preheat_th.detach();
    SecureZeroMemory(channel->text, sizeof(channel->text));
    UnmapViewOfFile(channel);
    CloseHandle(mapping);
    std::fflush(stdout);
    ExitProcess(status == kOk ? kQuiet : static_cast<UINT>(status));
  }
  if (preheat_th.joinable()) preheat_th.join();

  std::string final_text;
  int decode_ms = 0;
  if (status == kOk) {
    if (!preheat_state->done) {
      // Cold path (no preheat): load recognizer after mic released.
      const uint64_t t0 = NowMs();
      preheat_state->rec = std::make_unique<OfflineConfigHolder>();
      preheat_state->ok = preheat_state->rec->Init(
          model_kind, L".", L".\\funasr-nano", model_kind == kFunAsrNano ? hot_csv : std::string());
      preheat_state->ms = NowMs() - t0;
      if (!preheat_state->ok && model_kind != kSenseVoice) {
        preheat_state->rec = std::make_unique<OfflineConfigHolder>();
        preheat_state->ok = preheat_state->rec->Init(kSenseVoice, L".", L"", "");
      }
    } else if (!preheat_state->ok && model_kind != kSenseVoice) {
      preheat_state->rec = std::make_unique<OfflineConfigHolder>();
      preheat_state->ok = preheat_state->rec->Init(kSenseVoice, L".", L"", "");
    }
    if (preheat_state->rec && preheat_state->ok) {
      uint64_t dms = 0;
      status = DecodeWithHolder(*preheat_state->rec, audio, kRate, &final_text, &dms);
      decode_ms = static_cast<int>(dms);
      // Non-crash enhanced decode failure retries once on standard SenseVoice.
      if (status == kModel && model_kind != kSenseVoice) {
        OfflineConfigHolder std_h;
        if (std_h.Init(kSenseVoice, L".", L"", "")) {
          std::string std_text;
          uint64_t std_dms = 0;
          const int sst = DecodeWithHolder(std_h, audio, kRate, &std_text, &std_dms);
          if (sst == kOk || sst == kQuiet) {
            status = sst;
            final_text = std_text;
            decode_ms = static_cast<int>(std_dms);
          }
        }
      }
    } else {
      status = kModel;
    }
  }

  InterlockedExchange(&channel->preheat_ms, static_cast<LONG>(preheat_state->ms));
  InterlockedExchange(&channel->decode_ms, decode_ms);
  if (status == kOk && !final_text.empty()) {
    if (final_text.size() < sizeof(channel->text)) {
      std::memcpy(channel->text, final_text.data(), final_text.size() + 1);
      InterlockedExchange(&channel->partial_is_final, 1);
    } else {
      status = kModel;
    }
  }
  if (status != kOk) SecureZeroMemory(channel->text, sizeof(channel->text));
  std::fprintf(stderr,
               "voice_metrics model=%d samples=%lld decode_ms=%d preheat_ms=%ld status=%d device_held=%ld partial_seq=%ld sim_active=%ld\n",
               model_kind, static_cast<long long>(audio.size()), decode_ms,
               static_cast<long>(channel->preheat_ms), status,
               static_cast<long>(channel->device_held),
               static_cast<long>(channel->partial_seq),
               static_cast<long>(channel->sim_active));
  std::fflush(stderr);
  UnmapViewOfFile(channel);
  CloseHandle(mapping);
  return status;
}

}  // namespace
}  // namespace voice

int wmain(int argc, wchar_t** argv) {
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
  if (argc == 2 && wcscmp(argv[1], L"--probe-device") == 0) {
    // Open/close format check only: no waveInStart, zero audio captured.
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, voice::kRate, voice::kRate * 2, 2, 16, 0};
    HWAVEIN dev = nullptr;
    const MMRESULT rc = waveInOpen(&dev, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL);
    const bool opened = (rc == MMSYSERR_NOERROR && dev != nullptr);
    const MMRESULT crc = opened ? waveInClose(dev) : MMSYSERR_NOERROR;
    std::printf("{\"waveInOpen_rc\":%u,\"opened\":%s,\"closed\":%s,\"devices\":%u}\n",
                static_cast<unsigned>(rc), opened ? "true" : "false",
                (opened ? crc == MMSYSERR_NOERROR : false) ? "true" : "false",
                static_cast<unsigned>(waveInGetNumDevs()));
    return 0;
  }
  if (argc >= 3 && wcscmp(argv[1], L"--wav") == 0) return voice::RunWavMode(argc, argv);
  if (argc >= 3 && wcscmp(argv[1], L"--stream-wav") == 0) return voice::RunStreamWavMode(argc, argv);
  if (argc >= 3 && wcscmp(argv[1], L"--capture") == 0) return voice::RunCapture(argc, argv);
  return voice::kInvalid;
}
