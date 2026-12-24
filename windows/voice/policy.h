// Pure policy helpers for PLAN-027 voice hotwords, streaming preview and idle
// model cache. Header-only, no sherpa/Win32 dependency; shared by worker, IME and
// native fixture tests.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace voice {

constexpr size_t kMaxHotwords = 8;
constexpr size_t kMaxHotwordUtf8Bytes = 64;
constexpr uint64_t kMaxIdleModelTtlMs = 30000;
constexpr uint64_t kHeartbeatTimeoutMs = 2500;

inline std::wstring TrimSpaces(const std::wstring& s) {
  const size_t a = s.find_first_not_of(L" \t\r\n");
  if (a == std::wstring::npos) return std::wstring();
  const size_t b = s.find_last_not_of(L" \t\r\n");
  return s.substr(a, b - a + 1);
}

// Convert a wide term to UTF-8 byte length without Win32 (UTF-16 code units).
inline size_t Utf8Len(const std::wstring& w) {
  size_t n = 0;
  for (size_t i = 0; i < w.size(); ++i) {
    const unsigned cp = static_cast<unsigned>(w[i]);
    if (cp < 0x80) n += 1;
    else if (cp < 0x800) n += 2;
    else if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < w.size() &&
             static_cast<unsigned>(w[i + 1]) >= 0xDC00 &&
             static_cast<unsigned>(w[i + 1]) <= 0xDFFF) {
      n += 4;
      ++i;
    } else {
      n += 3;
    }
  }
  return n;
}

// Bounded local whitelist sanitizer: splits on comma/semicolon/newline (ASCII or
// full-width comma), strips control/quotes, caps count and UTF-8 byte length and
// deduplicates. Never reads a lexicon file itself.
inline std::vector<std::wstring> SanitizeHotwordList(const std::wstring& raw,
                                                    size_t max_terms = kMaxHotwords) {
  std::vector<std::wstring> out;
  const size_t cap = (std::min)(max_terms, kMaxHotwords);
  std::wstring cur;
  auto flush = [&]() {
    std::wstring t = TrimSpaces(cur);
    cur.clear();
    if (t.empty() || out.size() >= cap) return;
    bool bad = false;
    for (size_t i = 0; i < t.size(); ++i) {
      const unsigned ch = static_cast<unsigned>(t[i]);
      if (ch < 0x20 || ch == 0x7F || t[i] == L'"' || t[i] == L'\'' || t[i] == L'`' ||
          t[i] == L'<' || t[i] == L'>') {
        bad = true;
        break;
      }
    }
    if (bad || Utf8Len(t) > kMaxHotwordUtf8Bytes) return;
    for (const auto& e : out)
      if (e == t) return;
    out.push_back(t);
  };
  for (size_t i = 0; i < raw.size(); ++i) {
    const wchar_t c = raw[i];
    if (c == L',' || c == L';' || c == L'\n' || c == L'\r') {
      flush();
    } else if (static_cast<unsigned short>(c) == 0xFF0C ||
               static_cast<unsigned short>(c) == 0xFF1B) {  // full-width ， / ；
      flush();
    } else {
      cur.push_back(c);
    }
  }
  flush();
  return out;
}

inline std::wstring JoinHotwords(const std::vector<std::wstring>& terms) {
  std::wstring out;
  for (const auto& t : terms) {
    if (!out.empty()) out.push_back(L',');
    out += t;
  }
  return out;
}

// Sequence- and session-bound streaming fragment gate. Intermediate fragments
// only preview; a final fragment closes the gate so later partials (even with
// larger sequence numbers) or stale sessions can never overwrite the final.
class FragmentGate {
 public:
  void BeginSession(uint32_t session_id) {
    session_ = session_id;
    last_seq_ = 0;
    finalized_ = false;
    last_text_.clear();
  }
  void Reset() {
    session_ = 0;
    last_seq_ = 0;
    finalized_ = false;
    last_text_.clear();
  }
  bool Apply(uint32_t session, uint64_t seq, bool is_final,
             const std::wstring& text) {
    if (session_ == 0 || session != session_ || finalized_ || seq == 0 ||
        seq <= last_seq_)
      return false;
    last_seq_ = seq;
    last_text_ = text;
    if (is_final) finalized_ = true;
    return true;
  }

  uint32_t session_id() const { return session_; }
  uint64_t last_seq() const { return last_seq_; }
  bool finalized() const { return finalized_; }
  const std::wstring& last_text() const { return last_text_; }

 private:
  uint32_t session_ = 0;
  uint64_t last_seq_ = 0;
  bool finalized_ = false;
  std::wstring last_text_;
};

// Model-only bounded idle cache policy: at most one recognizer slot, bounded TTL
// (<=30s), no microphone ownership. Simulated clock drives deterministic
// boundary tests without loading models.
class IdleModelCachePolicy {
 public:
  explicit IdleModelCachePolicy(uint64_t ttl_ms = kMaxIdleModelTtlMs)
      : ttl_ms_((std::min)((std::max)(ttl_ms, uint64_t(100)), kMaxIdleModelTtlMs)) {}

  void Store(int model_kind, uint64_t now_ms) {
    model_kind_ = model_kind;
    last_touch_ms_ = now_ms;
    ++loads_;
  }
  void Touch(uint64_t now_ms) {
    if (model_kind_ < 0) return;
    last_touch_ms_ = now_ms;
  }
  bool Expired(uint64_t now_ms) const {
    if (model_kind_ < 0) return false;
    return now_ms < last_touch_ms_ || (now_ms - last_touch_ms_) >= ttl_ms_;
  }
  bool Poll(uint64_t now_ms) {
    if (!Expired(now_ms)) return false;
    Evict();
    return true;
  }
  void Evict() {
    if (model_kind_ < 0) return;
    model_kind_ = -1;
    last_touch_ms_ = 0;
    ++evictions_;
  }

  int model_kind() const { return model_kind_; }
  size_t instances() const { return model_kind_ >= 0 ? 1u : 0u; }
  bool mic_held() const { return false; }
  uint64_t ttl_ms() const { return ttl_ms_; }
  size_t loads() const { return loads_; }
  size_t evictions() const { return evictions_; }

 private:
  uint64_t ttl_ms_;
  int model_kind_ = -1;
  uint64_t last_touch_ms_ = 0;
  size_t loads_ = 0;
  size_t evictions_ = 0;
};

// Deterministic simulated capture clock for 30s limit and heartbeat release.
class SimulatedCaptureClock {
 public:
  explicit SimulatedCaptureClock(uint64_t start_ms = 1000000, int limit_seconds = 30)
      : now_ms_(start_ms), record_start_ms_(start_ms), heartbeat_ms_(start_ms),
        limit_seconds_(limit_seconds) {}
  void Advance(uint64_t delta_ms) { now_ms_ += delta_ms; }
  void Beat() { heartbeat_ms_ = now_ms_; }
  bool ShouldAutoStop() const {
    return now_ms_ >= record_start_ms_ &&
           (now_ms_ - record_start_ms_) >= static_cast<uint64_t>(limit_seconds_) * 1000;
  }
  bool HeartbeatExpired() const {
    return now_ms_ >= heartbeat_ms_ &&
           (now_ms_ - heartbeat_ms_) > kHeartbeatTimeoutMs;
  }
  uint64_t now_ms() const { return now_ms_; }

 private:
  uint64_t now_ms_;
  uint64_t record_start_ms_;
  uint64_t heartbeat_ms_;
  int limit_seconds_;
};

}  // namespace voice
