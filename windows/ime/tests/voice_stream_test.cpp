// PLAN-027 native fixture case `voice_stream` (AC-02 / V-02).
// Tests pure fragment/idle/TTL/clock policies and VoicePanel against simulated
// child processes. Never opens a microphone, never builds binaries on demand.
#include "../ime.h"
#include "../voice_panel.h"
#include "../voice_diff.h"
#include "../../voice/policy.h"

#include <atomic>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct StreamChecker {
  int* checks = nullptr;
  int failures = 0;
  void Check(bool ok, const char* label) {
    if (checks) ++(*checks);
    if (!ok) {
      ++failures;
      std::printf("FAIL voice_stream [%s]\n", label);
    }
  }
};

void SeqlockWritePartial(voice::Channel* ch, const char* utf8, LONG final_flag) {
  InterlockedIncrement(&ch->partial_seq);  // odd: writer active
  std::memset(ch->partial_text, 0, sizeof(ch->partial_text));
  const size_t n = (std::min)(strlen(utf8), sizeof(ch->partial_text) - 1);
  std::memcpy(ch->partial_text, utf8, n);
  InterlockedExchange(&ch->partial_is_final, final_flag);
  InterlockedIncrement(&ch->partial_seq);  // even: publish
}

}  // namespace

// Called from SimulateVoice in key_router_test.cpp with already-mapped channel.
int RunSimulatedVoiceChild(HANDLE mapping, voice::Channel* channel, bool stream_mode,
                          const wchar_t* fail_mode) {
  if (fail_mode && wcscmp(fail_mode, L"device") == 0) {
    InterlockedExchange(&channel->recording, 0);
    InterlockedExchange(&channel->device_held, 0);
    UnmapViewOfFile(channel);
    CloseHandle(mapping);
    return voice::kDevice;
  }
  InterlockedExchange(&channel->recording, 1);
  InterlockedExchange(&channel->device_held, 1);
  if (fail_mode && wcscmp(fail_mode, L"model") == 0) {
    const DWORD start = GetTickCount();
    while (!channel->stop && !channel->cancel && GetTickCount() - start < 3000) Sleep(5);
    InterlockedExchange(&channel->recording, 0);
    InterlockedExchange(&channel->device_held, 0);
    UnmapViewOfFile(channel);
    CloseHandle(mapping);
    return voice::kModel;
  }
  if (fail_mode && wcscmp(fail_mode, L"exit") == 0) {
    InterlockedExchange(&channel->recording, 0);
    InterlockedExchange(&channel->device_held, 0);
    UnmapViewOfFile(channel);
    CloseHandle(mapping);
    return 7;  // abnormal non-exit-code exit
  }

  DWORD start = GetTickCount();
  int step = 0;
  while (!channel->stop && !channel->cancel && GetTickCount() - start < 3000) {
    if (stream_mode) {
      if (step % 8 == 0)
        SeqlockWritePartial(channel, "PARTIAL_ONLY_SENTINEL 部分中间稿一", 0);
      else if (step % 8 == 4)
        SeqlockWritePartial(channel, "PARTIAL_ONLY_SENTINEL 部分中间稿二", 0);
    }
    ++step;
    Sleep(8);
  }
  if (channel->cancel) {
    InterlockedExchange(&channel->recording, 0);
    InterlockedExchange(&channel->device_held, 0);
    std::memset(channel->text, 0, sizeof(channel->text));
    UnmapViewOfFile(channel);
    CloseHandle(mapping);
    return voice::kQuiet;
  }
  if (!channel->stop) {
    InterlockedExchange(&channel->recording, 0);
    InterlockedExchange(&channel->device_held, 0);
    UnmapViewOfFile(channel);
    CloseHandle(mapping);
    return voice::kInvalid;
  }
  // Mic released before final text published.
  InterlockedExchange(&channel->recording, 0);
  InterlockedExchange(&channel->device_held, 0);
  if (stream_mode) {
    // Attempt a late partial AFTER final text content staged; VoicePanel must
    // never commit partial_text and must commit only `text` on process exit.
    SeqlockWritePartial(channel, "STALE_PARTIAL_AFTER_STOP", 1);
  }
  strcpy_s(channel->text, "最终整句定稿文字");
  UnmapViewOfFile(channel);
  CloseHandle(mapping);
  return voice::kOk;
}

int TestVoiceStreamFixture(int* checks) {
  StreamChecker c{checks, 0};
  using State = autoime::VoicePanel::State;

  // 1. FragmentGate ordering, session, final and reset invariants.
  {
    voice::FragmentGate gate;
    gate.BeginSession(42);
    c.Check(gate.Apply(42, 1, false, L"p1"), "seq 1 partial accepted");
    c.Check(!gate.Apply(42, 1, false, L"p1-dup"), "duplicate sequence rejected");
    c.Check(!gate.Apply(42, 0, false, L"p0"), "zero sequence rejected");
    c.Check(gate.Apply(42, 3, false, L"p3"), "seq 3 accepted");
    c.Check(!gate.Apply(42, 2, false, L"p2-late") && gate.last_text() == L"p3",
            "late out-of-order fragment cannot overwrite newer preview");
    c.Check(!gate.Apply(99, 99, false, L"other-session") && gate.last_text() == L"p3",
            "other session fragment rejected");
    c.Check(gate.Apply(42, 4, true, L"final-text") && gate.finalized(),
            "final fragment accepted and marks finalized");
    c.Check(!gate.Apply(42, 5, false, L"after-final") && gate.last_text() == L"final-text",
            "post-final partial cannot overwrite final text");
    gate.Reset();
    c.Check(!gate.Apply(42, 6, false, L"after-close") && gate.last_text().empty(),
            "fragments after window close are dropped");
    gate.BeginSession(43);
    c.Check(gate.Apply(43, 1, false, L"new-session-p1") &&
                !gate.Apply(42, 7, false, L"old-session-still-rejected") &&
                gate.last_text() == L"new-session-p1",
            "new session accepts own fragments and rejects prior session");
  }

  // 2. IdleModelCachePolicy simulated clock TTL and single-instance bounds.
  {
    voice::IdleModelCachePolicy clamped(60000);
    c.Check(clamped.ttl_ms() == 30000, "idle cache TTL clamped to <=30s");
    voice::IdleModelCachePolicy cache(5000);
    cache.Store(0, 100000);
    c.Check(cache.instances() == 1 && !cache.mic_held(), "cached model never holds microphone");
    cache.Store(1, 101000);
    c.Check(cache.instances() == 1, "second model replaces slot instead of parallel instances");
    cache.Touch(106000);  // expiry now at 111000
    c.Check(!cache.Poll(110999) && cache.instances() == 1, "idle cache alive at TTL-1ms");
    c.Check(cache.Poll(111000) && cache.instances() == 0 && cache.evictions() == 1,
            "idle cache evicts at TTL boundary");
    c.Check(!cache.Poll(111001) && cache.evictions() == 1, "no double eviction after release");
    cache.Store(1, 200000);
    c.Check(cache.Expired(150000) && cache.Poll(150000),
            "clock rollback safely expires cached model");
    cache.Store(0, 300000);
    cache.Evict();
    c.Check(cache.instances() == 0, "explicit close/cancel releases cached model immediately");
  }

  // 3. SimulatedCaptureClock 30s recording cap and 2.5s heartbeat boundary.
  {
    voice::SimulatedCaptureClock clk(1000000, 30);
    clk.Advance(29999);
    c.Check(!clk.ShouldAutoStop(), "29.999s does not auto-stop 30s cap");
    clk.Advance(1);
    c.Check(clk.ShouldAutoStop(), "30.000s triggers auto-stop boundary");
    clk.Beat();
    clk.Advance(2500);
    c.Check(!clk.HeartbeatExpired(), "heartbeat alive at 2500ms");
    clk.Advance(1);
    c.Check(clk.HeartbeatExpired(), "heartbeat stale after 2500ms");
  }

  // 4. Hotword whitelist sanitizer bounds and injection rejection.
  {
    const std::wstring wide_bad = L"ok1, \"bad\"term, 'single'quote, ctrl\tterm, bad<tag>, 重复, 重复";
    const auto cleaned = voice::SanitizeHotwordList(wide_bad);
    c.Check(cleaned.size() == 2 && cleaned[0] == L"ok1" && cleaned[1] == L"重复",
            "hotword sanitizer drops quote/control/angle-bracket entries and dedupes");
    std::wstring many = L"t1，t2；t3\nt4,t5,t6,t7,t8,t9,t10";
    const auto capped = voice::SanitizeHotwordList(many);
    c.Check(capped.size() == 8 && capped.back() == L"t8",
            "hotword list capped at 8 across full/half-width separators");
    const std::wstring long_term(30, L'字');
    const auto long_out = voice::SanitizeHotwordList(long_term + L",short");
    c.Check(long_out.size() == 1 && long_out[0] == L"short",
            "hotword longer than 64 UTF-8 bytes rejected");
  }

  // 4b. UserSettings voice defaults and persistence round-trip in isolated ini.
  {
    autoime::UserSettings def_s;
    c.Check(!def_s.voice_enhanced_offline && !def_s.voice_hotwords_enabled &&
                !def_s.voice_stream_preview && def_s.voice_preheat &&
                def_s.voice_hotword_terms.empty(),
            "voice enhanced/hotwords/stream default off and preheat default on");
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring ini_w = std::wstring(tmp) + L"autoime-voice-settings-" +
        std::to_wstring(GetCurrentProcessId()) + L".ini";
    char ini_mb[MAX_PATH]{};
    WideCharToMultiByte(CP_UTF8, 0, ini_w.c_str(), -1, ini_mb, MAX_PATH, nullptr, nullptr);
    autoime::UserSettings custom_s = def_s;
    custom_s.voice_enhanced_offline = true;
    custom_s.voice_hotwords_enabled = true;
    custom_s.voice_stream_preview = true;
    custom_s.voice_preheat = false;
    custom_s.voice_hotword_terms = "AutoInput,AutoLang";
    std::string serr;
    autoime::UserSettings loaded_s;
    const bool saved = autoime::SaveUserSettings(ini_mb, &custom_s, &serr);
    const bool loaded = saved && autoime::LoadUserSettings(ini_mb, &loaded_s, &serr);
    c.Check(loaded && autoime::SameSettingsValues(custom_s, loaded_s) &&
                loaded_s.voice_hotword_terms == "AutoInput,AutoLang",
            "voice settings persist and round-trip in isolated ini");
    DeleteFileW(ini_w.c_str());
    autoime::UserSettings legacy_s = custom_s;
    // Legacy ini without new voice keys loads defaults.
    {
      FILE* f = nullptr;
      const std::wstring legacy_ini = std::wstring(tmp) + L"autoime-voice-legacy-" +
          std::to_wstring(GetCurrentProcessId()) + L".ini";
      if (_wfopen_s(&f, legacy_ini.c_str(), L"wb") == 0 && f) {
        fputs("version=1\ntraditional=0\n", f);
        fclose(f);
      }
      char lmb[MAX_PATH]{};
      WideCharToMultiByte(CP_UTF8, 0, legacy_ini.c_str(), -1, lmb, MAX_PATH, nullptr, nullptr);
      autoime::UserSettings ls;
      const bool lok = autoime::LoadUserSettings(lmb, &ls, &serr);
      c.Check(lok && ls.voice_stream_preview == false && ls.voice_enhanced_offline == false &&
                  ls.voice_preheat == true, "legacy ini missing voice keys loads compatible defaults");
      DeleteFileW(legacy_ini.c_str());
    }
    (void)legacy_s;
  }

  // 5. BuildVoiceDiffSummary pure diff summary.
  {
    const auto d = autoime::BuildVoiceDiffSummary(L"嗯 那个 我们写代码", L"我们写代码。");
    c.Check(d.hunks >= 1 && d.text.find(L"差异（") != std::wstring::npos,
            "cleanup diff reports non-zero hunks and summary");
    const auto same = autoime::BuildVoiceDiffSummary(L"相同文本", L"相同文本");
    c.Check(same.hunks == 0, "identical cleanup has zero diff hunks");
  }

  // 6. VoicePanel end-to-end with simulated child processes.
  {
    autoime::VoiceOptions opts;
    opts.enable_stream = true;
    opts.enhanced_offline = true;  // fixture simulates enhanced path without mic
    opts.use_hotwords = true;
    opts.preheat = true;
    opts.hotwords = L"AutoInput, LLVM, LLVM";
    const HWND focus = GetFocus();

    auto await_state = [&](autoime::VoicePanel& v, State target, DWORD budget_ms) {
      const DWORD t0 = GetTickCount();
      while (v.state() != target && GetTickCount() - t0 < budget_ms) {
        v.Poll();
        Sleep(5);
      }
      return v.state() == target;
    };

    autoime::VoicePanel v;
    v.SetOptions(opts);
    v.Show(L"sim");
    c.Check(await_state(v, State::Recording, 3000), "simulated stream session enters Recording");
    const uint32_t session_a = v.session_id();
    c.Check(session_a != 0, "session id nonzero for stream session");
    const DWORD pt0 = GetTickCount();
    while (v.partial_preview().empty() && GetTickCount() - pt0 < 2000) {
      v.Poll();
      Sleep(10);
    }
    c.Check(v.partial_preview().find(L"PARTIAL_ONLY_SENTINEL") != std::wstring::npos &&
                v.last_partial_seq() > 0,
            "streaming partial preview populated from worker fragments with positive seq");
    c.Check(v.text().empty(), "intermediate streaming text never enters commit text buffer");

    // Paint partial preview into an offscreen bitmap (GDI path safe).
    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    HBITMAP bmp = CreateCompatibleBitmap(screen_dc, 420, 180);
    HGDIOBJ old = SelectObject(mem_dc, bmp);
    RECT body{0, 0, 420, 180};
    v.Paint(mem_dc, body, static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT)), 96);
    SelectObject(mem_dc, old);
    DeleteObject(bmp);
    DeleteDC(mem_dc);
    ReleaseDC(nullptr, screen_dc);

    v.Stop();
    c.Check(v.state() == State::Decoding, "Stop transitions stream session to Decoding");
    c.Check(await_state(v, State::Preview, 4000), "full-sentence offline decode reaches Preview");
    c.Check(v.text() == L"最终整句定稿文字",
            "final commit text is full-sentence result, not partial or stale fragment");
    c.Check(v.partial_preview().empty() && !v.device_held(),
            "partial preview cleared and device flag released after final decode");
    v.Hide();
    v.Poll();
    c.Check(!v.visible() && v.text().empty(), "closing voice preview clears all text");

    // Cancel during Recording: immediate close, no resurrection on later polls.
    v.Show(L"sim");
    c.Check(await_state(v, State::Recording, 3000), "second session reaches Recording");
    v.Cancel();
    c.Check(!v.visible() && v.state() == State::Hidden, "Cancel immediately hides voice panel");
    Sleep(120);
    for (int i = 0; i < 10; ++i) v.Poll();
    c.Check(!v.visible() && v.text().empty() && !v.device_held(),
            "cancelled child cannot overwrite closed session");

    // Rapid close/reopen creates distinct session; old session text never leaks.
    v.Show(L"sim");
    c.Check(await_state(v, State::Recording, 3000), "rapid reopen session A recording");
    const uint32_t old_sid = v.session_id();
    v.Hide();
    v.Show(L"sim");
    c.Check(await_state(v, State::Recording, 3000) && v.session_id() != old_sid,
            "reopen assigns fresh session id distinct from closed session");
    v.Stop();
    c.Check(await_state(v, State::Preview, 4000) && v.text() == L"最终整句定稿文字",
            "reopened session completes with its own full-sentence final");
    v.Hide();

    // Failure injection: device denied, model corrupt, abnormal child exit.
    const struct { const wchar_t* mode; State expected; } failures[] = {
        {L"device", State::Error}, {L"model", State::Error}, {L"exit", State::Error}};
    for (const auto& f : failures) {
      SetEnvironmentVariableW(L"AUTOIME_VOICE_SIM_FAIL", f.mode);
      autoime::VoiceOptions fopts;
      fopts.enable_stream = false;  // non-stream legacy fallback path too
      v.SetOptions(fopts);
      v.Show(L"sim");
      if (wcscmp(f.mode, L"model") == 0) await_state(v, State::Recording, 2000);
      v.Stop();
      const bool ok = await_state(v, State::Error, 4000);
      c.Check(ok && v.state() == State::Error, "worker failure maps to Error state without commit");
      v.Hide();
    }
    SetEnvironmentVariableW(L"AUTOIME_VOICE_SIM_FAIL", nullptr);
    v.SetOptions(opts);

    // Non-stream legacy session succeeds cleanly.
    autoime::VoiceOptions plain;
    plain.enable_stream = false;
    v.SetOptions(plain);
    v.Show(L"sim");
    c.Check(await_state(v, State::Recording, 3000), "plain legacy session recording");
    v.Stop();
    c.Check(await_state(v, State::Preview, 4000) && v.text() == L"你好，AutoInput。",
            "plain session without stream flag still produces final transcript");
    v.Hide();
    (void)focus;
  }

  return c.failures;
}
