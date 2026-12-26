// AutoIME automated fixture (PLAN-070 T-01).
//
// Replays the TSF callback shapes that PLAN-069 left unverified, against the
// real KeyRouter used in production:
//   * Test -> Test -> Down        (repeated Test callback)
//   * Down only                   (hosts that skip Test)
//   * Test -> Down ... repeated   (keyboard auto-repeat)
//   * Test, focus change, Down    (late callback from the previous focus)
// plus modifier ownership (Ctrl/Alt/Win/AltGr), Shift-click mode switching,
// Shift+letter case, sensitive scopes, idle vs composing keys and the
// payload-free diagnostics contract.
//
// Exit code 0 = all cases pass, 5 = at least one case failed.
// Optional subset: `autoime_fixture.exe case_a case_b` (default: all cases).
#include "../candidate_layout.h"
#include "../candidate_window.h"
#include "../deployment.h"
#include "../diag.h"
#include "../edit_model.h"
#include "../english_candidates.h"
#include "../emoji_panel.h"
#include "../symbol_panel.h"
#include "../key_router.h"
#include "../rime_engine.h"
#include "../user_settings.h"
#include "programming_vocabulary_test.h"
#include "../../engine/personal_lexicon.h"
#include "../../engine/personal_reading.h"
#include "../../engine/personal_service.h"
#include "../../engine/engine_dialogs.h"
#include "../../engine/engine_ui.h"
#include "../../engine/profile_backup.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace ipc = autoime::ipc;

// The engine adapter calls ImeLog for structural diagnostics (the DLL owns the
// real implementation). The fixture writes them to stderr only, mirroring
// autoime_deploy: payload-free by contract.
void ImeLog(const char* fmt, ...) {
  if (!std::getenv("AUTOIME_FIXTURE_LOG")) return;
  va_list args;
  va_start(args, fmt);
  std::fprintf(stderr, "[engine] ");
  std::vfprintf(stderr, fmt, args);
  std::fprintf(stderr, "\n");
  va_end(args);
}

// The production DLL owns g_hInst (dllmain.cpp). The fixture links the same
// CandidateWindow code for the PLAN-078 T-06 window oracle, so it supplies the
// module handle itself.
HINSTANCE g_hInst = nullptr;
bool TestSegmentTsfCommit(const std::string& resources, const std::string& profile);
int RunSimulatedVoiceChild(HANDLE mapping, voice::Channel* channel, bool stream_mode,
                          const wchar_t* fail_mode);
bool TestVocabularyIdsUnique();
int TestStrokePanel(int* checks);
int TestStrokeEditFixture(int* checks);

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                        \
  do {                                                                     \
    ++g_checks;                                                            \
    if (!(cond)) {                                                         \
      ++g_failures;                                                        \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
    }                                                                      \
  } while (0)

struct FakeTarget final : IKeyTarget {
  bool composing = false;
  bool ascii = false;
  bool sensitive = false;
  bool ready = true;
  bool after_digit = false;
  bool programmer = false;
  bool accept = true;
  int ops = 0;
  int toggles = 0;
  int cancels = 0;
  int last_keysym = -1;
  int last_mask = -1;
  // PLAN-004 F6: whether the last ProcessKey was answered by a ready engine.
  bool answered = true;

  bool Composing() override { return composing; }
  bool AsciiMode() override { return ascii; }
  bool EngineReady() override { return ready; }
  bool Sensitive() override { return sensitive; }
  bool CaretFollowsDigit() override { return after_digit; }
  bool ProgrammerMode() override { return programmer; }
  bool ProcessKey(int keysym, int mask) override {
    ++ops;
    last_keysym = keysym;
    last_mask = mask;
    return accept;
  }
  bool EngineAnsweredLastKey() override { return answered; }
  void ToggleMode() override {
    ++toggles;
    ascii = !ascii;
  }
  void CancelComposition() override {
    ++cancels;
    composing = false;
  }
};

KeyEvent Make(WPARAM vk, bool shift = false, bool ctrl = false, bool alt = false,
              bool win = false, bool repeat = false) {
  KeyEvent key;
  key.vk = vk;
  key.mods.shift = shift;
  key.mods.ctrl = ctrl;
  key.mods.alt = alt;
  key.mods.win = win;
  key.repeat = repeat;
  return key;
}

void CaseRepeatedTestProcessesOnce() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  const KeyEvent n = Make('N');
  const RouteDecision first = r.OnTestKeyDown(n, 1);
  const RouteDecision second = r.OnTestKeyDown(n, 1);
  CHECK(first.eat && second.eat);
  CHECK(t.ops == 0);  // Test must never advance the engine
  const RouteDecision down = r.OnKeyDown(n, 1);
  CHECK(down.eat);
  CHECK(t.ops == 1);
  CHECK(t.last_keysym == 'n');
}

void CaseContextualDecimalPoint() {
  FakeTarget target;
  KeyRouter router;
  router.SetTarget(&target);
  CHECK(!router.OnKeyDown(Make('5'), 1).eat);
  const KeyEvent period = Make(VK_OEM_PERIOD);
  CHECK(router.OnTestKeyDown(period, 1).eat);
  target.after_digit = true;  // caret moved without a key callback
  CHECK(router.OnTestKeyDown(period, 1).reason ==
        RouteReason::kPassDecimalPoint);
  CHECK(!router.OnKeyDown(period, 1).eat);
  CHECK(target.ops == 0);
  CHECK(!router.OnKeyDown(Make('4'), 1).eat);
  target.composing = true;
  CHECK(router.OnKeyDown(period, 1).reason == RouteReason::kEatComposingKey);
  target.composing = false;
  CHECK(router.OnKeyDown(Make(VK_OEM_PERIOD, true), 1).eat);
  CHECK(target.last_keysym == '>');
  target.after_digit = false;
  router.OnFocus(2, true);
  CHECK(router.OnKeyDown(period, 1).reason == RouteReason::kPassStaleContext);
  CHECK(router.OnKeyDown(period, 2).reason == RouteReason::kEatPunctuation);
}

void CaseDownOnlyProcessesOnce() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  const RouteDecision d = r.OnKeyDown(Make('N'), 1);
  CHECK(d.eat && t.ops == 1 && t.last_keysym == 'n');
}

void CaseAutoRepeatProcessesEachPress() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  const KeyEvent first = Make('N');
  const KeyEvent repeat = Make('N', false, false, false, false, true);
  r.OnTestKeyDown(first, 1);
  r.OnKeyDown(first, 1);
  r.OnTestKeyDown(repeat, 1);
  r.OnKeyDown(repeat, 1);
  CHECK(t.ops == 2);
  // Down-only host auto-repeat.
  FakeTarget t2;
  KeyRouter r2;
  r2.SetTarget(&t2);
  r2.OnKeyDown(first, 1);
  r2.OnKeyDown(repeat, 1);
  CHECK(t2.ops == 2);
}

void CaseStaleFocusCallbackDropped() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  const KeyEvent n = Make('N');
  CHECK(r.OnTestKeyDown(n, 1).eat);
  r.OnFocus(2, true);
  const RouteDecision late = r.OnKeyDown(n, 1);  // still tagged with old focus
  CHECK(!late.eat);
  CHECK(t.ops == 0);
  const RouteDecision fresh = r.OnKeyDown(n, 2);
  CHECK(fresh.eat);
  CHECK(t.ops == 1);
  // A Test from the old generation is dropped too.
  CHECK(!r.OnTestKeyDown(n, 1).eat);
}

void CaseShortcutsStayWithHost() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  const KeyEvent ctrl_s = Make('S', false, true);
  const KeyEvent alt_tab = Make(VK_TAB, false, false, true);
  const KeyEvent win = Make('E', false, false, false, true);
  const KeyEvent altgr = Make('E', false, true, true);  // Ctrl+Alt = AltGr
  CHECK(!r.OnKeyDown(ctrl_s, 1).eat);
  CHECK(!r.OnKeyDown(alt_tab, 1).eat);
  CHECK(!r.OnKeyDown(win, 1).eat);
  CHECK(!r.OnKeyDown(altgr, 1).eat);
  CHECK(t.ops == 0);
}

void CaseShiftClickTogglesMode() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  r.OnKeyDown(Make(VK_SHIFT, true), 1);
  r.OnKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 1);
  CHECK(t.ascii);
  // In English mode Shift+letter is the host's own capital letter.
  const KeyEvent shift_letter = Make('A', true);
  r.OnKeyDown(Make(VK_SHIFT, true), 1);
  r.OnKeyDown(shift_letter, 1);
  r.OnKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 1);
  CHECK(t.ops == 0);
  // Back in Chinese mode Shift+letter keeps its case for the engine and does
  // not toggle the mode.
  t.ascii = false;
  r.OnKeyDown(Make(VK_SHIFT, true), 1);
  r.OnKeyDown(shift_letter, 1);
  r.OnKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 1);
  CHECK(t.ops == 1);
  CHECK(t.last_keysym == 'A');
  CHECK(t.last_mask == 1);
  // Ctrl+Shift is a chord, not a click.
  r.OnKeyDown(Make(VK_SHIFT, true, true), 1);
  r.OnKeyUp(Make(VK_SHIFT, true, true), 1);
  CHECK(t.toggles == 1);
}

void CaseShiftClickCancelsComposition() {
  FakeTarget t;
  t.composing = true;
  KeyRouter r;
  r.SetTarget(&t);
  r.OnKeyDown(Make(VK_SHIFT, true), 1);
  r.OnKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.cancels == 1);
  CHECK(t.toggles == 1);
}

void CaseSensitiveAndUnreadyPassThrough() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  t.sensitive = true;
  CHECK(!r.OnKeyDown(Make('N'), 1).eat);
  CHECK(!r.OnTestKeyDown(Make('N'), 1).eat);
  CHECK(t.ops == 0);
  t.sensitive = false;
  t.ready = false;
  CHECK(!r.OnKeyDown(Make('N'), 1).eat);
  CHECK(t.ops == 0);
}

void CaseAsciiModeTypesDirectly() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  t.ascii = true;
  CHECK(!r.OnKeyDown(Make('N'), 1).eat);
  CHECK(t.ops == 0);
  t.ascii = false;
  CHECK(r.OnKeyDown(Make('N'), 1).eat);
  CHECK(t.ops == 1);
}

void CaseIdleKeysStayWithHost() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  const WPARAM idle[] = {VK_SPACE, '1', VK_ESCAPE, VK_RETURN, VK_BACK,
                         VK_LEFT,  VK_PRIOR, VK_NEXT, VK_TAB};
  for (WPARAM vk : idle) CHECK(!r.OnKeyDown(Make(vk), 1).eat);
  CHECK(!r.OnKeyDown(Make(VK_F1), 1).eat);
  CHECK(t.ops == 0);
}

void CaseComposingKeysAreConsumed() {
  FakeTarget t;
  t.composing = true;
  KeyRouter r;
  r.SetTarget(&t);
  const WPARAM composing[] = {VK_SPACE, '1',  VK_ESCAPE, VK_RETURN,
                              VK_BACK,  VK_LEFT, VK_PRIOR,  VK_NEXT,
                              VK_TAB,   VK_OEM_COMMA};
  for (WPARAM vk : composing) CHECK(r.OnKeyDown(Make(vk), 1).eat);
  CHECK(t.ops == 10);
}

void CasePunctuationFollowsMode() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  CHECK(r.OnKeyDown(Make(VK_OEM_COMMA), 1).eat);  // Chinese punctuation
  t.ascii = true;
  CHECK(!r.OnKeyDown(Make(VK_OEM_COMMA), 1).eat);  // English punctuation
}

void CaseGeneratedKeysymMapping() {
  CHECK(KeysymForVk('A', false) == 'a');
  CHECK(KeysymForVk('A', true) == 'A');
  CHECK(KeysymForVk(VK_SPACE, false) == 0x20);
  CHECK(KeysymForVk(VK_ESCAPE, false) == 0xff1b);
  CHECK(KeysymForVk(VK_F1, false) == 0);
  CHECK(RimeModifierMask(Make('A', true).mods) == 1);
  CHECK(RimeModifierMask(Make('A', false, true, true).mods) == 12);
}

// PLAN-073 T-07 follow-up: a host may consume the Test callback and never send
// the matching KeyDown. Shift+symbol must still mark Shift as used, otherwise
// the Shift release in such hosts is misread as a mode click.
void CaseShiftTestOnlyDoesNotToggleMode() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  r.OnKeyDown(Make(VK_SHIFT, true), 1);
  const RouteDecision test = r.OnTestKeyDown(Make(VK_OEM_1, true), 1);
  CHECK(test.eat);
  CHECK(t.ops == 0);  // Test must not advance the engine
  r.OnKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 0);
  CHECK(!t.ascii);
  // Control: a real bare Shift click still toggles the mode.
  r.OnKeyDown(Make(VK_SHIFT, true), 1);
  r.OnKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 1);
  // Down-only hosts keep the existing contract: Down marks Shift used too.
  t.toggles = 0;
  t.ascii = false;
  r.OnKeyDown(Make(VK_SHIFT, true), 1);
  r.OnKeyDown(Make(VK_OEM_PLUS, true), 1);
  r.OnKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 0);
}

void CaseCuasShiftTestOnlySequenceTogglesOnce() {
  // CUAS/IMM32 host: OnTestKeyDown(Shift) -> OnTestKeyUp(Shift) without OnKeyDown/OnKeyUp.
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  CHECK(!r.OnTestKeyDown(Make(VK_SHIFT, true), 1).eat);
  r.OnTestKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 1);
  CHECK(t.ascii);
  // TSF native host: OnTestKeyDown -> OnKeyDown -> OnTestKeyUp -> OnKeyUp toggles once.
  r.OnTestKeyDown(Make(VK_SHIFT, true), 1);
  r.OnKeyDown(Make(VK_SHIFT, true), 1);
  r.OnTestKeyUp(Make(VK_SHIFT, true), 1);
  r.OnKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 2);
  CHECK(!t.ascii);
  // CUAS chord: OnTestKeyDown(Shift) -> OnTestKeyDown('A') -> OnTestKeyUp(Shift) no toggle.
  r.OnTestKeyDown(Make(VK_SHIFT, true), 1);
  r.OnTestKeyDown(Make('A', true), 1);
  r.OnTestKeyUp(Make(VK_SHIFT, true), 1);
  CHECK(t.toggles == 2);
}

// PLAN-073 T-07: the keysym must be the character the user sees, because
// Rime's punctuator maps characters (not the shift bit) to punctuation.
void CaseShiftSymbolMapping() {
  CHECK(KeysymForVk(VK_OEM_1, false) == ';');
  CHECK(KeysymForVk(VK_OEM_1, true) == ':');
  CHECK(KeysymForVk(VK_OEM_PLUS, false) == '=');
  CHECK(KeysymForVk(VK_OEM_PLUS, true) == '+');
  CHECK(KeysymForVk(VK_OEM_2, true) == '?');
  CHECK(KeysymForVk(VK_OEM_3, true) == '~');
  CHECK(KeysymForVk(VK_OEM_4, true) == '{');
  CHECK(KeysymForVk(VK_OEM_5, true) == '|');
  CHECK(KeysymForVk(VK_OEM_6, true) == '}');
  CHECK(KeysymForVk(VK_OEM_7, true) == '"');
  CHECK(KeysymForVk(VK_OEM_COMMA, true) == '<');
  CHECK(KeysymForVk(VK_OEM_PERIOD, true) == '>');
  CHECK(KeysymForVk(VK_OEM_MINUS, true) == '_');
  CHECK(KeysymForVk('1', false) == '1');
  CHECK(KeysymForVk('1', true) == '!');
  CHECK(KeysymForVk('9', true) == '(');
  CHECK(KeysymForVk('0', true) == ')');
}

// PLAN-073 T-07: shifted symbols take the punctuation path in Chinese idle
// mode and keep the shifted character while composing; digits stay with the
// host when unshifted, and English mode never intercepts either.
void CaseShiftSymbolRouting() {
  FakeTarget t;
  KeyRouter r;
  r.SetTarget(&t);
  CHECK(r.OnKeyDown(Make(VK_OEM_1, true), 1).eat);
  CHECK(t.last_keysym == ':' && t.last_mask == 1);
  CHECK(r.OnKeyDown(Make(VK_OEM_PLUS, true), 1).eat);
  CHECK(t.last_keysym == '+' && t.last_mask == 1);
  CHECK(r.OnKeyDown(Make('1', true), 1).eat);
  CHECK(t.last_keysym == '!' && t.last_mask == 1);
  CHECK(!r.OnKeyDown(Make('1'), 1).eat);
  CHECK(!r.OnKeyDown(Make('0'), 1).eat);
  t.ascii = true;
  CHECK(!r.OnKeyDown(Make(VK_OEM_1, true), 1).eat);
  CHECK(!r.OnKeyDown(Make('1', true), 1).eat);
  t.ascii = false;
  t.composing = true;
  CHECK(r.OnKeyDown(Make(VK_OEM_1, true), 1).eat);
  CHECK(t.last_keysym == ':');
  CHECK(r.OnKeyDown(Make('3', true), 1).eat);
  CHECK(t.last_keysym == '#');
}

// The diagnostics log produced while driving a full synthetic key session
// must contain no key codes, pre-edit, selection or committed text.
void CaseDiagnosticsArePayloadFree() {
  char temp[MAX_PATH]{};
  GetTempPathA(MAX_PATH, temp);
  char path[MAX_PATH]{};
  std::snprintf(path, sizeof(path), "%sautoime-fixture-%lu.log", temp,
                static_cast<unsigned long>(GetCurrentProcessId()));
  DeleteFileA(path);
  diag::Init(path);
  {
    FakeTarget t;
    KeyRouter r;
    r.SetTarget(&t);
    const char* payloads[] = {"nihao", "mima", "你好", "密码", "payload"};
    for (const char* p : payloads) {
      KeyEvent key = Make(static_cast<WPARAM>(
          toupper(static_cast<unsigned char>(p[0]))));
      r.OnTestKeyDown(key, 1);
      r.OnKeyDown(key, 1);
    }
    r.OnKeyDown(Make(VK_SHIFT, true), 1);
    r.OnKeyUp(Make(VK_SHIFT, true), 1);
    r.OnKeyDown(Make(VK_ESCAPE), 1);
    r.OnKeyDown(Make('1'), 1);
    r.OnFocus(2, false);
    r.OnKeyDown(Make('N'), 1);
  }
  FILE* f = std::fopen(path, "rb");
  CHECK(f != nullptr);
  std::string content;
  if (f) {
    char buf[4096];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) content.append(buf, n);
    std::fclose(f);
  }
  for (const char* payload : {"nihao", "mima", "\xE4\xBD\xA0\xE5\xA5\xBD",
                              "\xE5\xAF\x86\xE7\xA0\x81", "payload", "vk="})
    CHECK(content.find(payload) == std::string::npos);
  CHECK(content.find("stage=key") != std::string::npos);
  // Closed vocabulary: every emitted code token is one of the known ones.
  const char* allowed[] = {"test_eat",      "test_pass", "op",
                           "op_declined",   "pass",      "stale_dropped",
                           "repeat",        "latency_us", "shift_click_toggle",
                           "in",            "out",       "reset"};
  size_t pos = 0;
  int lines = 0;
  while (pos < content.size()) {
    const size_t end = content.find('\n', pos);
    const std::string line = content.substr(
        pos, end == std::string::npos ? std::string::npos : end - pos);
    pos = end == std::string::npos ? content.size() : end + 1;
    ++lines;
    CHECK(line.size() < 200);
    const size_t code_at = line.find("code=");
    CHECK(code_at != std::string::npos);
    if (code_at == std::string::npos) continue;
    std::string code = line.substr(code_at + 5);
    const size_t space = code.find(' ');
    if (space != std::string::npos) code = code.substr(0, space);
    bool known = false;
    for (const char* a : allowed) known = known || code == a;
    CHECK(known);
  }
  CHECK(lines > 0);
  diag::Shutdown();
}

// T-02: the commit/pre-edit combinations decide whether the prefix is
// written once, a new composition opens after it, or the original text is
// restored.
void CaseCompositionApplyPlan() {
  using autoime::EditAction;
  using autoime::PlanCompositionApply;
  CHECK(PlanCompositionApply(true, false, true) == EditAction::kCommit);
  CHECK(PlanCompositionApply(true, false, false) ==
        EditAction::kCommitThenCompose);
  CHECK(PlanCompositionApply(false, true, false) == EditAction::kCompose);
  CHECK(PlanCompositionApply(false, true, true) == EditAction::kRestore);
  // An empty commit string never writes anything.
  CHECK(PlanCompositionApply(true, true, true) == EditAction::kRestore);
}

// T-02: emoji and the surrounding text survive UTF-8 -> UTF-16 conversion.
void CaseEmojiConversionKeepsPrefixAndSuffix() {
  // U+7532 U+1F600 U+4E59 = 甲😀乙
  const std::string utf8 = "\xE7\x94\xB2\xF0\x9F\x98\x80\xE4\xB9\x99";
  const std::wstring wide = autoime::Utf8ToUtf16(utf8);
  CHECK(wide.size() == 4);  // 甲 + surrogate pair + 乙
  if (wide.size() == 4) {
    CHECK(wide[0] == 0x7532);
    CHECK(wide[1] == 0xD83D);
    CHECK(wide[2] == 0xDE00);
    CHECK(wide[3] == 0x4E59);
  }
  CHECK(autoime::Utf8ToUtf16("AutoOS").size() == 6);
  CHECK(autoime::Utf8ToUtf16("").empty());
}

void CaseOffsetMapping() {
  using autoime::Utf16OffsetFromUtf8Codepoint;
  CHECK(Utf16OffsetFromUtf8Codepoint("abc", 0) == 0);
  CHECK(Utf16OffsetFromUtf8Codepoint("abc", 2) == 2);
  CHECK(Utf16OffsetFromUtf8Codepoint("abc", 3) == 3);
  CHECK(Utf16OffsetFromUtf8Codepoint("abc", 99) == 3);
  // U+7532 U+1F600 U+4E59 = 甲😀乙
  const std::string emoji = "\xE7\x94\xB2\xF0\x9F\x98\x80\xE4\xB9\x99";
  CHECK(Utf16OffsetFromUtf8Codepoint(emoji, 0) == 0);
  CHECK(Utf16OffsetFromUtf8Codepoint(emoji, 1) == 1);
  CHECK(Utf16OffsetFromUtf8Codepoint(emoji, 2) == 3);  // surrogate pair
  CHECK(Utf16OffsetFromUtf8Codepoint(emoji, 3) == 4);
  CHECK(Utf16OffsetFromUtf8Codepoint(emoji, -1) == 0);
  CHECK(Utf16OffsetFromUtf8Codepoint("", 5) == 0);
}

// PLAN-073 V-07: the production key map must commit the real symbol through
// the real librime engine, not only through the fake target. Resources resolve
// from AUTOIME_RESOURCES_DIR, else from the fixture's own tree.
bool FileExistsA(const std::string& path) {
  const DWORD attrs = GetFileAttributesA(path.c_str());
  return attrs != INVALID_FILE_ATTRIBUTES &&
         !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

std::string ExeDir() {
  char buf[MAX_PATH]{};
  const DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
  std::string path(buf, n);
  const size_t slash = path.find_last_of("\\/");
  return slash == std::string::npos ? path : path.substr(0, slash);
}

void RemoveTree(const std::string& dir) {
  WIN32_FIND_DATAA fd{};
  const std::string pattern = dir + "\\*";
  HANDLE find = FindFirstFileA(pattern.c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) return;
  do {
    const std::string name = fd.cFileName;
    if (name == "." || name == "..") continue;
    const std::string full = dir + "\\" + name;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
      RemoveTree(full);
    else
      DeleteFileA(full.c_str());
  } while (FindNextFileA(find, &fd));
  FindClose(find);
  RemoveDirectoryA(dir.c_str());
}

// ---- UTF-8 path helpers (PLAN-003 review F1 / F5) --------------------------
// The "A" entry points above assume an ASCII temp path. The personal lexicon
// cases also run under a directory with Chinese characters and share one
// compiled profile, so they go through UTF-16 with explicit UTF-8 conversion,
// the same boundary the engine uses.
std::wstring U8ToWide(const std::string& s) {
  if (s.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(),
                                    static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
  if (n > 0)
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                        &out[0], n);
  return out;
}

std::string WideToU8(const std::wstring& s) {
  if (s.empty()) return std::string();
  const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(),
                                    static_cast<int>(s.size()), nullptr, 0,
                                    nullptr, nullptr);
  std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
  if (n > 0)
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                        &out[0], n, nullptr, nullptr);
  return out;
}

std::string TempDirUtf8() {
  wchar_t buf[MAX_PATH + 1]{};
  GetTempPathW(MAX_PATH, buf);
  return WideToU8(buf);
}

bool ExistsUtf8(const std::string& path) {
  return GetFileAttributesW(U8ToWide(path).c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string ReadFileUtf8(const std::string& path) {
  HANDLE h = CreateFileW(U8ToWide(path).c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return std::string();
  std::string out;
  char buffer[8192];
  DWORD n = 0;
  while (ReadFile(h, buffer, sizeof(buffer), &n, nullptr) && n > 0)
    out.append(buffer, n);
  CloseHandle(h);
  return out;
}

// Replaces a small text file (settings fixtures).
void WriteTextFile(const std::string& path, const std::string& text) {
  HANDLE h = CreateFileW(U8ToWide(path).c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD n = 0;
  WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr);
  CloseHandle(h);
}

void RemoveTreeUtf8(const std::string& dir) {
  WIN32_FIND_DATAW fd{};
  HANDLE find = FindFirstFileW(U8ToWide(dir + "\\*").c_str(), &fd);
  if (find != INVALID_HANDLE_VALUE) {
    do {
      const std::wstring name(fd.cFileName);
      if (name == L"." || name == L"..") continue;
      const std::string full = dir + "\\" + WideToU8(name);
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        RemoveTreeUtf8(full);
      else
        DeleteFileW(U8ToWide(full).c_str());
    } while (FindNextFileW(find, &fd));
    FindClose(find);
  }
  RemoveDirectoryW(U8ToWide(dir).c_str());
}

void CasePhraseRollbackRetainsRecovery() {
  const std::string user = TempDirUtf8() + "autoime-phrase-recovery-" +
                           std::to_string(GetCurrentProcessId()) + "-" +
                           std::to_string(GetTickCount64());
  if (!CreateDirectoryW(U8ToWide(user).c_str(), nullptr)) {
    CHECK(false);
    return;
  }
  const std::string target = user + "\\custom_phrase.txt";
  const std::string journal = user + "\\.autoime-phrase-txn";
  const std::string backup = user + "\\.autoime-phrase-backup";
  const std::string original = "旧短语\toldphrase\t1\n";
  const std::string staged = "新短语\tnewphrase\t2\n";
  deployment::PhraseRequest request;
  request.user_dir = user;
  request.source_file = user + "\\source.txt";
  request.staged_file = user + "\\staged.txt";
  WriteTextFile(target, original);
  WriteTextFile(request.source_file, original);
  WriteTextFile(request.staged_file, staged);

  HANDLE in_use = INVALID_HANDLE_VALUE;
  int stopped = 0;
  int reloaded = 0;
  bool can_reload = false;
  const deployment::PhraseRecoveryHooks hooks{
      [&] { ++stopped; },
      [&](std::string* detail) {
        ++reloaded;
        CHECK(ReadFileUtf8(target) == original);
        CHECK(ExistsUtf8(journal));
        if (!can_reload) *detail = "engine reload failed";
        return can_reload;
      }};
  const auto rejected = deployment::ApplyPhraseFile(
      request,
      [&](std::string* detail) {
        in_use = CreateFileW(U8ToWide(target).c_str(), GENERIC_READ,
                             FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(in_use != INVALID_HANDLE_VALUE);
        *detail = "verification failed";
        return false;
      },
      hooks);
  CHECK(rejected.code == 4 && !rejected.rolled_back);
  CHECK(stopped == 1 && reloaded == 0);
  CHECK(ReadFileUtf8(target) == staged);
  CHECK(ReadFileUtf8(backup) == original && ExistsUtf8(journal));
  if (in_use != INVALID_HANDLE_VALUE) CloseHandle(in_use);

  std::string detail;
  CHECK(deployment::RecoverPendingPhrase(user, &detail, hooks) ==
        deployment::PhraseRecovery::kBlocked);
  CHECK(stopped == 3 && reloaded == 1 && detail == "engine reload failed");
  CHECK(ReadFileUtf8(target) == original);
  CHECK(ReadFileUtf8(backup) == original && ExistsUtf8(journal));

  can_reload = true;
  CHECK(deployment::RecoverPendingPhrase(user, &detail, hooks) ==
        deployment::PhraseRecovery::kRestored);
  CHECK(stopped == 4 && reloaded == 2);
  CHECK(ReadFileUtf8(target) == original);
  CHECK(!ExistsUtf8(backup) && !ExistsUtf8(journal));
  RemoveTreeUtf8(user);
}

void CopyTreeUtf8(const std::string& from, const std::string& to) {
  CreateDirectoryW(U8ToWide(to).c_str(), nullptr);
  WIN32_FIND_DATAW fd{};
  HANDLE find = FindFirstFileW(U8ToWide(from + "\\*").c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) return;
  do {
    const std::wstring name(fd.cFileName);
    if (name == L"." || name == L"..") continue;
    const std::string src = from + "\\" + WideToU8(name);
    const std::string dst = to + "\\" + WideToU8(name);
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
      CopyTreeUtf8(src, dst);
    else
      CopyFileW(U8ToWide(src).c_str(), U8ToWide(dst).c_str(), FALSE);
  } while (FindNextFileW(find, &fd));
  FindClose(find);
}

std::string ResourcesDirUtf8() {
  const char* env = std::getenv("AUTOIME_RESOURCES_DIR");
  return (env && *env) ? std::string(env)
                       : ExeDir() + "\\..\\..\\..\\shared\\resources";
}

std::string EngineExePathUtf8() {
  wchar_t buf[MAX_PATH]{};
  const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  std::wstring path(buf, n);
  const size_t slash = path.find_last_of(L"\\/");
  return WideToU8(path.substr(0, slash)) + "\\autoime_engine.exe";
}

// Splits captured output into its JSON lines (the engine logs to stderr too).
std::vector<std::string> JsonLines(const std::string& out) {
  std::vector<std::string> json;
  size_t pos = 0;
  while (pos <= out.size()) {
    const size_t nl = out.find('\n', pos);
    std::string line =
        out.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty() && line[0] == '{') json.push_back(line);
    if (nl == std::string::npos) break;
    pos = nl + 1;
  }
  return json;
}

// ---- one compiled profile per fixture run (P003-F5) ------------------------
//
// A cold profile costs one full dictionary compile (3-6 s). The engine cases
// share a compiled base instead: the first caller compiles it, every later
// caller copies it into a private directory (CopyFile keeps the modification
// times, so the maintenance finds each dictionary current and has nothing to
// rebuild). A case's own time then shows what its transactions cost.
std::string g_profile_base;

bool g_profile_base_external = false;
bool EnsureProfileBase() {
  if (!g_profile_base.empty()) return true;
  if (const char* external = std::getenv("AUTOIME_FIXTURE_PROFILE_BASE")) {
    if (*external && FileExistsA(std::string(external) + "/build/autoime_pinyin.schema.yaml")) {
      g_profile_base = external;
      g_profile_base_external = true;
      return true;
    }
  }
  const std::string base =
      TempDirUtf8() + "autoime-fixture-base-" +
      std::to_string(GetCurrentProcessId());
  RemoveTreeUtf8(base);
  RimeEngine engine;
  engine.SetPaths(ResourcesDirUtf8(), base);
  std::string error;
  const bool ok = engine.EnsureReady(&error);
  engine.Shutdown();
  if (!ok) {
    std::printf("FAIL profile base: engine unavailable: %s\n", error.c_str());
    RemoveTreeUtf8(base);
    return false;
  }
  g_profile_base = base;
  return true;
}

std::string CloneCompiledProfile(const char* tag) {
  const std::string dir = TempDirUtf8() + "autoime-fixture-" + tag + "-" +
                          std::to_string(GetCurrentProcessId());
  RemoveTreeUtf8(dir);
  if (EnsureProfileBase()) CopyTreeUtf8(g_profile_base, dir);
  return dir;
}

void ReleaseProfileBase() {
  if (!g_profile_base.empty() && !g_profile_base_external) RemoveTreeUtf8(g_profile_base);
}

// True when the shipped personal-lexicon resources are available; prints the
// named preparation error otherwise.
bool RequirePersonalResources(const char* case_name) {
  if (FileExistsA(ResourcesDirUtf8() + "\\autoime_personal.schema.yaml")) return true;
  std::printf("FAIL %s: resources missing at %s\n", case_name,
              ResourcesDirUtf8().c_str());
  CHECK(false);
  return false;
}

// Runs autoime_engine.exe with UTF-8 arguments and returns its merged
// stdout/stderr. Used by the headless cases (P003-F3 / F11).
std::string RunEngineExe(const std::vector<std::string>& args, int* exit_code) {
  const std::string exe = EngineExePathUtf8();
  std::wstring command = L"\"" + U8ToWide(exe) + L"\"";
  for (const std::string& arg : args) command += L" \"" + U8ToWide(arg) + L"\"";
  std::vector<wchar_t> mutable_command(command.begin(), command.end());
  mutable_command.push_back(L'\0');
  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;
  HANDLE read_end = nullptr;
  HANDLE write_end = nullptr;
  CreatePipe(&read_end, &write_end, &sa, 0);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdOutput = write_end;
  si.hStdError = write_end;
  PROCESS_INFORMATION pi{};
  std::string out;
  const BOOL started = CreateProcessW(
      U8ToWide(exe).c_str(), mutable_command.data(), nullptr, nullptr, TRUE,
      CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(write_end);
  if (started) {
    char buffer[4096];
    DWORD n = 0;
    while (ReadFile(read_end, buffer, sizeof(buffer), &n, nullptr) && n > 0)
      out.append(buffer, n);
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = STILL_ACTIVE;
    GetExitCodeProcess(pi.hProcess, &code);
    if (exit_code) *exit_code = static_cast<int>(code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  } else {
    if (exit_code) *exit_code = -1;
  }
  CloseHandle(read_end);
  return out;
}

// The last JSON line an engine invocation printed.
std::string LastJson(const std::string& out) {
  std::string json;
  size_t pos = 0;
  while (pos <= out.size()) {
    const size_t nl = out.find('\n', pos);
    std::string line =
        out.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty() && line[0] == '{') json = line;
    if (nl == std::string::npos) break;
    pos = nl + 1;
  }
  return json;
}

bool Has(const std::string& json, const char* needle) {
  return json.find(needle) != std::string::npos;
}

// True once nobody holds the per-profile owner mutex of `user_dir` any more.
bool WaitProfileReleased(const std::string& user_dir, DWORD timeout_ms) {
  std::string instance;
  if (!autoime::ProfileInstanceForUserDir(user_dir, &instance, nullptr))
    return false;
  std::wstring name;
  if (!autoime::UserMutexName(instance, &name, nullptr)) return false;
  const ULONGLONG deadline = GetTickCount64() + timeout_ms;
  for (;;) {
    HANDLE mutex = CreateMutexW(nullptr, FALSE, name.c_str());
    const bool held = mutex && GetLastError() == ERROR_ALREADY_EXISTS;
    if (mutex) CloseHandle(mutex);
    if (!held) return true;
    if (GetTickCount64() >= deadline) return false;
    Sleep(50);
  }
}

void CaseShiftSymbolsRealEngine() {
  const char* env = std::getenv("AUTOIME_RESOURCES_DIR");
  const std::string resources =
      (env && *env) ? std::string(env)
                    : ExeDir() + "\\..\\..\\..\\shared\\resources";
  if (!FileExistsA(resources + "\\autoime_pinyin.schema.yaml")) {
    std::printf("FAIL shift_symbols_real_engine: resources missing at %s\n",
                resources.c_str());
    CHECK(false);
    return;
  }
  // First caller of the shared compiled profile (P003-F5): this case pays the
  // one dictionary compile of the fixture run, the later engine cases copy it.
  const std::string user = CloneCompiledProfile("engine");
  RimeEngine engine;
  engine.SetPaths(resources, user);
  std::string error;
  if (!engine.EnsureReady(&error)) {
    std::printf("FAIL shift_symbols_real_engine: engine unavailable: %s\n",
                error.c_str());
    CHECK(false);
    RemoveTree(user);
    return;
  }
  const uintptr_t session = engine.CreateSession();
  CHECK(session != 0);
  struct SymbolCase {
    WPARAM vk;
    bool shift;
    const char* label;
    const char* expect_utf8;  // nullptr = librime opens a symbol composition
  };
  // Frozen by running the production map through librime 1.13.1 on an empty
  // user directory. Keys with a nullptr expectation are still routed and
  // consumed; librime opens a symbol composition instead of committing at once
  // (upstream behaviour, not part of this fix), so no commit is asserted.
  const SymbolCase kSymbols[] = {
      {VK_OEM_1, true, "shift_semicolon", "："},
      {VK_OEM_1, false, "semicolon", "；"},
      {VK_OEM_PLUS, true, "shift_equals", "+"},
      {VK_OEM_2, true, "shift_slash", "？"},
      {VK_OEM_7, true, "shift_quote", "“"},
      {VK_OEM_MINUS, true, "shift_minus", "——"},
      {'1', true, "shift_1", "！"},
      {'9', true, "shift_9", "（"},
      {'0', true, "shift_0", "）"},
      {VK_OEM_2, false, "slash", nullptr},
      {VK_OEM_3, true, "shift_grave", nullptr},
      {VK_OEM_4, true, "shift_bracket", nullptr},
      {VK_OEM_5, true, "shift_backslash", nullptr},
      {VK_OEM_6, true, "shift_rbracket", nullptr},
      {VK_OEM_COMMA, true, "shift_comma", nullptr},
      {VK_OEM_PERIOD, true, "shift_period", nullptr},
      {VK_OEM_PLUS, false, "equals", nullptr},
      {'2', true, "shift_2", nullptr},
  };
  for (const SymbolCase& c : kSymbols) {
    engine.ClearComposition(session);
    const int keysym = KeysymForVk(c.vk, c.shift);
    const int mask = RimeModifierMask(Make(c.vk, c.shift).mods);
    const bool consumed = engine.ProcessKey(session, keysym, mask);
    bool has_commit = false;
    const std::string commit = engine.TakeCommit(session, &has_commit);
    std::printf("ENGINE %s keysym=0x%x mask=%d consumed=%d commit=%s\n",
                c.label, keysym, mask, consumed ? 1 : 0, commit.c_str());
    CHECK(consumed);
    if (c.expect_utf8) {
      CHECK(has_commit);
      CHECK(commit == c.expect_utf8);
    }
  }
  engine.DestroySession(session);
  engine.Shutdown();
  RemoveTreeUtf8(user);
}

// PLAN-078 T-06: the horizontal candidate bar lays one page out from measured
// text extents, and measuring/painting/hit-testing share the same rects. These
// cases assert the pure geometry the window uses (no visible window needed).
void CaseCandidateLayoutHorizontal() {
  CandidateMetrics m;  // 96-DPI design metrics
  std::vector<SIZE> sizes;
  const int text_widths[] = {24, 48, 72, 36, 60};  // e.g. 是/你好/输入法/...
  for (int w : text_widths) sizes.push_back(SIZE{w, 18});
  const int label_w = 8;
  const CandidateLayout layout =
      ComputeCandidateLayout(sizes, label_w, true, 40, m, 900);
  CHECK(layout.items.size() == 5);
  CHECK(layout.row_count == 1);  // plenty of width: single horizontal row
  CHECK(layout.width <= 900);
  for (size_t i = 0; i < layout.items.size(); ++i) {
    const RECT& r = layout.items[i];
    const int min_w = m.item_pad_x * 2 + label_w + m.label_gap + text_widths[i];
    CHECK(r.right - r.left >= min_w);       // text fits inside its own rect
    CHECK(r.right - r.left <= layout.width);
    CHECK(r.top == layout.items[0].top);     // same row
    CHECK(r.bottom == layout.items[0].bottom);
    if (i > 0) CHECK(r.left >= layout.items[i - 1].right);  // left to right
    const POINT center = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    CHECK(HitTestCandidate(layout, center) == static_cast<int>(i));
  }
  // The pre-edit owns the top row: no candidate rect may overlap it, and a
  // click on it is not a candidate click.
  CHECK(layout.preedit.right > layout.preedit.left);
  CHECK(layout.preedit.bottom <= layout.items[0].top);
  const POINT ped = {(layout.preedit.left + layout.preedit.right) / 2,
                     (layout.preedit.top + layout.preedit.bottom) / 2};
  CHECK(HitTestCandidate(layout, ped) == -1);
  // Padding is not a candidate either.
  const POINT padding = {1, 1};
  CHECK(HitTestCandidate(layout, padding) == -1);
}

// A narrow work area (small window, high DPI, many candidates) wraps the page
// into rows while keeping the page order and the one-rect-per-candidate map.
void CaseEnglishPrefixAndLookup() {
  CHECK(autoime::EnglishPrefix(L"before enviro", false, L' ') == "enviro");
  CHECK(autoime::EnglishPrefix(L"Enviro", true, L'\0') == "Enviro");
  CHECK(autoime::EnglishPrefix(L"enviro", false, L'\0').empty());
  CHECK(autoime::EnglishPrefix(L"C:\\src\\enviro", true, L'\0').empty());
  CHECK(autoime::EnglishPrefix(L"--help", true, L'\0').empty());
  CHECK(autoime::EnglishPrefix(L"x_hello", true, L'\0').empty());
  CHECK(autoime::EnglishPrefix(L"enviro", true, L'n').empty());
  CHECK(autoime::EnglishPrefix(L"enviro", true, L'.').empty());
  CHECK(autoime::EnglishPrefix(L"z", true, L'\0').empty());

  const std::vector<std::string> words{"environment", "environmental"};
  const std::vector<autoime::EnglishPhrase> phrases{
      {"lmk", "let me know"}, {"lmk", "leave me keys"}};
  CHECK((autoime::MatchEnglishCandidates("Enviro", phrases, words) ==
         std::vector<std::string>{"Environment", "Environmental"}));
  CHECK((autoime::MatchEnglishCandidates("lmk", phrases, words) ==
         std::vector<std::string>{"let me know", "leave me keys"}));
  CHECK(autoime::MatchEnglishCandidates("lm", phrases, words).empty());

  std::vector<autoime::EnglishPhrase> many;
  for (int i = 0; i < 7; ++i) many.push_back({"lmk", "personal phrase " + std::to_string(i)});
  bool more = false;
  CHECK(autoime::MatchEnglishCandidates("lmk", many, {}, 0, &more).size() == 5 && more);
  CHECK((autoime::MatchEnglishCandidates("lmk", many, {}, 1, &more) ==
         std::vector<std::string>{"personal phrase 5", "personal phrase 6"}) && !more);
}

void CaseEnglishInitialsAndRecords() {
  CHECK(autoime::EnglishInitials("Let me know!") == "lmk");
  CHECK(autoime::EnglishInitials("  Leave  me keys ") == "lmk");
  CHECK(autoime::EnglishInitials("Single").empty());
  CHECK(autoime::EnglishInitials("123 test").empty());
  std::vector<autoime::EnglishPhrase> rows;
  const std::string contents = "lmk\tLet me know!\nlmk\tleave me keys\n";
  CHECK(autoime::ParseEnglishPhrases(contents, &rows));
  CHECK(rows.size() == 2u);
  CHECK(autoime::SerializeEnglishPhrases(rows) == contents);
  CHECK(!autoime::ParseEnglishPhrases("lmk\tgood\nx2\tbad\n", &rows));
  CHECK(autoime::SerializeEnglishPhrases(rows) == contents);
  CHECK(!autoime::ParseEnglishPhrases("LMK\tuppercase code\n", &rows));
}

void CaseEnglishPhraseProfile() {
  const std::string root = TempDirUtf8() + "autoime-english-phrase-fixture-" +
                           std::to_string(GetCurrentProcessId());
  CHECK(CreateDirectoryW(U8ToWide(root).c_str(), nullptr));
  const std::string profile = root + "\\profile";
  CHECK(CreateDirectoryW(U8ToWide(profile).c_str(), nullptr));
  const std::string words = profile + "\\" + autoime::kEnglishPhraseFile;
  const autoime::ProfilePaths paths{profile, profile + "\\settings.ini"};
  WriteTextFile(paths.settings_file, "version=1\nprogrammer_mode=1\n");
  std::string detail;
  autoime::ProfileSummary summary;
  const std::string legacy = root + "\\legacy.aipb";
  CHECK(autoime::WriteProfileBackup(paths, legacy, &summary, &detail));
  CHECK(summary.version == 1);
  CHECK(autoime::ReadProfileBackup(legacy, "", &summary, &detail));
  CHECK(summary.version == 1);

  const autoime::EnglishPhrase first{"LMK", "Let me know!"};
  const autoime::EnglishPhrase second{"lmk", "leave me keys"};
  const autoime::EnglishPhrase edited{"lmka", "Let me know!"};
  CHECK(autoime::UpdateEnglishPhrase(words, nullptr, &first, &detail));
  CHECK(autoime::UpdateEnglishPhrase(words, nullptr, &second, &detail));
  std::vector<autoime::EnglishPhrase> phrases;
  CHECK(autoime::LoadEnglishPhrases(words, &phrases));
  CHECK((autoime::MatchEnglishCandidates("lmk", phrases, {}) ==
         std::vector<std::string>{first.text, second.text}));
  CHECK(autoime::UpdateEnglishPhrase(words, &first, &edited, &detail));
  CHECK(autoime::UpdateEnglishPhrase(words, &second, nullptr, &detail));
  const std::string stable = ReadFileUtf8(words);
  CHECK(stable == "lmka\tLet me know!\n");

  // A destination handle opened without FILE_SHARE_DELETE rejects the rename.
  const HANDLE hold = CreateFileW(U8ToWide(words).c_str(), GENERIC_READ,
                                   FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  CHECK(hold != INVALID_HANDLE_VALUE);
  if (hold != INVALID_HANDLE_VALUE) {
    CHECK(!autoime::UpdateEnglishPhrase(words, nullptr, &second, &detail));
    CloseHandle(hold);
  }
  CHECK(ReadFileUtf8(words) == stable);
  CHECK(!ExistsUtf8(words + ".tmp"));

  const std::string archive = root + "\\english.aipb";
  CHECK(autoime::WriteProfileBackup(paths, archive, &summary, &detail));
  CHECK(summary.version == 2);
  const std::string fresh = root + "\\restored";
  CHECK(CreateDirectoryW(U8ToWide(fresh).c_str(), nullptr));
  CHECK(autoime::ReadProfileBackup(archive, fresh, &summary, &detail));
  CHECK(summary.version == 2);
  CHECK(autoime::LoadEnglishPhrases(fresh + "\\" + autoime::kEnglishPhraseFile, &phrases));
  CHECK((autoime::MatchEnglishCandidates("lmka", phrases, {}) ==
         std::vector<std::string>{edited.text}));
  CHECK(autoime::MatchEnglishCandidates("lmk", phrases, {}).empty());
  RemoveTreeUtf8(root);
}

void CaseEnglishPhraseManager() {
  const std::string path = TempDirUtf8() + "autoime-english-dialog-" +
                           std::to_string(GetCurrentProcessId()) + ".tsv";
  DeleteFileW(U8ToWide(path).c_str());
  autoime::UiHost host;
  host.list_english_phrases = [&](auto* rows, std::string*) {
    return autoime::LoadEnglishPhrases(path, rows);
  };
  host.update_english_phrase = [&](const auto* old_row, const auto* next,
                                   std::string* detail) {
    return autoime::UpdateEnglishPhrase(path, old_row, next, detail);
  };
  autoime::ShowEnglishPhrasesDialog(nullptr, host);
  const HWND dialog = FindWindowW(L"AutoInputEnglishPhraseManager", nullptr);
  CHECK(dialog != nullptr);
  if (dialog) {
    const HWND text = GetDlgItem(dialog, 301);
    const HWND code = GetDlgItem(dialog, 302);
    const HWND list = GetDlgItem(dialog, 300);
    CHECK(SetWindowTextW(text, L"Let me know!"));
    wchar_t code_text[40]{};
    GetWindowTextW(code, code_text, 40);
    CHECK(std::wstring(code_text) == L"lmk");
    CHECK(SetWindowTextW(code, L"lmn"));
    SendMessageW(GetDlgItem(dialog, 304), BM_CLICK, 0, 0);
    CHECK(ReadFileUtf8(path) == "lmn\tLet me know!\n");
    CHECK(SendMessageW(list, LB_GETCOUNT, 0, 0) == 1);
    SendMessageW(list, LB_SETCURSEL, 0, 0);
    SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(300, LBN_SELCHANGE),
                 reinterpret_cast<LPARAM>(list));
    SendMessageW(GetDlgItem(dialog, 305), BM_CLICK, 0, 0);
    CHECK(ReadFileUtf8(path).empty());
    CHECK(SendMessageW(list, LB_GETCOUNT, 0, 0) == 0);
  }
  autoime::CloseDialogs();
  DeleteFileW(U8ToWide(path).c_str());
}

void CaseCandidateLayoutWrapNarrow() {
  CandidateMetrics m;
  std::vector<SIZE> sizes;
  for (int i = 0; i < 5; ++i) sizes.push_back(SIZE{60, 18});
  const int label_w = 8;
  const int max_width = 240;  // room for two items per row only
  const CandidateLayout layout =
      ComputeCandidateLayout(sizes, label_w, true, 40, m, max_width);
  CHECK(layout.items.size() == 5);
  CHECK(layout.width <= max_width);
  CHECK(layout.row_count >= 3);
  for (size_t i = 0; i < layout.items.size(); ++i) {
    const RECT& r = layout.items[i];
    CHECK(r.left >= (m.border + m.pad_x));
    CHECK(r.right <= layout.width - (m.border + m.pad_x));
    const POINT center = {(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    CHECK(HitTestCandidate(layout, center) == static_cast<int>(i));
    // Order is preserved and rects never overlap, including across rows.
    for (size_t j = 0; j < i; ++j) {
      const RECT& prev = layout.items[j];
      const bool disjoint = prev.right <= r.left || r.right <= prev.left ||
                            prev.bottom <= r.top || r.bottom <= prev.top;
      CHECK(disjoint);
    }
  }
  // Row count agrees with the number of distinct row tops.
  int distinct_rows = 0;
  int last_top = -1;
  for (const RECT& r : layout.items) {
    if (r.top != last_top) {
      ++distinct_rows;
      last_top = r.top;
    }
  }
  CHECK(distinct_rows == layout.row_count);

  for (const unsigned dpi : {96u, 192u}) {
    const CandidateMetrics metrics = CandidateMetricsForDpi(dpi);
    const int scale = static_cast<int>(dpi / 96);
    const auto narrow = ComputeCandidateLayout(
        {{330 * scale, 18 * scale}, {44 * scale, 18 * scale}},
        8 * scale, true, 40 * scale, metrics, 120 * scale,
        true, true, true);
    CHECK(narrow.width == 120 * scale && narrow.row_count == 2);
    CHECK(narrow.items[0].bottom + metrics.wrap_gap == narrow.items[1].top);
    CHECK(narrow.toolbar.top == metrics.border);
    CHECK(narrow.toolbar.right == narrow.card.right - metrics.border);
    CHECK(narrow.toolbar.bottom <= narrow.preedit.top);
    CHECK(narrow.preedit.bottom + metrics.preedit_gap == narrow.body_top);
    CHECK(narrow.items[0].top == narrow.body_top + metrics.preedit_gap);
    CHECK(narrow.segment_button.right == narrow.forget_button.left);
    CHECK(narrow.forget_button.right == narrow.emoji_button.left);
    CHECK(narrow.emoji_button.right == narrow.symbol_button.left);
    CHECK(narrow.segment_button.right - narrow.segment_button.left > 0 &&
          narrow.segment_button.right - narrow.segment_button.left <= metrics.toolbar_h);
    CHECK(narrow.emoji_button.bottom < narrow.height);
    CHECK(HitTestCandidate(narrow, {narrow.items[0].right - 1, narrow.items[0].top}) == 0);
    CHECK(HitTestCandidate(narrow, {narrow.items[1].left, narrow.items[1].bottom}) == -1);
    CHECK(HitTestCandidate(narrow, {narrow.forget_button.left, narrow.forget_button.top}) == -1);
  }
}

// PLAN-078 T-06 page-version counterexample: a click from the previous page
// and an out-of-page index must not select anything; the current page does.
void CaseCandidateClickVersionGuard() {
  CHECK(AcceptCandidateClick(7, 7, 0, 5));
  CHECK(AcceptCandidateClick(7, 7, 4, 5));
  CHECK(!AcceptCandidateClick(6, 7, 0, 5));   // stale page version
  CHECK(!AcceptCandidateClick(7, 7, 5, 5));   // index past the page
  CHECK(!AcceptCandidateClick(7, 7, -1, 5));  // no candidate
  CHECK(!AcceptCandidateClick(0, 0, 0, 5));   // no page shown yet
  CHECK(!AcceptCandidateClick(7, 7, 0, 0));   // empty page
}

// PLAN-078 follow-up: a digit over a visible page selects by position. The rule
// is pure so it can be asserted without TSF: this is the path that prevents
// `SQ` + `1` from typing a literal 1 (librime appends digits to uppercase
// table codes).
void CaseCandidateDigitSelection() {
  CHECK(CandidateDigitIndex('1', 5) == 0);
  CHECK(CandidateDigitIndex('5', 5) == 4);
  CHECK(CandidateDigitIndex('1', 1) == 0);   // single candidate still selects
  CHECK(CandidateDigitIndex('2', 1) == -1);  // ... but only its own label
  CHECK(CandidateDigitIndex('1', 0) == -1);
  CHECK(CandidateDigitIndex('0', 5) == -1);
  CHECK(CandidateDigitIndex('6', 5) == -1);
  CHECK(CandidateDigitIndex('a', 5) == -1);
  CHECK(CandidateDigitIndex(0x31, 3) == 0);  // VK '1' path
}
// Metrics scale with the monitor DPI so measuring, painting and clicks stay in
// one coordinate space on every monitor.
void CaseCandidateMetricsScaleWithDpi() {
  const CandidateMetrics base = CandidateMetricsForDpi(96);
  const CandidateMetrics hidpi = CandidateMetricsForDpi(192);
  CHECK(base.row_h == 30);
  CHECK(base.preedit_h < base.toolbar_h && base.toolbar_h < base.row_h);
  CHECK(hidpi.row_h == base.row_h * 2);
  CHECK(hidpi.preedit_h == base.preedit_h * 2);
  CHECK(hidpi.toolbar_h == base.toolbar_h * 2);
  CHECK(hidpi.preedit_gap == base.preedit_gap * 2);
  CHECK(hidpi.item_gap == base.item_gap * 2);
  CHECK(hidpi.pad_x == base.pad_x * 2);
  CHECK(hidpi.border >= 1);
  // The same logical page is wider at 192 DPI, and it is still one row when
  // the work area scales with it.
  std::vector<SIZE> sizes(3, SIZE{40, 18});
  const CandidateLayout at96 = ComputeCandidateLayout(sizes, 8, false, 0, base, 600);
  const CandidateLayout at192 =
      ComputeCandidateLayout(std::vector<SIZE>(3, SIZE{80, 36}), 16, false, 0,
                             hidpi, 1200);
  CHECK(at96.row_count == 1);
  CHECK(at192.row_count == 1);
  CHECK(at192.height == at96.height * 2);
}

// PLAN-078 T-06 window-level oracle: render the real popup through
// WM_PRINTCLIENT and click the real window with the layout's own rectangles.
// This is the "click selects exactly what is displayed" check; the layout cases
// above cover ordering and wrapping without a window.
void CaseCandidateWindowRenderAndClick() {
  HINSTANCE inst = GetModuleHandleW(nullptr);
  g_hInst = inst;
  const wchar_t kOwnerClass[] = L"AutoIMEFixtureOwner";
  WNDCLASSW wc = {};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = inst;
  wc.lpszClassName = kOwnerClass;
  RegisterClassW(&wc);
  HWND owner =
      CreateWindowExW(0, kOwnerClass, L"owner", WS_OVERLAPPEDWINDOW, 100, 100,
                      400, 200, nullptr, nullptr, inst, nullptr);
  CHECK(owner != nullptr);

  CandidateWindow window;
  int clicked_index = -1;
  uint64_t clicked_version = 0;
  int click_count = 0;
  window.SetSelectHandler([&](int page_index, uint64_t version) {
    clicked_index = page_index;
    clicked_version = version;
    ++click_count;
  });

  RimeEngine::Snapshot snap;
  snap.candidates = {L"是", L"你好", L"高斯泼溅", L"SQLite", L"候选窗口"};
  snap.labels = {L"1", L"2", L"3", L"4", L"5"};
  snap.highlighted = 2;
  snap.version = 42;
  snap.is_composing = true;
  snap.preedit_utf16 = L"gao si po jian";
  snap.page_no = 0;
  snap.segment_available = snap.can_forget_highlighted = true;
  const RECT caret = {400, 400, 500, 420};
  CHECK(window.EnsureCreated(owner));
  window.Show(snap, caret);
  CHECK(window.visible());
  CHECK(window.version() == 42);
  const CandidateLayout& layout = window.layout();
  RECT client = {};
  GetClientRect(window.hwnd(), &client);
  CHECK(client.right == layout.width);
  CHECK(client.bottom == layout.height);
  CHECK(layout.items.size() == snap.candidates.size());
  CHECK(layout.row_count >= 1);
  // The popup never takes activation: focus stays with the editor.
  CHECK(GetForegroundWindow() != window.hwnd());
  // It is also kept inside the work area, including when the caret sits at the
  // bottom-right edge of the screen.
  auto inside_work_area = [&]() {
    RECT wr = {};
    GetWindowRect(window.hwnd(), &wr);
    MONITORINFO mi = {sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(window.hwnd(), MONITOR_DEFAULTTONEAREST),
                    &mi);
    return wr.left >= mi.rcWork.left && wr.top >= mi.rcWork.top &&
           wr.right <= mi.rcWork.right && wr.bottom <= mi.rcWork.bottom;
  };
  CHECK(inside_work_area());
  MONITORINFO mi = {sizeof(mi)};
  GetMonitorInfoW(MonitorFromPoint({caret.left, caret.top},
                                   MONITOR_DEFAULTTONEAREST),
                  &mi);
  const RECT edge_caret = {mi.rcWork.right - 4, mi.rcWork.bottom - 4,
                           mi.rcWork.right - 2, mi.rcWork.bottom - 2};
  window.Show(snap, edge_caret);
  CHECK(window.visible());
  CHECK(inside_work_area());
  window.Show(snap, caret);
  CHECK(window.visible());

  // Render the real paint path into a 32-bpp top-down DIB.
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = layout.width;
  bi.bmiHeader.biHeight = -layout.height;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  CHECK(dib != nullptr && bits != nullptr);
  HGDIOBJ old_bmp = SelectObject(mem, dib);
  SendMessageW(window.hwnd(), WM_PRINTCLIENT, reinterpret_cast<WPARAM>(mem),
               PRF_CLIENT);
  auto pixel = [&](int x, int y) -> COLORREF {
    const BYTE* p = static_cast<const BYTE*>(bits) +
                    (static_cast<size_t>(y) * layout.width + x) * 4;
    return RGB(p[2], p[1], p[0]);  // BGRA in memory
  };
  constexpr COLORREF frame = RGB(0x26, 0x63, 0xE8);
  constexpr COLORREF background = RGB(0xE7, 0xEE, 0xF8);
  const auto metrics = CandidateMetricsForDpi(GetDpiForWindow(window.hwnd()));
  CHECK(pixel(layout.width / 2, 0) == frame);
  CHECK(pixel(layout.width / 2, metrics.border - 1) == frame);
  CHECK(pixel(layout.width / 2, metrics.border) == background);
  CHECK(pixel(layout.card.left, layout.card.bottom / 2) == frame);
  CHECK(pixel(layout.card.right - 1, layout.card.bottom / 2) == frame);
  CHECK(pixel(layout.width - 1 - metrics.border, layout.preedit.top + 2) == background);
  const RECT& highlighted = layout.items[2];
  CHECK(pixel(highlighted.left + 2, (highlighted.top + highlighted.bottom) / 2) ==
        frame);  // selected item keeps its accent fill
  CHECK(pixel(highlighted.left, highlighted.top) == frame);
  const RECT& unselected = layout.items[3];
  CHECK(pixel(unselected.left + 2, (unselected.top + unselected.bottom) / 2) ==
        background);
  const RECT& segment = layout.segment_button;
  const RECT& forget = layout.forget_button;
  CHECK(pixel(segment.left + 2, (segment.top + segment.bottom) / 2) ==
        background);
  CHECK(pixel(forget.left + 2, (forget.top + forget.bottom) / 2) == background);
  SelectObject(mem, old_bmp);
  DeleteObject(dib);
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);

  // Clicking candidate 4 (page index 3) selects exactly that index and version.
  auto release = [&](POINT pt) {
    SendMessageW(window.hwnd(), WM_LBUTTONUP, 0,
                 MAKELPARAM(static_cast<WORD>(pt.x), static_cast<WORD>(pt.y)));
  };
  auto click = [&](POINT pt) {
    SendMessageW(window.hwnd(), WM_LBUTTONDOWN, 0, MAKELPARAM(pt.x, pt.y));
    release(pt);
  };
  const RECT& target = layout.items[3];
  click(POINT{(target.left + target.right) / 2, (target.top + target.bottom) / 2});
  CHECK(click_count == 1);
  CHECK(clicked_index == 3);
  CHECK(clicked_version == 42);
  // The pre-edit row, the padding and the area below the page are not targets.
  click(POINT{(layout.preedit.left + layout.preedit.right) / 2,
              (layout.preedit.top + layout.preedit.bottom) / 2});
  click(POINT{2, 2});
  click(POINT{layout.width / 2, layout.height + 5});
  CHECK(click_count == 1);

  int split_clicks = 0;
  int forget_clicks = 0;
  window.SetSegmentHandler([&](uint64_t version) {
    CHECK(version == 44);
    ++split_clicks;
  });
  window.SetForgetHandler([&](int index, uint64_t version) {
    CHECK(index == snap.highlighted && version == 44);
    ++forget_clicks;
  });
  auto press = [&](const RECT& button) {
    const POINT point{(button.left + button.right) / 2, (button.top + button.bottom) / 2};
    SendMessageW(window.hwnd(), WM_LBUTTONDOWN, 0, MAKELPARAM(point.x, point.y));
    return point;
  };
#ifndef NDEBUG
  const auto first = press(window.layout().items[0]);
  CHECK(GetPropW(window.hwnd(), L"AutoInputPageVersion") == reinterpret_cast<HANDLE>(42));
  CHECK(GetPropW(window.hwnd(), L"AutoInputFirstPress") != nullptr);
  SendMessageW(window.hwnd(), WM_CANCELMODE, 0, 0);
  CHECK(GetPropW(window.hwnd(), L"AutoInputFirstPress") == nullptr);
  release(first);
  CHECK(click_count == 1);
#endif
  int emoji_clicks = 0;
  window.SetEmojiHandler([&](uint64_t version) {
    CHECK(version == 44);
    ++emoji_clicks;
  });
  const HWND focus_before = GetFocus();
  snap.segment_available = snap.can_forget_highlighted = true;
  snap.version = 43;
  window.Show(snap, caret);
  const POINT stale = press(window.layout().segment_button);
  snap.version = 44;
  window.Show(snap, caret);
#ifndef NDEBUG
  CHECK(GetPropW(window.hwnd(), L"AutoInputPageVersion") == reinterpret_cast<HANDLE>(44));
#endif
  release(stale);
  CHECK(split_clicks == 0);
  release(press(window.layout().segment_button));
  release(press(window.layout().forget_button));
  release(press(window.layout().emoji_button));
  CHECK(split_clicks == 1 && forget_clicks == 1 && emoji_clicks == 1);
  const POINT gap{window.layout().width / 2, window.layout().toolbar.bottom};
  HRGN shape = CreateRectRgn(0, 0, 0, 0);
  CHECK(GetWindowRgn(window.hwnd(), shape) != ERROR);
  CHECK(PtInRegion(shape, gap.x, gap.y));
  DeleteObject(shape);
  click(gap);
  CHECK(split_clicks == 1 && forget_clicks == 1 && emoji_clicks == 1);
  CHECK(GetFocus() == focus_before);

  window.Hide();
  CHECK(!window.visible());
#ifndef NDEBUG
  CHECK(GetPropW(window.hwnd(), L"AutoInputPageVersion") == nullptr);
#endif
  DestroyWindow(owner);
}

void CaseSymbolPanelCatalogAndKeys() {
  const auto common = autoime::FindSymbols(0, L"");
  CHECK(!common.empty());
  const auto dunhao = autoime::FindSymbols(0, L"dunhao");
  CHECK(!dunhao.empty() && dunhao[0].text == L"、");
  const auto jifen = autoime::FindSymbols(0, L"jifen");
  CHECK(!jifen.empty() && jifen[0].text == L"∫");
  const auto zh_dunhao = autoime::FindSymbols(0, L"顿号");
  CHECK(!zh_dunhao.empty() && zh_dunhao[0].text == L"、");
  const auto merged = autoime::FindSymbols(2, L"/sx", {L"±", L"∫", L"∮", L"∎"});
  CHECK(merged.size() >= 4);
  size_t integral_hits = 0;
  bool has_extra = false;
  for (const auto& item : merged) {
    if (item.text == L"∫") ++integral_hits;
    if (item.text == L"∎") has_extra = true;
  }
  CHECK(integral_hits == 1 && has_extra);

  HINSTANCE instance = GetModuleHandleW(nullptr);
  g_hInst = instance;
  HWND owner = CreateWindowExW(0, L"STATIC", L"sym test", WS_POPUP, 60, 60, 340, 300,
                               nullptr, nullptr, instance, nullptr);
  CHECK(owner != nullptr);
  if (!owner) return;
  autoime::SymbolPanel panel;
  std::wstring committed;
  int cancels = 0;
  int lookups = 0;
  panel.SetSubmit([&](std::wstring text) { committed = std::move(text); });
  panel.SetCancel([&]() { ++cancels; });
  panel.SetLookup([&](const std::string& code, std::vector<std::wstring>* items) {
    ++lookups;
    if (code == "sx") *items = {L"±", L"∫", L"∎"};
    return code == "sx";
  });
  RECT body{2, 52, 358, 224};
  RECT input{9, 28, 351, 50};
  panel.Show(owner, body, input, 96);
  CHECK(panel.visible() && panel.FocusInInput());
  CHECK(panel.columns() == 6 && panel.selection() == 0 && panel.active_row() == 0);
  // Grid alignment: cells in row 0 and row 1 share identical column X bounds, and
  // content height is an exact multiple of row height (no half-cut bottom row).
  if (panel.item_count() >= 12) {
    CHECK(panel.cell_rect(0).left == panel.cell_rect(6).left);
    CHECK(panel.cell_rect(0).right == panel.cell_rect(6).right);
    CHECK(panel.cell_rect(1).left == panel.cell_rect(7).left);
    CHECK((panel.content_rect().bottom - panel.content_rect().top) % 40 == 0);
  }
  auto send = [&](WPARAM vk, bool shift = false) {
    KeyEvent ev{};
    ev.vk = vk;
    ev.mods.shift = shift;
    CHECK(panel.HandleKey(ev, true));
  };
  // First arrow key from search focus must move immediately without being swallowed.
  send(VK_RIGHT);
  CHECK(!panel.FocusInInput() && panel.selection() == 1);
  send(VK_DOWN);
  CHECK(panel.active_row() == 1 && panel.selection() == 7);
  send(VK_OEM_COMMA);  // ',' moves back to row 0
  CHECK(panel.active_row() == 0 && panel.selection() == 0);
  send('3');           // '3' selects 3rd item on row 0 (√)
  CHECK(committed == L"√");
  committed.clear();
  send(VK_OEM_PERIOD); // '.' moves to row 1
  CHECK(panel.active_row() == 1 && panel.selection() == 6);
  send('1');           // '1' selects 1st item on row 1 (」)
  CHECK(committed == L"」");
  committed.clear();
  send(VK_PRIOR);      // PgUp back to row 0
  CHECK(panel.active_row() == 0 && panel.selection() == 0);
  for (WPARAM ch : {'J', 'I', 'F', 'E', 'N'}) send(ch);
  CHECK(panel.query() == L"jifen");
  send(VK_RETURN);
  CHECK(committed == L"∫");
  committed.clear();
  send(VK_DELETE);
  for (WPARAM ch : {'D', 'U', 'N', 'H', 'A', 'O'}) send(ch);
  send(VK_SPACE);
  CHECK(committed == L"、");
  committed.clear();
  send(VK_DELETE);
  CHECK(panel.query().empty());
  send(VK_OEM_2);
  send('S');
  send('X');
  CHECK(panel.query() == L"/sx" && lookups >= 1);
  send(VK_BACK);
  CHECK(panel.query() == L"/s");
  send(VK_DELETE);
  for (WPARAM ch : {'Z', 'Z', 'Z', 'Z', 'Z'}) send(ch);
  send(VK_RETURN);
  CHECK(committed.empty());  // Empty match must not commit stale symbol.
  send(VK_ESCAPE);
  CHECK(cancels == 1);
  panel.Hide();
  DestroyWindow(owner);
}

void CaseSymbolPanelWindowRenderAndClick() {
  g_hInst = GetModuleHandleW(nullptr);
  const HWND owner = CreateWindowExW(0, L"STATIC", L"sym win owner", WS_POPUP,
                                     60, 60, 360, 240, nullptr, nullptr,
                                     g_hInst, nullptr);
  CHECK(owner != nullptr);
  if (!owner) return;
  {
    CandidateWindow window;
    const bool created = window.EnsureCreated(owner);
    CHECK(created);
    if (created) {
      const HWND popup = window.hwnd();
      const HWND focus = GetFocus();
      const HWND active = GetActiveWindow();
      const RECT caret{70, 70, 72, 90};
      CHECK((GetWindowLongPtrW(popup, GWL_EXSTYLE) & WS_EX_NOACTIVATE) != 0);
      int symbol_clicks = 0;
      int emoji_clicks = 0;
      window.SetSymbolHandler([&](uint64_t) {
        ++symbol_clicks;
        window.OpenSymbol(owner, caret);
      });
      window.SetEmojiHandler([&](uint64_t) {
        ++emoji_clicks;
        window.OpenEmoji(owner, caret, {});
      });
      RimeEngine::Snapshot snap;
      snap.candidates = {L"你", L"好"};
      snap.preedit_utf16 = L"nihao";
      snap.version = 10;
      window.Show(snap, caret);
      CHECK(window.visible());
      CHECK(!IsRectEmpty(&window.layout().symbol_button));
      CHECK(window.layout().emoji_button.right == window.layout().symbol_button.left);
      const auto center = [](const RECT& r) {
        return POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
      };
      const auto click = [&](POINT pt) {
        SendMessageW(popup, WM_LBUTTONDOWN, 0, MAKELPARAM(pt.x, pt.y));
        SendMessageW(popup, WM_LBUTTONUP, 0, MAKELPARAM(pt.x, pt.y));
      };
      click(center(window.layout().symbol_button));
      CHECK(symbol_clicks == 1 && window.symbol().visible());
      CHECK(GetPropW(popup, L"AutoInputSymbolExpanded") != nullptr);
      click(center(window.layout().emoji_button));
      CHECK(emoji_clicks == 1 && window.emoji().visible() && !window.symbol().visible());
      CHECK(GetPropW(popup, L"AutoInputSymbolExpanded") == nullptr);
      CHECK(GetPropW(popup, L"AutoInputEmojiExpanded") != nullptr);
      click(center(window.layout().symbol_button));
      CHECK(symbol_clicks == 2 && window.symbol().visible() && !window.emoji().visible());

      std::wstring submitted;
      window.symbol().SetSubmit([&](std::wstring text) {
        submitted = std::move(text);
        window.CloseSymbol(true);
      });
      window.symbol().SetCancel([&]() { window.CloseSymbol(true); });
      RECT client{};
      CHECK(GetClientRect(popup, &client));
      const UINT dpi = GetDpiForWindow(popup);
      const auto scale = [&](int px) { return MulDiv(px, dpi ? dpi : 96, 96); };
      HDC mem = CreateCompatibleDC(nullptr);
      BITMAPINFO info{};
      info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
      info.bmiHeader.biWidth = client.right;
      info.bmiHeader.biHeight = -client.bottom;
      info.bmiHeader.biPlanes = 1;
      info.bmiHeader.biBitCount = 32;
      info.bmiHeader.biCompression = BI_RGB;
      void* bits = nullptr;
      HBITMAP bitmap = mem ? CreateDIBSection(mem, &info, DIB_RGB_COLORS,
                                              &bits, nullptr, 0) : nullptr;
      CHECK(bitmap != nullptr);
      if (bitmap) {
        const HGDIOBJ old = SelectObject(mem, bitmap);
        SendMessageW(popup, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(mem), PRF_CLIENT);
        SelectObject(mem, old);
        DeleteObject(bitmap);
      }
      if (mem) DeleteDC(mem);

      // Click the 3rd tab (数学) and then the first cell (∫).
      click({client.right / 2, client.bottom - scale(14)});
      click({scale(20), window.layout().body_top + scale(20)});
      CHECK(submitted == L"∫");
      CHECK(window.visible() && !window.symbol().visible());
      CHECK(GetFocus() == focus && GetActiveWindow() == active);
      window.Hide();
    }
  }
  DestroyWindow(owner);
}

void CaseEmojiPanelCatalogAndKeys() {
  for (const wchar_t* query : {L"笑哭", L"xiaoku", L"laugh"}) {
    const auto found = autoime::FindEmoji(1, query, {});
    CHECK(!found.empty() && std::wstring(found[0]->text) == L"😂");
  }
  const auto all = autoime::FindEmoji(1, L"", {});
  for (const wchar_t* input : {L"👍🏽", L"🇨🇳", L"👩‍💻"}) {
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto* entry) {
      return std::wstring_view(entry->text) == input;
    });
    CHECK(found != all.end());
    if (found != all.end()) CHECK(autoime::EmojiId(**found).size() == wcslen(input) * 4);
  }
  CHECK(autoime::FindEmoji(0, L"", {}).empty());
  HINSTANCE instance = GetModuleHandleW(nullptr);
  g_hInst = instance;
  HWND owner = CreateWindowExW(0, L"STATIC", L"test", WS_POPUP, 60, 60, 300, 300,
                               nullptr, nullptr, instance, nullptr);
  CHECK(owner != nullptr);
  if (!owner) return;
  {
    CandidateWindow window;
    auto& panel = window.emoji();
    const RECT caret{70, 70, 72, 90};
    CHECK(window.EnsureCreated(owner));
    int candidate_clicks = 0;
    window.SetSelectHandler([&](int, uint64_t) { ++candidate_clicks; });
    window.SetEmojiHandler([&](uint64_t version) {
      CHECK(version == 42);
      CHECK(window.OpenEmoji(owner, caret, {}));
    });
    RimeEngine::Snapshot snap;
    snap.candidates = {L"可", L"课", L"克", L"科", L"客"};
    snap.highlighted = 2;
    snap.preedit_utf16 = L"ke";
    snap.version = 42;
    window.Show(snap, caret);
    const HWND popup = window.hwnd();
    const HWND focus = GetFocus();
    const HWND foreground = GetForegroundWindow();
    RECT normal{};
    GetWindowRect(popup, &normal);
    const RECT input = window.layout().preedit;
    const RECT toolbar = window.layout().toolbar;
    auto coords = [](const RECT& rect) {
      return MAKELPARAM((rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2);
    };
    const LPARAM old_row = coords(window.layout().items.front());
    const LPARAM smile = coords(window.layout().emoji_button);
    std::wstring output;
    std::string favorite;
    int confirmations = 0;
    panel.SetCancel([&] { window.CloseEmoji(true); });
    panel.SetSubmit([&](std::wstring text) { output = std::move(text); ++confirmations; });
    panel.SetFavorite([&](const std::string& id, bool add, std::string* saved) {
      favorite = add ? id : std::string();
      *saved = favorite;
      return true;
    });
    SendMessageW(popup, WM_LBUTTONDOWN, 0, old_row);
    CHECK(window.OpenEmoji(owner, caret, {}));
    CHECK(panel.visible() && window.visible() && window.hwnd() == popup);
    CHECK(EqualRect(&toolbar, &window.layout().toolbar));
    CHECK(EqualRect(&input, &window.layout().preedit));
    RECT expanded{};
    GetWindowRect(popup, &expanded);
    CHECK(expanded.left == normal.left && expanded.top == normal.top &&
          expanded.right == normal.right && expanded.bottom > normal.bottom);
    CHECK(window.version() == snap.version && GetFocus() == focus &&
          GetForegroundWindow() == foreground);
    SendMessageW(popup, WM_LBUTTONUP, 0, old_row);
    CHECK(candidate_clicks == 0);
    CHECK(panel.HandleKey(Make(VK_RETURN), false));
    CHECK(confirmations == 0);
    for (const char ch : std::string("XIAOKU")) CHECK(panel.HandleKey(Make(ch), true));
    CHECK(panel.query() == L"xiaoku");
    CHECK(panel.HandleKey(Make(VK_RETURN), true));
    CHECK(confirmations == 1 && output == L"😂");
    CHECK(panel.HandleKey(Make(VK_TAB, true), true));
    CHECK(panel.HandleKey(Make(VK_RETURN), true));
    CHECK(!favorite.empty() && confirmations == 1);
    CHECK(panel.HandleKey(Make(VK_ESCAPE), true));
    RECT restored{};
    GetWindowRect(popup, &restored);
    CHECK(!panel.visible() && window.visible() && EqualRect(&normal, &restored));
    SendMessageW(popup, WM_LBUTTONUP, 0, old_row);
    CHECK(candidate_clicks == 0);
    SendMessageW(popup, WM_LBUTTONDOWN, 0, smile);
    SendMessageW(popup, WM_LBUTTONUP, 0, smile);
    CHECK(panel.visible());
    CHECK(panel.query().empty());
    SendMessageW(popup, WM_LBUTTONDOWN, 0, smile);
    SendMessageW(popup, WM_LBUTTONUP, 0, smile);
    CHECK(!panel.visible() && window.visible());
    CHECK(window.OpenEmoji(owner, caret, favorite));
    CHECK(panel.HandleKey(Make(VK_RETURN), true));
    CHECK(confirmations == 2 && output == L"😂");
    window.CloseEmoji(true);

    MONITORINFO monitor{sizeof(monitor)};
    CHECK(GetMonitorInfoW(MonitorFromWindow(popup, MONITOR_DEFAULTTONEAREST), &monitor));
    const RECT edge{monitor.rcWork.left + 60, monitor.rcWork.bottom - 22,
                    monitor.rcWork.left + 62, monitor.rcWork.bottom - 2};
    window.Show(snap, edge);
    GetWindowRect(popup, &normal);
    CHECK(window.OpenEmoji(owner, edge, {}));
    GetWindowRect(popup, &expanded);
    CHECK(expanded.left == normal.left && expanded.right == normal.right);
    CHECK(expanded.bottom <= monitor.rcWork.bottom && expanded.top >= monitor.rcWork.top);
    window.CloseEmoji(true);
    GetWindowRect(popup, &restored);
    CHECK(EqualRect(&normal, &restored));

    window.Hide();
    CHECK(window.OpenEmoji(owner, caret, favorite));
    CHECK(panel.visible() && window.hwnd() == popup);
    window.CloseEmoji(true);
    CHECK(!panel.visible() && !window.visible());
  }
  DestroyWindow(owner);
}

long long NowUs();

// PLAN-078 T-03: the production adapter must run against the per-user owner
// over the real pipe, not only in-process. This case spawns
// autoime_engine.exe (isolated instance + temp user dir), types through the
// production RimeEngine remote mode, selects a candidate, takes exactly one
// commit and confirms it, then checks the T-01 admission rule through the same
// path and stops the owner it started.
void CaseRemoteEngineSession() {
  const char* env = std::getenv("AUTOIME_RESOURCES_DIR");
  const std::string resources =
      (env && *env) ? std::string(env)
                    : ExeDir() + "\\..\\..\\..\\shared\\resources";
  if (!FileExistsA(resources + "\\autoime_pinyin.schema.yaml")) {
    std::printf("FAIL remote_engine_session: resources missing at %s\n",
                resources.c_str());
    CHECK(false);
    return;
  }
  char temp[MAX_PATH]{};
  GetTempPathA(MAX_PATH, temp);
  char instance[64];
  std::snprintf(instance, sizeof(instance), "fixture-%lu", GetCurrentProcessId());
  const std::string user =
      std::string(temp) + "autoime-fixture-remote-" + instance;
  RemoveTree(user);
  RimeEngine engine;
  engine.SetModuleDir(ExeDir());
  engine.SetRemote(true);
  engine.SetRemoteInstance(instance);
  engine.SetPaths(resources, user);
  std::string error;
  const long long start = NowUs();
  if (!engine.EnsureReady(&error)) {
    std::printf("FAIL remote_engine_session: owner unavailable: %s\n",
                error.c_str());
    CHECK(false);
    engine.ShutdownOwner(&error);
    RemoveTree(user);
    return;
  }
  const long long ready_us = NowUs() - start;
  const uintptr_t session = engine.CreateSession();
  CHECK(session != 0);
  auto type = [&](const char* keys) {
    for (const char* p = keys; *p; ++p) {
      CHECK(engine.ProcessKey(session, static_cast<int>(*p), 0));
    }
  };
  auto first_candidate = [&](RimeEngine::Snapshot* out) {
    return engine.GetContext(session, out) && !out->candidates.empty();
  };
  type("nihao");
  RimeEngine::Snapshot snapshot;
  const bool page = first_candidate(&snapshot);
  CHECK(page);
  if (page) {
    CHECK(snapshot.candidates[0] == L"你好");
    CHECK(snapshot.version != 0);
    const int index = 0;
    CHECK(engine.SelectCandidateOnPage(session,
                                       static_cast<size_t>(index)));
    bool has_commit = false;
    const std::string commit = engine.TakeCommit(session, &has_commit);
    CHECK(has_commit);
    CHECK(commit == "你好");
    CHECK(engine.ConfirmCommit(session));
    // PLAN-078 review F-01: the TSF forgets a commit without resending the
    // code; the owner replays the remembered one and a miss is benign (it must
    // not tear the session down).
    CHECK(engine.ForgetCommit(session, commit));
    CHECK(engine.ready());
    CHECK(engine.ForgetCommit(session, "not-a-candidate"));
    CHECK(engine.ready());
    bool has_second = true;
    engine.TakeCommit(session, &has_second);
    CHECK(!has_second);  // one commit per confirmation
  }
  // PLAN-078 T-01 through the shared path: `s` is Chinese, SQLite is absent.
  engine.ClearComposition(session);
  type("s");
  RimeEngine::Snapshot single;
  const bool single_page = first_candidate(&single);
  CHECK(single_page);
  if (single_page) {
    CHECK(single.candidates[0] == L"是");
    for (const std::wstring& candidate : single.candidates) {
      CHECK(candidate != L"SQLite");
    }
  }
  engine.ClearComposition(session);
  type("shide");
  CHECK(first_candidate(&snapshot) && snapshot.segment_available);
  const uint64_t automatic_version = snapshot.version;
  CHECK(engine.ToggleSegment(session, automatic_version));
  CHECK(!engine.ToggleSegment(session, automatic_version));
  CHECK(first_candidate(&snapshot) && snapshot.segment_local);
  CHECK(!snapshot.candidates.empty() && snapshot.candidates[0] == L"是");
  CHECK(engine.SelectCandidateOnPage(session, 0, snapshot.version));
  bool segment_has_commit = true;
  uint64_t segment_token = 0;
  CHECK(engine.TakeCommit(session, &segment_has_commit, nullptr, &segment_token).empty());
  CHECK(!segment_has_commit && !segment_token);
  CHECK(first_candidate(&snapshot) && snapshot.segment_prefix_end == 1);
  CHECK(engine.SelectCandidateOnPage(session, 0, snapshot.version));
  CHECK(engine.TakeCommit(session, &segment_has_commit, nullptr, &segment_token) == "是的");
  CHECK(segment_has_commit && segment_token);
  CHECK(engine.ConfirmCommit(session, segment_token));
  CHECK(!engine.ConfirmCommit(session, segment_token) && engine.ready());
  type("sd");
  CHECK(first_candidate(&snapshot) && snapshot.can_forget_highlighted);
  CHECK(engine.ForgetLearnedCandidate(session, 0, snapshot.version));
  CHECK(first_candidate(&snapshot) && !snapshot.can_forget_highlighted);
  CHECK(!snapshot.candidates.empty() && snapshot.candidates[0] == L"是的");
  const struct {
    const char* prefix;
    int punctuation;
    const char* tail;
    const char* expected;
  } kLiteralCases[] = {
      {"auto", '-', "shell", "auto-shell"},
      {"auto", '/', "shell", "auto/shell"},
      {"auto", '.', "at", "auto.at"},
  };
  for (const auto& test : kLiteralCases) {
    engine.ClearComposition(session);
    type(test.prefix);
    CHECK(first_candidate(&snapshot));  // prefix-only Han candidates exist
    CHECK(engine.ProcessKey(session, test.punctuation, 0));
    CHECK(engine.GetContext(session, &snapshot));
    CHECK(snapshot.preedit_utf8 ==
          std::string(test.prefix) + static_cast<char>(test.punctuation));
    CHECK(snapshot.is_composing && snapshot.candidates.empty());
    CHECK(!engine.SelectCandidateOnPage(session, 0));
    type(test.tail);
    CHECK(engine.GetContext(session, &snapshot));
    CHECK(snapshot.preedit_utf8 == test.expected);
    CHECK(engine.ProcessKey(session, 0xff0d, 0));
    bool has_commit = false;
    CHECK(engine.TakeCommit(session, &has_commit) == test.expected);
    CHECK(has_commit);
    engine.TakeCommit(session, &has_commit);
    CHECK(!has_commit);
    bool ascii = true;
    CHECK(engine.GetStatus(session, &ascii, nullptr) && !ascii);
  }
  type("auto-");
  CHECK(engine.ProcessKey(session, 0xff08, 0));
  CHECK(first_candidate(&snapshot) && snapshot.commit_preview_utf8 == "啊uto");
  type("-shell");
  CHECK(engine.ProcessKey(session, 0xff1b, 0));
  CHECK(engine.GetContext(session, &snapshot) && !snapshot.is_composing);
  bool has_cancel_commit = true;
  engine.TakeCommit(session, &has_cancel_commit);
  CHECK(!has_cancel_commit);
  type("auto-");
  engine.ClearComposition(session);
  type("an");
  CHECK(first_candidate(&snapshot));
  CHECK(engine.ProcessKey(session, '-', 0));
  CHECK(first_candidate(&snapshot) && snapshot.preedit_utf8 != "an-");
  engine.ClearComposition(session);
  type("nihao");
  CHECK(first_candidate(&snapshot) && snapshot.candidates[0] == L"你好");
  CHECK(engine.ProcessKey(session, '1', 0));
  bool has_chinese_commit = false;
  CHECK(engine.TakeCommit(session, &has_chinese_commit) == "你好");
  CHECK(has_chinese_commit);
  engine.DestroySession(session);
  std::printf("REMOTE ready_ms=%.1f first=\"%s\"\n", ready_us / 1000.0,
              single_page ? "是" : "?");
  std::string owner_error;
  CHECK(engine.ShutdownOwner(&owner_error));
  engine.Shutdown();
  for (int i = 0; i < 20; ++i) {
    RemoveTree(user);
    if (GetFileAttributesA(user.c_str()) == INVALID_FILE_ATTRIBUTES) break;
    Sleep(100);
  }
}

// PLAN-078 T-04: a confirmation of a supplementary word (autoime_words: 是的)
// must land in the SAME user dictionary as ordinary pinyin, while a cancelled
// composition must write nothing. The oracle is the on-disk user dictionary
// size after the owner finalizes (librime flushes on finalize), so it does not
// depend on rank: 是的 is already first on its shipped weight.
long long DirSize(const std::string& dir) {
  WIN32_FIND_DATAA fd{};
  HANDLE find = FindFirstFileA((dir + "\\*").c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) return 0;
  long long total = 0;
  do {
    const std::string name = fd.cFileName;
    if (name == "." || name == "..") continue;
    const std::string full = dir + "\\" + name;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
      total += DirSize(full);
    } else {
      LARGE_INTEGER size{};
      size.LowPart = fd.nFileSizeLow;
      size.HighPart = static_cast<LONG>(fd.nFileSizeHigh);
      total += size.QuadPart;
    }
  } while (FindNextFileA(find, &fd));
  FindClose(find);
  return total;
}

void CaseSupplementLearningSharedDb() {
  const char* env = std::getenv("AUTOIME_RESOURCES_DIR");
  const std::string resources =
      (env && *env) ? std::string(env)
                    : ExeDir() + "\\..\\..\\..\\shared\\resources";
  if (!FileExistsA(resources + "\\autoime_pinyin.schema.yaml")) {
    std::printf("FAIL supplement_learning_shared_db: resources missing at %s\n",
                resources.c_str());
    CHECK(false);
    return;
  }
  char temp[MAX_PATH]{};
  GetTempPathA(MAX_PATH, temp);
  char instance[64];
  std::snprintf(instance, sizeof(instance), "fit-supp-%lu",
                GetCurrentProcessId());
  const std::string user = std::string(temp) + "autoime-fixture-supp-" + instance;
  RemoveTree(user);

  auto open = [&](RimeEngine* engine) {
    engine->SetModuleDir(ExeDir());
    engine->SetRemote(true);
    engine->SetRemoteInstance(instance);
    engine->SetPaths(resources, user);
    std::string error;
    if (!engine->EnsureReady(&error)) {
      std::printf("FAIL supplement_learning_shared_db: owner unavailable: %s\n",
                  error.c_str());
      return false;
    }
    return true;
  };
  auto type = [](RimeEngine* engine, uintptr_t session, const char* keys) {
    for (const char* p = keys; *p; ++p) {
      engine->ProcessKey(session, static_cast<int>(*p), 0);
    }
  };
  auto find_yes = [](RimeEngine* engine, uintptr_t session, int* index) {
    RimeEngine::Snapshot snapshot;
    if (!engine->GetContext(session, &snapshot)) return false;
    for (size_t i = 0; i < snapshot.candidates.size(); ++i) {
      if (snapshot.candidates[i] == L"是的") {
        *index = static_cast<int>(i);
        return true;
      }
    }
    return false;
  };

  RimeEngine engine;
  if (!open(&engine)) {
    RemoveTree(user);
    return;
  }
  const long long baseline = DirSize(user);  // deployed artifacts, no learning
  uintptr_t session = engine.CreateSession();
  bool confirmed = false;
  if (session != 0) {
    // Ten confirmations so the user-dictionary write dominates open/finalize
    // log churn (one entry is only tens of bytes on disk).
    int commits = 0;
    for (int i = 0; i < 10; ++i) {
      engine.ClearComposition(session);
      type(&engine, session, "sd");
      int index = -1;
      if (!find_yes(&engine, session, &index)) break;
      if (!engine.SelectCandidateOnPage(session, static_cast<size_t>(index)))
        break;
      bool has = false;
      const std::string commit = engine.TakeCommit(session, &has);
      if (!has || commit != "是的") break;
      if (!engine.ConfirmCommit(session)) break;
      ++commits;
    }
    confirmed = commits == 10;
    engine.DestroySession(session);
  }
  std::string owner_error;
  CHECK(engine.ShutdownOwner(&owner_error));
  engine.Shutdown();
  Sleep(200);
  const long long after_commit = DirSize(user);

  RimeEngine engine2;
  bool cancelled = false;
  if (open(&engine2)) {
    const uintptr_t session2 = engine2.CreateSession();
    if (session2 != 0) {
      engine2.ClearComposition(session2);
      type(&engine2, session2, "sd");
      engine2.ClearComposition(session2);  // Esc/no-commit path
      bool has = true;
      engine2.TakeCommit(session2, &has);
      cancelled = !has;
      engine2.DestroySession(session2);
    }
    CHECK(engine2.ShutdownOwner(&owner_error));
    engine2.Shutdown();
  }
  Sleep(200);
  const long long after_cancel = DirSize(user);
  const long long learned_delta = after_commit - baseline;
  const long long cancel_delta = after_cancel - after_commit;
  std::printf("SUPP baseline=%lld after_commit=%lld after_cancel=%lld "
              "learned_delta=%lld cancel_delta=%lld\n",
              baseline, after_commit, after_cancel, learned_delta,
              cancel_delta);
  CHECK(confirmed);
  CHECK(cancelled);
  // Ten confirmations write well over 500 bytes into the leveldb log; a
  // cancelled composition leaves the size essentially unchanged (small
  // open/finalize churn may even shrink it through log rotation).
  CHECK(learned_delta > 500);
  // PLAN-078 review F-05: one learned entry is ~1/10 of the ten-confirmation
  // delta, so the tighter bound still catches a spurious single learn.
  CHECK(cancel_delta < learned_delta / 10);
  CHECK(cancel_delta < 100);
  for (int i = 0; i < 20; ++i) {
    RemoveTree(user);
    if (GetFileAttributesA(user.c_str()) == INVALID_FILE_ATTRIBUTES) break;
    Sleep(100);
  }
}

long long NowUs() {
  static LARGE_INTEGER freq{};
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  return freq.QuadPart ? now.QuadPart * 1000000 / freq.QuadPart : 0;
}

// ------------------------------------------------------- PLAN-003 / PLAN-004

void CaseUserSettingsStore() {
  char temp[MAX_PATH]{};
  GetTempPathA(MAX_PATH, temp);
  const std::string path = std::string(temp) + "autoime-fixture-settings-" +
                           std::to_string(GetCurrentProcessId()) + ".ini";
  DeleteFileA(path.c_str());
  autoime::UserSettings settings;
  std::string error;
  // 1. A missing file means the documented defaults.
  CHECK(autoime::LoadUserSettings(path, &settings, &error));
  CHECK(!settings.traditional);
  CHECK(!settings.full_width);
  CHECK(!settings.ascii_punct);
  CHECK(settings.programmer_mode);
  CHECK(!settings.english_candidates);
  CHECK(settings.generation == 0);
  CHECK(settings.emoji_shortcut == autoime::EmojiShortcut::kCtrlShiftF3);
  // 2. Saving persists and bumps the generation.
  settings.traditional = true;
  settings.ascii_punct = true;
  settings.programmer_mode = false;
  settings.english_candidates = true;
  CHECK(autoime::SaveUserSettings(path, &settings, &error));
  CHECK(settings.generation == 1);
  autoime::UserSettings reloaded;
  CHECK(autoime::LoadUserSettings(path, &reloaded, &error));
  CHECK(reloaded.traditional);
  CHECK(!reloaded.full_width);
  CHECK(reloaded.ascii_punct);
  CHECK(!reloaded.programmer_mode);
  CHECK(reloaded.english_candidates);
  CHECK(reloaded.generation == 1);
  for (const auto chord : {autoime::EmojiShortcut::kCtrlShiftF1, autoime::EmojiShortcut::kCtrlShiftF2,
                           autoime::EmojiShortcut::kDisabled, autoime::EmojiShortcut::kCtrlShiftF3}) {
    reloaded.emoji_shortcut = chord;
    CHECK(autoime::SaveUserSettings(path, &reloaded, &error));
    autoime::UserSettings roundtrip;
    CHECK(autoime::LoadUserSettings(path, &roundtrip, &error) && roundtrip.emoji_shortcut == chord);
  }
  // 3. A profile written by an older version keeps the keys it carries and
  //    takes defaults for the rest (no reset of existing choices).
  {
    FILE* f = std::fopen(path.c_str(), "wb");
    CHECK(f != nullptr);
    if (f) {
      std::fputs("version=1\nprogrammer_mode=1\ngeneration=7\n", f);
      std::fclose(f);
    }
  }
  autoime::UserSettings legacy;
  CHECK(autoime::LoadUserSettings(path, &legacy, &error));
  CHECK(legacy.programmer_mode);
  CHECK(!legacy.english_candidates);
  CHECK(!legacy.traditional);
  CHECK(!legacy.full_width);
  CHECK(!legacy.ascii_punct);
  CHECK(legacy.generation == 7);
  // 4. The TSF-side cache follows the file through the stamp-based refresh
  //    production relies on (PLAN-004 review F3/F9): a Get() whose stamp query
  //    sees a new file time re-reads at once, and the periodic read covers a
  //    file that lands on the same timestamp tick.
  const std::string tmp_path = path + ".tmp";
  {
    // The cache keys on the file's timestamp, which advances in coarse ticks:
    // wait until the clock is 20 ms past the file's time so the save below
    // can only land on a later stamp.
    const ULONGLONG deadline = GetTickCount64() + 3000;
    while (GetTickCount64() < deadline) {
      FILETIME now{};
      GetSystemTimeAsFileTime(&now);
      const uint64_t now_stamp =
          (static_cast<uint64_t>(now.dwHighDateTime) << 32) |
          now.dwLowDateTime;
      if (now_stamp > autoime::FileStamp(path) + 200000ULL) break;  // 20 ms
      Sleep(20);
    }
  }
  autoime::UserSettingsCache cache(path);
  CHECK(cache.Get().programmer_mode);  // programmer_mode=1 from the file
  CHECK(cache.Get().generation == 7);
  autoime::UserSettings next;
  CHECK(autoime::LoadUserSettings(path, &next, &error));
  next.programmer_mode = false;
  next.traditional = true;
  CHECK(autoime::SaveUserSettings(path, &next, &error));
  CHECK(next.generation == 8);
  // No Invalidate(), no waiting: the changed file is read at the next Get().
  CHECK(!cache.Get().programmer_mode);
  CHECK(cache.Get().traditional);
  CHECK(cache.Get().generation == 8);

  // 5. P004-F8: `version=` is read. A file of another format version is
  //    refused whole (the caller keeps its previous state); a file without the
  //    line is an older profile of the same format.
  {
    autoime::UserSettings kept;
    kept.traditional = false;
    CHECK(autoime::LoadUserSettings(path, &kept, &error));
    CHECK(kept.traditional);
    WriteTextFile(path, "version=2\ntraditional=0\n");
    CHECK(!autoime::LoadUserSettings(path, &kept, &error));
    CHECK(!error.empty());
    CHECK(kept.traditional);  // untouched by the refused file
    WriteTextFile(path, "traditional=1\n");
    CHECK(autoime::LoadUserSettings(path, &kept, &error));
    CHECK(kept.traditional);
    CHECK(kept.generation == 0);
    CHECK(kept.programmer_mode);
    // A version line that is present but not this format's number is a
    // corrupt file, not a value with a default (final review, finding 8).
    WriteTextFile(path, "version=abc\ntraditional=1\n");
    CHECK(!autoime::LoadUserSettings(path, &kept, &error));
    CHECK(kept.traditional);
    WriteTextFile(path, "version=0\ntraditional=1\n");
    CHECK(!autoime::LoadUserSettings(path, &kept, &error));
    CHECK(kept.traditional);
  }

  // 6. P004-F8: a read that fails after the first chunk is a failure. The file
  //    is 10 KB of comments with traditional=1 at the end and its tail locked
  //    by another handle: the first two 4 KB chunks read, the third fails.
  {
    std::string big;
    while (big.size() < 9500) big += "# filler line for the settings reader\n";
    big += "traditional=1\n";
    WriteTextFile(path, big);
    HANDLE locker = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                OPEN_EXISTING, 0, nullptr);
    CHECK(locker != INVALID_HANDLE_VALUE);
    // The third 4 KB chunk starts at 8192: lock exactly that range.
    const BOOL locked = LockFile(locker, 8192, 0, 4096, 0);
    CHECK(locked);
    autoime::UserSettings partial;
    partial.traditional = false;
    error.clear();
    const bool loaded = autoime::LoadUserSettings(path, &partial, &error);
    if (locker != INVALID_HANDLE_VALUE) {
      UnlockFile(locker, 8192, 0, 4096, 0);
      CloseHandle(locker);
    }
    CHECK(!loaded);
    CHECK(!error.empty());
    CHECK(!partial.traditional);
  }

  // 7. P004-F8: a failed replace leaves no settings.ini.tmp behind. The
  //    destination is open without FILE_SHARE_DELETE, so MoveFileEx refuses.
  {
    autoime::UserSettings save;
    save.traditional = true;
    const std::string before = ReadFileUtf8(path);
    HANDLE holder = CreateFileW(U8ToWide(path).c_str(), GENERIC_READ,
                                FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0,
                                nullptr);
    CHECK(holder != INVALID_HANDLE_VALUE);
    error.clear();
    const bool saved = autoime::SaveUserSettings(path, &save, &error);
    CHECK(!saved);
    CHECK(save.generation == 0);  // unchanged on failure
    if (holder != INVALID_HANDLE_VALUE) CloseHandle(holder);
    CHECK(!ExistsUtf8(tmp_path));
    CHECK(ReadFileUtf8(path) == before);
  }
  DeleteFileA(path.c_str());
  DeleteFileA(tmp_path.c_str());
}

// Programmer mode is a routing preference: idle Chinese input leaves the listed
// ASCII punctuation to the host and keeps everything else unchanged.
void CaseProgrammerModePunctuation() {
  FakeTarget target;
  KeyRouter router;
  router.SetTarget(&target);
  target.programmer = true;
  struct Expect {
    WPARAM vk;
    bool shift;
    bool eaten;
    const char* label;
  };
  const Expect kKeys[] = {
      {VK_OEM_2, false, false, "slash"},
      {VK_OEM_2, true, false, "question"},
      {VK_OEM_MINUS, false, false, "hyphen"},
      {VK_OEM_MINUS, true, false, "underscore"},
      {VK_OEM_4, false, false, "lbracket"},
      {VK_OEM_4, true, false, "lbrace"},
      {VK_OEM_6, true, false, "rbrace"},
      {VK_OEM_5, false, false, "backslash"},
      {VK_OEM_COMMA, true, false, "lt"},
      {VK_OEM_PERIOD, true, false, "gt"},
      // Unshifted comma/period keep the Chinese punctuation path.
      {VK_OEM_COMMA, false, true, "comma"},
      {VK_OEM_PERIOD, false, true, "period"},
      {VK_OEM_1, false, true, "semicolon"},
  };
  for (const Expect& c : kKeys) {
    KeyEvent key;
    key.vk = c.vk;
    key.mods.shift = c.shift;
    const RouteDecision test = router.OnTestKeyDown(key, router.generation());
    const RouteDecision down = router.OnKeyDown(key, router.generation());
    CHECK(test.eat == c.eaten);
    CHECK(down.eat == c.eaten);
    router.OnKeyUp(key, router.generation());
  }
  // A decimal point after a digit belongs to the host even with the programmer
  // preset on: the caret rule is evaluated first, and the preset would not
  // take the unshifted period anyway (PLAN-004 review F3: both preferences are
  // on in this cell). The shifted forms show the two different exits.
  target.programmer = true;
  target.after_digit = true;
  KeyEvent period;
  period.vk = VK_OEM_PERIOD;
  RouteDecision decision = router.OnTestKeyDown(period, router.generation());
  CHECK(!decision.eat);
  CHECK(decision.reason == RouteReason::kPassDecimalPoint);
  router.OnKeyUp(period, router.generation());
  KeyEvent gt;
  gt.vk = VK_OEM_PERIOD;
  gt.mods.shift = true;  // `>` after a digit: a programmer literal, not a decimal
  decision = router.OnTestKeyDown(gt, router.generation());
  CHECK(!decision.eat);
  CHECK(decision.reason == RouteReason::kPassProgrammerLiteral);
  router.OnKeyUp(gt, router.generation());
  target.after_digit = false;
  // A composition still consumes the punctuation whatever the preference says.
  target.composing = true;
  KeyEvent slash;
  slash.vk = VK_OEM_2;
  CHECK(router.OnTestKeyDown(slash, router.generation()).eat);
  router.OnKeyUp(slash, router.generation());
  // English mode keeps typing punctuation directly.
  target.composing = false;
  target.ascii = true;
  CHECK(!router.OnTestKeyDown(slash, router.generation()).eat);
  router.OnKeyUp(slash, router.generation());
}

// A declined engine operation must not swallow the key: when librime declines
// a punctuation key the host inserts it, idle (PLAN-004) and over a composition
// (review F1: `nihao` + `;` committed 你好 and dropped the `;`). A key the
// engine never answered is a different case: it is not handed back (F6), or a
// lost owner would type ASCII `,` `;` `/` into a Chinese-punctuation document.
void CaseEngineDeclinedPunctuationPasses() {
  FakeTarget target;
  KeyRouter router;
  router.SetTarget(&target);
  target.accept = false;
  KeyEvent key;
  key.vk = VK_OEM_1;
  const RouteDecision test = router.OnTestKeyDown(key, router.generation());
  const RouteDecision down = router.OnKeyDown(key, router.generation());
  CHECK(test.eat);   // Test promised to handle it ...
  CHECK(!down.eat);  // ... but the engine declined, so the host gets it back
  CHECK(down.reason == RouteReason::kPassEngineDeclined);
  router.OnKeyUp(key, router.generation());
  // A letter the engine declines keeps the previous contract (it was eaten), so
  // no half-typed pre-edit is handed to the host.
  target.accept = true;
  KeyEvent letter;
  letter.vk = 'A';
  CHECK(router.OnTestKeyDown(letter, router.generation()).eat);
  target.accept = false;
  CHECK(router.OnKeyDown(letter, router.generation()).eat);
  router.OnKeyUp(letter, router.generation());

  // F1: the same punctuation key over a composition.
  struct PunctKey {
    WPARAM vk;
    bool shift;
    const char* label;
  };
  const PunctKey kKeys[] = {
      {VK_OEM_1, false, "semicolon"},   {VK_OEM_COMMA, false, "comma"},
      {VK_OEM_PERIOD, false, "period"}, {VK_OEM_2, false, "slash"},
      {VK_OEM_MINUS, false, "hyphen"},  {VK_OEM_PLUS, true, "plus"},
      {'1', true, "shift_1"},           {'9', true, "shift_9"},
  };
  for (const PunctKey& c : kKeys) {
    target.composing = true;
    target.accept = false;
    KeyEvent k;
    k.vk = c.vk;
    k.mods.shift = c.shift;
    const RouteDecision promise = router.OnTestKeyDown(k, router.generation());
    const RouteDecision actual = router.OnKeyDown(k, router.generation());
    CHECK(promise.eat && promise.reason == RouteReason::kEatComposingKey);
    CHECK(!actual.eat);
    CHECK(actual.reason == RouteReason::kPassEngineDeclined);
    router.OnKeyUp(k, router.generation());
  }
  // Other composing keys keep the eaten contract when declined: Return,
  // Backspace and Escape handed to the host would edit the document under a
  // pre-edit the IME still owns.
  const WPARAM kComposingOnly[] = {VK_RETURN, VK_BACK, VK_ESCAPE, VK_SPACE};
  for (WPARAM vk : kComposingOnly) {
    target.composing = true;
    target.accept = false;
    KeyEvent k;
    k.vk = vk;
    CHECK(router.OnTestKeyDown(k, router.generation()).eat);
    CHECK(router.OnKeyDown(k, router.generation()).eat);
    router.OnKeyUp(k, router.generation());
  }

  // F6: not consumed because nobody answered - the key is not handed back.
  target.composing = false;
  target.accept = false;
  target.answered = false;
  RouteDecision unanswered = router.OnTestKeyDown(key, router.generation());
  unanswered = router.OnKeyDown(key, router.generation());
  CHECK(unanswered.eat);
  CHECK(unanswered.reason == RouteReason::kEatPunctuation);
  router.OnKeyUp(key, router.generation());
  target.composing = true;
  KeyEvent comma;
  comma.vk = VK_OEM_COMMA;
  CHECK(router.OnTestKeyDown(comma, router.generation()).eat);
  unanswered = router.OnKeyDown(comma, router.generation());
  CHECK(unanswered.eat);
  CHECK(unanswered.reason == RouteReason::kEatComposingKey);
  router.OnKeyUp(comma, router.generation());
}

// ---- PLAN-004 review F1/F5: punctuation with a real engine ------------------

// The production KeyRouter driving a real librime session. `document` is what
// the host document receives: every text the engine committed plus, for each
// key the router handed back, the character the host itself inserts.
class EngineTarget final : public IKeyTarget {
 public:
  EngineTarget(RimeEngine* engine, uintptr_t session)
      : engine_(engine), session_(session) {}
  bool ascii = false;
  bool programmer = false;
  bool answered = true;
  bool composing = false;
  std::string document;

  bool Composing() override { return composing; }
  bool AsciiMode() override { return ascii; }
  bool EngineReady() override { return true; }
  bool Sensitive() override { return false; }
  bool CaretFollowsDigit() override { return false; }
  bool ProgrammerMode() override { return programmer; }
  bool ProcessKey(int keysym, int mask) override {
    const bool consumed = engine_->ProcessKey(session_, keysym, mask);
    answered = engine_->ready();
    return consumed;
  }
  bool EngineAnsweredLastKey() override { return answered; }
  void ToggleMode() override {}
  void CancelComposition() override {}
  void Reset() {
    engine_->ClearComposition(session_);
    Collect();
    document.clear();
  }
  // One physical key through the router, the way CTextService replays it.
  void Press(KeyRouter* router, WPARAM vk, bool shift) {
    const KeyEvent key = Make(vk, shift);
    const RouteDecision down = router->OnKeyDown(key, router->generation());
    router->OnKeyUp(key, router->generation());
    if (!down.eat && down.keysym >= 0x20 && down.keysym < 0x7f)
      document += static_cast<char>(down.keysym);  // inserted by the host
    Collect();
    last_ = down;
  }

 private:
  void Collect() {
    for (;;) {
      bool has = false;
      const std::string text = engine_->TakeCommit(session_, &has);
      if (!has) break;
      document += text;
    }
    RimeEngine::Snapshot snapshot;
    composing = engine_->GetContext(session_, &snapshot) &&
                (snapshot.is_composing || !snapshot.candidates.empty());
  }
  RimeEngine* engine_;
  uintptr_t session_;
  RouteDecision last_;

 public:
  const RouteDecision& last() const { return last_; }
};

// What the document must hold after the key, per settings and state. This is
// the truth table of librime 1.13.1 with this schema plus the F1/F5 contract:
//  - Chinese punctuation: the schema's half_shape / full_shape mapping.
//  - English punctuation, half width: the character the user typed. librime
//    declines the key there; the engine adapter commits it (F1).
//  - English punctuation, full width: librime keeps the key and commits the
//    full-width form of the typed character (F5: width still applies).
struct MatrixKey {
  WPARAM vk;
  bool shift;
  const char* label;
  char ascii;
};

std::string MatrixExpect(bool ascii_punct, bool full_width, bool composing,
                         const MatrixKey& k) {
  std::string text;
  const bool wide = full_width;
  switch (k.ascii) {
    case ';': text = ascii_punct ? (wide ? "；" : ";") : "；"; break;
    case ',': text = ascii_punct ? (wide ? "，" : ",") : "，"; break;
    case '.': text = ascii_punct ? (wide ? "．" : ".") : "。"; break;
    case '/':
      // Idle with Chinese punctuation the symbol candidates open instead.
      if (!ascii_punct && !composing) return "";
      text = ascii_punct ? "/" : "、";
      if (wide) text = "／";
      break;
    case '-': text = wide ? "－" : "-"; break;
    case '+': text = wide ? "＋" : "+"; break;
  }
  if (composing) {
    // `.` and `-` are page keys while a composition has a menu.
    if (k.ascii == '.' || k.ascii == '-') return "";
    // `nihao` + `/` with Chinese punctuation keeps composing (你好、 with
    // the symbol candidates) instead of committing.
    if (k.ascii == '/' && !ascii_punct) return "";
    return "你好" + text;
  }
  return text;
}

void CaseSegmentSelectionRealEngine() {
  if (!RequirePersonalResources("segment_selection_real_engine")) return;
  const std::string user = CloneCompiledProfile("engine-segment");
  RimeEngine engine;
  engine.SetPaths(ResourcesDirUtf8(), user);
  std::string error;
  if (!engine.EnsureReady(&error)) {
    std::printf("FAIL segment setup: %s\n", error.c_str());
    CHECK(false);
    RemoveTreeUtf8(user);
    return;
  }
  const uintptr_t session = engine.CreateSession();
  CHECK(session != 0);
  CHECK(engine.SetOption(session, "simplification", true));
  auto input = [&](const std::string& spelling) {
    for (const unsigned char ch : spelling) CHECK(engine.ProcessKey(session, ch, 0));
  };
  auto snapshot = [&]() {
    RimeEngine::Snapshot snap;
    CHECK(engine.GetContext(session, &snap));
    return snap;
  };
  auto select = [&](const std::wstring& text) {
    for (int page = 0; page < 30; ++page) {
      const auto snap = snapshot();
      const auto found = std::find(snap.candidates.begin(), snap.candidates.end(), text);
      if (found != snap.candidates.end()) {
        return engine.SelectCandidateOnPage(session,
            static_cast<size_t>(found - snap.candidates.begin()));
      }
      if (snap.is_last_page || !engine.ProcessKey(session, 0xff56, 0)) break;
    }
    return false;
  };
  auto committed = [&](const std::string& text) {
    bool has = false;
    CHECK(engine.TakeCommit(session, &has) == text);
    CHECK(has == !text.empty());
  };
  for (const std::string spelling : {"shide", "sd", "shid", "shde"}) {
    input(spelling);
    CHECK(snapshot().segment_available);
    CHECK(engine.ProcessKey(session, 0xff09, 0));
    const auto local = snapshot();
    CHECK(local.segment_local && !local.candidates.empty());
    for (const auto& candidate : local.candidates) CHECK(candidate.size() == 1);
    CHECK(select(L"是"));
    const auto locked = snapshot();
    CHECK(!locked.segment_local && locked.segment_prefix_end == 1);
    CHECK(locked.preedit_utf8 == (spelling.back() == 'd' ? "是 d" : "是 de"));
    committed("");
    CHECK(select(L"的"));
    committed("是的");
    committed("");
    CHECK(!snapshot().is_composing);
  }
  for (const bool split_tail : {false, true}) {
    input("zhangruolan");
    CHECK(engine.ToggleSegment(session));
    CHECK(select(L"张"));
    committed("");
    if (split_tail) {
      CHECK(engine.ToggleSegment(session));
      CHECK(select(L"若"));
      committed("");
      CHECK(select(L"兰"));
    } else {
      CHECK(select(L"若兰"));
    }
    committed("张若兰");
    committed("");
  }
  for (const std::string spelling : {"shi", "xian", "autostack"}) {
    input(spelling);
    CHECK(!snapshot().segment_available);
    CHECK(!engine.ToggleSegment(session));
    CHECK(snapshot().is_composing);
    engine.ClearComposition(session);
  }
  input("xi'an");
  CHECK(engine.ToggleSegment(session));
  const auto apostrophe = snapshot();
  CHECK(apostrophe.preedit_utf8 == "xi'an" && apostrophe.segment_local);
  CHECK(apostrophe.preedit_sel_start == 0 && apostrophe.preedit_sel_end == 3);
  CHECK(engine.ToggleSegment(session));
  CHECK(!snapshot().segment_local && snapshot().is_composing);
  CHECK(engine.ProcessKey(session, 0xff1b, 0));
  committed("");
  input("jietu");
  auto full = snapshot();
  CHECK(!full.candidates.empty() && full.candidates[0] == L"截图");
  CHECK(!engine.SelectCandidateOnPage(session, 0, full.version + 1, true));
  CHECK(snapshot().version == full.version);
  CHECK(engine.SelectCandidateOnPage(session, 0, full.version, true));
  committed("截图");
  CHECK(!snapshot().is_composing);

  input("nihao");
  CHECK(engine.ToggleSegment(session));
  const auto partial = snapshot();
  CHECK(partial.segment_local && !partial.candidates.empty());
  CHECK(!engine.SelectCandidateOnPage(session, 0, partial.version, true));
  CHECK(snapshot().preedit_utf8 == partial.preedit_utf8);
  committed("");
  engine.ClearComposition(session);
  engine.DestroySession(session);
  engine.Shutdown();
  RemoveTreeUtf8(user);
}

void CaseTsfSegmentCommit() {
  if (!RequirePersonalResources("tsf_segment_commit")) return;
  const std::string profile = CloneCompiledProfile("tsf-segment");
  CHECK(TestSegmentTsfCommit(ResourcesDirUtf8(), profile));
  RemoveTreeUtf8(profile);
}

void CheckSegmentBinding(const char* configured, bool pipe) {
  if (!RequirePersonalResources("segment_binding")) return;
  const std::string profile = TempDirUtf8() + (pipe ? "autoime-fixture-pipe-" :
      "autoime-fixture-tab-fallback-") + std::to_string(GetCurrentProcessId());
  CreateDirectoryA(profile.c_str(), nullptr);
  WriteTextFile(profile + "\\autoime_pinyin.custom.yaml",
                std::string("patch:\n  autoime_segment/key: '") + configured + "'\n");
  RimeEngine engine;
  engine.SetPaths(ResourcesDirUtf8(), profile);
  std::string error;
  if (!engine.EnsureReady(&error) || engine.fallback()) {
    std::printf("FAIL segment binding setup: %s %s\n", error.c_str(),
                engine.deployment_detail().c_str());
    CHECK(false);
    engine.Shutdown();
    RemoveTreeUtf8(profile);
    return;
  }
  const uintptr_t session = engine.CreateSession();
  CHECK(session != 0);
  for (const unsigned char key : std::string("shide")) CHECK(engine.ProcessKey(session, key, 0));
  if (pipe) {
    CHECK(engine.ProcessKey(session, 0xff09, 0));
    RimeEngine::Snapshot native_tab;
    CHECK(engine.GetContext(session, &native_tab) && !native_tab.segment_local);
    CHECK(engine.ProcessKey(session, 0xff57, 0));
  }
  CHECK(engine.ProcessKey(session, pipe ? '|' : 0xff09, pipe ? 1 : 0));
  RimeEngine::Snapshot first;
  CHECK(engine.GetContext(session, &first) && first.segment_local);
  CHECK(!engine.ToggleSegment(session, first.version + 1));
  CHECK(engine.ProcessKey(session, pipe ? '|' : 0xff09, pipe ? 1 : 0));
  RimeEngine::Snapshot second;
  CHECK(engine.GetContext(session, &second) && !second.segment_local);
  CHECK(second.preedit_utf8 == "shi de");
  engine.ClearComposition(session);
  CHECK(!engine.ToggleSegment(session));
  engine.DestroySession(session);
  engine.Shutdown();
  RemoveTreeUtf8(profile);
}

void CaseSegmentPipeBinding() { CheckSegmentBinding("|", true); }
void CaseSegmentInvalidBinding() { CheckSegmentBinding("unexpected", false); }

void CaseSegmentLearningReopen() {
  if (!RequirePersonalResources("segment_learning_reopen")) return;
  const auto profile = CloneCompiledProfile("segment-reopen");
  const auto shortcuts_path = profile + "\\custom_phrase.txt";
  const auto original_shortcuts = ReadFileUtf8(shortcuts_path);
  CHECK(!original_shortcuts.empty());
  {
    RimeEngine engine;
    engine.SetPaths(ResourcesDirUtf8(), profile);
    std::string error;
    CHECK(engine.EnsureReady(&error));
    const auto first = engine.CreateSession();
    const auto second = engine.CreateSession();
    auto type = [&](uintptr_t session, const std::string& spelling) {
      for (const unsigned char ch : spelling) CHECK(engine.ProcessKey(session, ch, 0));
    };
    auto select = [&](uintptr_t session, const std::wstring& text) {
      for (int page = 0; page < 30; ++page) {
        RimeEngine::Snapshot snap;
        if (!engine.GetContext(session, &snap)) break;
        const auto found = std::find(snap.candidates.begin(), snap.candidates.end(), text);
        if (found != snap.candidates.end()) {
          return engine.SelectCandidateOnPage(session,
              static_cast<size_t>(found - snap.candidates.begin()), snap.version);
        }
        if (snap.is_last_page || !engine.ProcessKey(session, 0xff56, 0)) break;
      }
      return false;
    };
    auto learn = [&](uintptr_t session, const std::string& spelling) {
      type(session, spelling);
      CHECK(engine.ToggleSegment(session));
      CHECK(select(session, L"事"));
      CHECK(select(session, L"得"));
      bool has = false;
      uint64_t token = 0;
      CHECK(engine.TakeCommit(session, &has, nullptr, &token) == "事得" && has);
      CHECK(token && engine.ConfirmCommit(session, token));
    };
    type(second, "shide");
    CHECK(engine.ToggleSegment(second) && select(second, L"是"));
    learn(first, "shide");
    CHECK(engine.ProcessKey(second, 0xff1b, 0));
    CHECK(engine.LearnedCommitCount(first, "shi de", "是的") == -1);
    CHECK(engine.LearnedCommitCount(second, "shi de", "事得") == 1);
    learn(second, "shidei");
    CHECK(engine.LearnedCommitCount(first, "shi dei", "事得") == 1);
    type(first, "shide");
    RimeEngine::Snapshot snap;
    CHECK(engine.GetContext(first, &snap) && snap.can_forget_highlighted);
    CHECK(!snap.candidates.empty() && snap.candidates.front() == L"事得");
    CHECK(engine.ForgetLearnedCandidate(first, 0, snap.version));
    CHECK(engine.LearnedCommitCount(second, "shi de", "事得") == -1);
    CHECK(engine.LearnedCommitCount(first, "shi dei", "事得") == 1);
    engine.DestroySession(first);
    engine.DestroySession(second);
    engine.Shutdown();
  }
  {
    RimeEngine reopened;
    reopened.SetPaths(ResourcesDirUtf8(), profile);
    std::string error;
    CHECK(reopened.EnsureReady(&error));
    const auto session = reopened.CreateSession();
    CHECK(reopened.LearnedCommitCount(session, "shi de", "事得") == -1);
    CHECK(reopened.LearnedCommitCount(session, "shi dei", "事得") == 1);
    for (const unsigned char ch : std::string("shidei"))
      CHECK(reopened.ProcessKey(session, ch, 0));
    RimeEngine::Snapshot snap;
    CHECK(reopened.GetContext(session, &snap) && !snap.candidates.empty());
    CHECK(std::find(snap.candidates.begin(), snap.candidates.end(), L"事得") != snap.candidates.end());
    reopened.ClearComposition(session);
    for (const unsigned char ch : std::string("shide"))
      CHECK(reopened.ProcessKey(session, ch, 0));
    CHECK(reopened.GetContext(session, &snap) && !snap.candidates.empty());
    CHECK(std::find(snap.candidates.begin(), snap.candidates.end(), L"是的") != snap.candidates.end());
    reopened.ClearComposition(session);
    for (const unsigned char ch : std::string("gaosuhuancun"))
      CHECK(reopened.ProcessKey(session, ch, 0));
    CHECK(reopened.GetContext(session, &snap) && !snap.candidates.empty());
    CHECK(!snap.candidates.empty() && snap.candidates.front() == L"高速缓存");
    CHECK(ReadFileUtf8(shortcuts_path) == original_shortcuts);
    reopened.DestroySession(session);
    reopened.Shutdown();
  }
  RemoveTreeUtf8(profile);
}

// Test the ordinary punctuation, programming and paging paths against the
// real engine, including the text that reaches the host.
void CaseEnglishPunctuationRealEngine() {
  if (!RequirePersonalResources("english_punctuation_real_engine")) return;
  // The text rule itself (no engine needed).
  std::string text;
  CHECK(EnglishPunctuationText('+', 0, &text) && text == "+");
  CHECK(EnglishPunctuationText(';', 0, &text) && text == ";");
  CHECK(EnglishPunctuationText('?', 1, &text) && text == "?");
  CHECK(EnglishPunctuationText(0x7e, 0, &text) && text == "~");
  CHECK(!EnglishPunctuationText('a', 0, &text));
  CHECK(!EnglishPunctuationText('Z', 1, &text));
  CHECK(!EnglishPunctuationText('9', 0, &text));
  CHECK(!EnglishPunctuationText('+', 4, &text));  // Ctrl
  CHECK(!EnglishPunctuationText(0xff08, 0, &text));
  CHECK(!EnglishPunctuationText(' ', 0, &text));

  const std::string user = CloneCompiledProfile("engine-punct");
  RimeEngine engine;
  engine.SetPaths(ResourcesDirUtf8(), user);
  std::string error;
  if (!engine.EnsureReady(&error)) {
    std::printf("FAIL english_punctuation_real_engine: engine unavailable: %s\n",
                error.c_str());
    CHECK(false);
    RemoveTreeUtf8(user);
    return;
  }
  const uintptr_t session = engine.CreateSession();
  CHECK(session != 0);
  EngineTarget target(&engine, session);
  KeyRouter router;
  router.SetTarget(&target);
  router.OnFocus(1, true);
  const MatrixKey kKeys[] = {
      {VK_OEM_1, false, ";", ';'},        {VK_OEM_COMMA, false, ",", ','},
      {VK_OEM_PERIOD, false, ".", '.'},   {VK_OEM_2, false, "/", '/'},
      {VK_OEM_MINUS, false, "-", '-'},    {VK_OEM_PLUS, true, "Shift+=", '+'},
  };
  auto apply = [&](bool ascii_mode, bool ascii_punct, bool full_width) {
    target.Reset();
    // F10 with a real engine: every option call reports what the engine took.
    CHECK(engine.SetOption(session, "ascii_mode", ascii_mode));
    CHECK(engine.SetOption(session, "simplification", true));
    CHECK(engine.SetOption(session, "full_shape", full_width));
    CHECK(engine.SetOption(session, "ascii_punct", ascii_punct));
    bool value = false;
    CHECK(engine.GetOption(session, "ascii_punct", &value) && value == ascii_punct);
    CHECK(engine.GetOption(session, "full_shape", &value) && value == full_width);
  };
  int cells = 0;
  int mismatches = 0;
  for (int ascii_mode = 0; ascii_mode < 2; ++ascii_mode)
    for (int programmer = 0; programmer < 2; ++programmer)
      for (int ascii_punct = 0; ascii_punct < 2; ++ascii_punct)
        for (int full_width = 0; full_width < 2; ++full_width)
          for (int composing = 0; composing < (ascii_mode ? 1 : 2); ++composing)
            for (const MatrixKey& k : kKeys) {
              apply(ascii_mode != 0, ascii_punct != 0, full_width != 0);
              target.ascii = ascii_mode != 0;
              target.programmer = programmer != 0;
              if (composing) {
                for (const char* p = "nihao"; *p; ++p)
                  target.Press(&router, static_cast<WPARAM>(std::toupper(*p)), false);
                if (target.document != "" || !target.composing)
                  CHECK(false);  // the letters compose and commit nothing
              }
              target.Press(&router, k.vk, k.shift);
              std::string expected = MatrixExpect(ascii_punct != 0,
                                                  full_width != 0, composing != 0, k);
              if (ascii_mode) expected = std::string(1, k.ascii);
              // Programmer preset: idle Chinese hands `/` and `-` to the host.
              if (programmer && !composing && (k.ascii == '/' || k.ascii == '-'))
                expected = std::string(1, k.ascii);
              ++cells;
              if (target.document != expected) {
                ++mismatches;
                std::printf(
                    "MATRIX MISMATCH ascii_mode=%d programmer=%d ascii_punct=%d "
                    "full_width=%d composing=%d key=%s document=%s expected=%s "
                    "eat=%d reason=%d\n",
                    ascii_mode, programmer, ascii_punct, full_width, composing,
                    k.label, target.document.c_str(), expected.c_str(),
                    target.last().eat ? 1 : 0,
                    static_cast<int>(target.last().reason));
              }
            }
  CHECK(cells == 144);
  CHECK(mismatches == 0);
  std::printf("ENGINE punct_matrix cells=%d\n", cells);

  // Period and Page Down must reach the same candidates, including when the
  // highlighted candidate covers only the first syllable of "nihao".
  std::vector<RimeEngine::Snapshot> page_down;
  for (const WPARAM page_key : {VK_NEXT, VK_OEM_PERIOD}) {
    apply(false, false, false);
    target.ascii = false;
    target.programmer = true;
    for (const char* p = "NIHAO"; *p; ++p) target.Press(&router, *p, false);
    const size_t limit = page_key == VK_NEXT ? 64 : page_down.size();
    for (size_t i = 0; i < limit; ++i) {
      target.Press(&router, page_key, false);
      CHECK(target.last().eat && target.document.empty() && target.composing);
      RimeEngine::Snapshot snap;
      CHECK(engine.GetContext(session, &snap) && !snap.candidates.empty());
      if (page_key == VK_NEXT) {
        const bool pressed_on_last_page =
            !page_down.empty() && page_down.back().is_last_page;
        page_down.push_back(std::move(snap));
        if (pressed_on_last_page) break;
      } else {
        const RimeEngine::Snapshot& expected = page_down[i];
        CHECK(snap.page_no == expected.page_no);
        CHECK(snap.is_last_page == expected.is_last_page);
        CHECK(snap.highlighted == expected.highlighted);
        CHECK(snap.candidates == expected.candidates);
        CHECK(snap.preedit_utf8 == expected.preedit_utf8);
        CHECK(snap.commit_preview_utf8 == expected.commit_preview_utf8);
      }
    }
  }
  CHECK(page_down.size() > 2 && page_down[page_down.size() - 2].is_last_page);

  // F5, the whole symbol row: what each key produces idle and after a
  // composition, under the four width/punctuation settings, frozen from the
  // real engine. In the English-punctuation columns every key that is not a
  // page or delimiter key must put its character into the document exactly
  // once - never dropped (F1), never doubled - and full width gives the
  // full-width form (F5).
  const MatrixKey kAll[] = {
      {VK_OEM_1, false, ";", ';'},         {VK_OEM_1, true, ":", ':'},
      {VK_OEM_COMMA, false, ",", ','},     {VK_OEM_COMMA, true, "<", '<'},
      {VK_OEM_PERIOD, false, ".", '.'},    {VK_OEM_PERIOD, true, ">", '>'},
      {VK_OEM_2, false, "/", '/'},         {VK_OEM_2, true, "?", '?'},
      {VK_OEM_MINUS, false, "-", '-'},     {VK_OEM_MINUS, true, "_", '_'},
      {VK_OEM_PLUS, false, "=", '='},      {VK_OEM_PLUS, true, "+", '+'},
      {VK_OEM_3, false, "`", '`'},         {VK_OEM_3, true, "~", '~'},
      {VK_OEM_4, false, "[", '['},         {VK_OEM_4, true, "{", '{'},
      {VK_OEM_5, false, "\\", '\\'},       {VK_OEM_5, true, "|", '|'},
      {VK_OEM_6, false, "]", ']'},         {VK_OEM_6, true, "}", '}'},
      {VK_OEM_7, false, "'", '\''},        {VK_OEM_7, true, "\"", '"'},
      {'1', true, "!", '!'},               {'2', true, "@", '@'},
      {'3', true, "#", '#'},               {'4', true, "$", '$'},
      {'5', true, "%", '%'},               {'6', true, "^", '^'},
      {'7', true, "&", '&'},               {'8', true, "*", '*'},
      {'9', true, "(", '('},               {'0', true, ")", ')'},
  };
  // The Chinese-punctuation column of the truth table (librime 1.13.1 with
  // this schema): "" = a symbol candidate list opens, nothing is committed.
  struct CnTruth {
    char ascii;
    const char* idle_half;
    const char* composing_half;
    const char* idle_full;
    const char* composing_full;
  };
  const CnTruth kCn[] = {
      {';', "；", "你好；", "；", "你好；"},
      {':', "：", "你好：", "：", "你好："},
      {',', "，", "你好，", "，", "你好，"},
      {'<', "", "", "", ""},
      {'.', "。", "", "。", ""},
      {'>', "", "", "", ""},
      {'/', "", "", "", ""},
      {'?', "？", "你好？", "？", "你好？"},
      {'-', "-", "", "－", ""},
      {'_', "——", "你好——", "——", "你好——"},
      {'=', "", "", "", ""},
      {'+', "+", "你好+", "＋", "你好＋"},
      {'`', "", "", "", ""},
      {'~', "", "", "～", "你好～"},
      {'[', "", "", "", ""},
      {'{', "", "", "", ""},
      {'\\', "", "", "", ""},
      {'|', "", "", "", ""},
      {']', "", "", "", ""},
      {'}', "", "", "", ""},
      {'\'', "‘", "", "‘", ""},
      {'"', "“", "你好”", "“", "你好”"},
      {'!', "！", "你好！", "！", "你好！"},
      {'@', "", "", "", ""},
      {'#', "", "", "", ""},
      {'$', "", "", "", ""},
      {'%', "", "", "", ""},
      {'^', "……", "你好……", "……", "你好……"},
      {'&', "&", "你好&", "＆", "你好＆"},
      {'*', "", "", "", ""},
      {'(', "（", "你好（", "（", "你好（"},
      {')', "）", "你好）", "）", "你好）"},
  };
  auto full_width_of = [](char c) {
    // U+FF01..U+FF5E for 0x21..0x7E, three UTF-8 bytes.
    const uint32_t cp = 0xFEE0u + static_cast<unsigned char>(c);
    std::string out(1, static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    return out;
  };
  // Page keys while a composition has a menu, and the keys librime takes into
  // the input instead of committing it: the delimiters and `@`.
  auto page_or_delimiter = [](char c) {
    return c == '.' || c == '-' || c == '=' || c == '`' || c == '\'' ||
           c == '@';
  };
  const char* kSettingNames[] = {"cn_hw", "cn_fw", "en_hw", "en_fw"};
  int truth_cells = 0;
  int truth_mismatches = 0;
  for (int setting = 0; setting < 4; ++setting) {
    const bool ascii_punct = setting >= 2;
    const bool full_width = (setting % 2) == 1;
    for (int composing = 0; composing < 2; ++composing)
      for (const MatrixKey& k : kAll) {
        apply(false, ascii_punct, full_width);
        target.ascii = false;
        target.programmer = false;
        if (composing)
          for (const char* p = "nihao"; *p; ++p)
            target.Press(&router, static_cast<WPARAM>(std::toupper(*p)), false);
        target.Press(&router, k.vk, k.shift);
        // `` ` `` opens symbol candidates in every setting (nothing commits).
        const bool backtick = k.ascii == '`';
        // Page keys while a composition has a menu, and the delimiters.
        const bool paging = composing && page_or_delimiter(k.ascii);
        std::string expected;
        if (ascii_punct) {
          const std::string typed =
              full_width ? full_width_of(k.ascii) : std::string(1, k.ascii);
          expected = (backtick || paging) ? "" : (composing ? "你好" : "") + typed;
        } else {
          for (const CnTruth& t : kCn) {
            if (t.ascii != k.ascii) continue;
            expected = full_width ? (composing ? t.composing_full : t.idle_full)
                                  : (composing ? t.composing_half : t.idle_half);
          }
        }
        ++truth_cells;
        if (target.document != expected) {
          ++truth_mismatches;
          std::printf("TRUTH MISMATCH %s comp=%d key=%s document=%s expected=%s\n",
                      kSettingNames[setting], composing, k.label,
                      target.document.c_str(), expected.c_str());
        }
        // Every key went through the engine (no host insertion needed) ...
        CHECK(target.last().eat);
        if (ascii_punct && !backtick && !paging) {
          // ... and the English-punctuation key is in the document once.
          const std::string typed =
              full_width ? full_width_of(k.ascii) : std::string(1, k.ascii);
          size_t count = 0;
          for (size_t at = target.document.find(typed); at != std::string::npos;
               at = target.document.find(typed, at + typed.size()))
            ++count;
          CHECK(count == 1);
        }
      }
  }
  CHECK(truth_cells == 256);
  CHECK(truth_mismatches == 0);
  std::printf("ENGINE punct_truth cells=%d\n", truth_cells);
  engine.DestroySession(session);
  engine.Shutdown();
  RemoveTreeUtf8(user);
}

// A failed save must leave the previous table (and its recall) intact.
void CasePersonalTransactionRollback() {
  if (!RequirePersonalResources("personal_transaction_rollback")) return;
  const std::string user = CloneCompiledProfile("rollback");
  RimeEngine engine;
  engine.SetPaths(ResourcesDirUtf8(), user);
  std::string error;
  if (!engine.EnsureReady(&error)) {
    std::printf("FAIL personal_transaction_rollback: engine unavailable: %s\n",
                error.c_str());
    CHECK(false);
    RemoveTreeUtf8(user);
    return;
  }
  bool already = false;
  std::string detail;
  CHECK(autoime::PersonalAdd(engine, "奥司他韦", "ao si ta wei", &already,
                             &detail));
  const std::string table = user + "\\autoime_personal.dict.yaml";
  const std::string before = ReadFileUtf8(table);
  CHECK(!before.empty());
  // (1) A read-only table: Commit fails at the replace, nothing is written and
  // no temporary file survives the failure (V-05 failure path, P003-F8).
  SetFileAttributesW(U8ToWide(table).c_str(), FILE_ATTRIBUTE_READONLY);
  CHECK(!autoime::PersonalAdd(engine, "新词", "xin ci", &already, &detail));
  CHECK(detail.find("无法写入个人词库文件") != std::string::npos);
  SetFileAttributesW(U8ToWide(table).c_str(), FILE_ATTRIBUTE_NORMAL);
  CHECK(ReadFileUtf8(table) == before);
  CHECK(!ExistsUtf8(table + ".tmp"));
  CHECK(!ExistsUtf8(table + ".restore"));
  // (2) P003-F2: the table exists but cannot be read. Another process holds it
  // without share-read (while still allowing the replace), which used to be
  // taken as "never saved": the next commit then overwrote every record with
  // a table holding only the new word. The transaction must abort instead.
  HANDLE lock = CreateFileW(U8ToWide(table).c_str(), GENERIC_READ,
                            FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                            nullptr);
  CHECK(lock != INVALID_HANDLE_VALUE);
  std::string locked_detail;
  CHECK(!autoime::PersonalAdd(engine, "锁词", "suo ci", &already, &locked_detail));
  CHECK(locked_detail.find("无法读取现有个人词库") != std::string::npos);
  int removed = 99;
  CHECK(!autoime::PersonalDelete(engine, "奥司他韦", "", &removed,
                                 &locked_detail));
  CHECK(removed == 0);
  CHECK(locked_detail.find("无法读取现有个人词库") != std::string::npos);
  if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
  CHECK(ReadFileUtf8(table) == before);
  {
    autoime::PersonalLexicon lexicon;
    CHECK(lexicon.Load(user, &error));
    CHECK(lexicon.entries().size() == 1);
    CHECK(lexicon.entries()[0].text == "奥司他韦");
  }
  CHECK(!ExistsUtf8(table + ".tmp"));
  CHECK(!ExistsUtf8(table + ".restore"));
  // The previous record is still recalled after the failed attempts.
  {
    autoime::RecallProbe probe(engine);
    CHECK(probe.Rank("aositawei", L"奥司他韦") > 0);
    CHECK(probe.Rank("suoci", L"锁词") == 0);
  }
  engine.Shutdown();
  RemoveTreeUtf8(user);
}

// P003-F6 / P003-F1: a save whose table was written and deployed but whose
// recall could not be verified must restore the exact previous bytes. The
// read-only case above never reaches that branch (Commit fails first), so the
// verification failure is forced through AUTOIME_PERSONAL_TEST_FAIL_VERIFY,
// and the profile lives under a Chinese directory name, where the restore used
// to widen the path byte by byte and write somewhere else.
void CasePersonalTransactionRestore() {
  if (!RequirePersonalResources("personal_transaction_restore")) return;
  const std::wstring wide_dir =
      U8ToWide(TempDirUtf8()) + L"autoime-fixture-\x6062\x590D-" +
      std::to_wstring(GetCurrentProcessId());
  const std::string user = WideToU8(wide_dir);
  RemoveTreeUtf8(user);
  if (EnsureProfileBase()) CopyTreeUtf8(g_profile_base, user);
  RimeEngine engine;
  engine.SetPaths(ResourcesDirUtf8(), user);
  std::string error;
  if (!engine.EnsureReady(&error)) {
    std::printf("FAIL personal_transaction_restore: engine unavailable: %s\n",
                error.c_str());
    CHECK(false);
    RemoveTreeUtf8(user);
    return;
  }
  bool already = false;
  std::string detail;
  CHECK(autoime::PersonalAdd(engine, "奥司他韦", "ao si ta wei", &already,
                             &detail));
  const std::string table = user + "\\autoime_personal.dict.yaml";
  const std::string before = ReadFileUtf8(table);
  CHECK(!before.empty());
  // The word of the forced failure must not be recalled by the built-in
  // dictionaries, otherwise "not recalled" below would prove nothing.
  const wchar_t* kNewWord = L"\x56de\x831a\x7532";  // 回滚甲
  const char* kNewText = "\xe5\x9b\x9e\xe6\xbb\x9a\xe7\x94\xb2";
  const char* kNewKeys = "huigunjia";
  {
    autoime::RecallProbe probe(engine);
    CHECK(probe.Rank(kNewKeys, kNewWord) == 0);
  }
  SetEnvironmentVariableW(L"AUTOIME_PERSONAL_TEST_FAIL_VERIFY", L"1");
  const bool ok =
      autoime::PersonalAdd(engine, kNewText, "hui gun jia", &already, &detail);
  SetEnvironmentVariableW(L"AUTOIME_PERSONAL_TEST_FAIL_VERIFY", nullptr);
  CHECK(!ok);
  CHECK(!already);
  // The user is told about the rollback, and only that: the restore and the
  // second redeploy themselves succeeded.
  CHECK(detail.find("已回滚到上一版本") != std::string::npos);
  CHECK(detail.find("恢复个人词库失败") == std::string::npos);
  CHECK(detail.find("重新部署失败") == std::string::npos);
  std::printf("PERSONAL rollback detail=%s\n", detail.c_str());
  // Exact bytes restored (P003-F1: under a non-ASCII profile path).
  CHECK(ReadFileUtf8(table) == before);
  CHECK(!ExistsUtf8(table + ".tmp"));
  CHECK(!ExistsUtf8(table + ".restore"));
  // Old record recalled, new record not, in the engine that served the save.
  {
    autoime::RecallProbe probe(engine);
    CHECK(probe.Rank("aositawei", L"奥司他韦") > 0);
    CHECK(probe.Rank("astw", L"奥司他韦") > 0);
    CHECK(probe.Rank(kNewKeys, kNewWord) == 0);
  }
  {
    autoime::PersonalLexicon lexicon;
    CHECK(lexicon.Load(user, &error));
    CHECK(lexicon.entries().size() == 1);
  }
  // The rolled-back record was the very first one (no table existed before
  // the save): the rollback removes it again instead of leaving a table
  // behind, and nothing of it stays recalled.
  engine.Shutdown();
  CHECK(engine.Redeploy(&error));  // a running engine whose table then vanishes
  CHECK(DeleteFileW(U8ToWide(table).c_str()));
  SetEnvironmentVariableW(L"AUTOIME_PERSONAL_TEST_FAIL_VERIFY", L"1");
  const bool first_ok = autoime::PersonalAdd(engine, kNewText, "hui gun jia",
                                             &already, &detail);
  SetEnvironmentVariableW(L"AUTOIME_PERSONAL_TEST_FAIL_VERIFY", nullptr);
  CHECK(!first_ok);
  CHECK(detail.find("已回滚到上一版本") != std::string::npos);
  CHECK(detail.find("恢复个人词库失败") == std::string::npos);
  CHECK(!ExistsUtf8(table));
  {
    // The table that "never existed" has no record: neither the forced one
    // nor the word the earlier steps of this case saved is recalled.
    autoime::RecallProbe probe(engine);
    CHECK(probe.Rank(kNewKeys, kNewWord) == 0);
    CHECK(probe.Rank("aositawei", L"奥司他韦") == 0);
  }
  engine.Shutdown();
  RemoveTreeUtf8(user);
}

void CasePersonalReadingSource() {
  const char* env = std::getenv("AUTOIME_RIME_SHARED_DATA_DIR");
  const std::string shared =
      (env && *env) ? std::string(env)
                    : ExeDir() + "\\..\\..\\..\\installer\\stage\\rime\\data";
  autoime::PinyinReadingSource source;
  std::string error;
  if (!source.Load(shared, &error)) {
    std::printf("FAIL personal_reading_source: %s\n", error.c_str());
    CHECK(false);
    return;
  }
  CHECK(source.sha256_prefix().size() == 16);
  CHECK(source.bytes() > 100000);
  std::vector<std::string> word;
  std::vector<std::vector<std::string>> per_char;
  // 奥司他韦: every character has a reading, so the entry is resolvable.
  CHECK(source.Candidates("奥司他韦", &word, &per_char, &error));
  CHECK(per_char.size() == 4);
  for (const std::vector<std::string>& codes : per_char) CHECK(!codes.empty());
  // 行 lists both xing and hang, 业 lists its readings as well.
  CHECK(source.Candidates("行", &word, &per_char, &error));
  CHECK(per_char.size() == 1);
  CHECK(per_char[0].size() >= 2);
  // Boundaries: ASCII and over-long entries are refused with a reason.
  CHECK(!source.Candidates("auto", &word, &per_char, &error));
  CHECK(!error.empty());
  std::string message;
  CHECK(!autoime::PinyinReadingSource::ValidateText(std::string(20, 'a'),
                                                    &message));
  CHECK(!autoime::PinyinReadingSource::ValidateText("", &message));
  CHECK(autoime::PinyinReadingSource::ValidateText("奥司他韦", &message));
  // Reading normalisation.
  std::string normalized;
  CHECK(autoime::PinyinReadingSource::NormalizeReading("  AO  Si ta  wei ",
                                                       &normalized, &message));
  CHECK(normalized == "ao si ta wei");
  CHECK(autoime::PinyinReadingSource::Keys(normalized) == "aositawei");
  CHECK(!autoime::PinyinReadingSource::NormalizeReading("ao-sita", &normalized,
                                                        &message));
  CHECK(!autoime::PinyinReadingSource::NormalizeReading("b c d", &normalized,
                                                        &message));
  // P003-F9: whole-word readings come from the index built at load. A listed
  // word keeps both recorded readings; an unlisted one has none.
  word.clear();
  // 不了 is listed twice in the shipped table (bu le, bu liao); 长大 is not a
  // whole-word entry at all and resolves per character only.
  CHECK(source.Candidates("不了", &word, &per_char, &error));
  CHECK(word.size() == 2);
  CHECK(std::find(word.begin(), word.end(), "bu le") != word.end());
  CHECK(std::find(word.begin(), word.end(), "bu liao") != word.end());
  word.clear();
  CHECK(source.Candidates("长大", &word, &per_char, &error));
  CHECK(word.empty());
  word.clear();
  CHECK(source.Candidates("奥司他韦", &word, &per_char, &error));
  CHECK(word.empty());
  // A single-character row is a whole-word match too (as before the index).
  word.clear();
  CHECK(source.Candidates("行", &word, &per_char, &error));
  CHECK(word.size() == per_char[0].size());
  for (size_t i = 0; i < word.size() && i < per_char[0].size(); ++i)
    CHECK(word[i] == per_char[0][i]);
  // P003-F11: paste whitespace is trimmed before validation; inner text is kept.
  CHECK(autoime::PinyinReadingSource::TrimText(
            " \t\r\n\xe5\xa5\xa5\xe5\x8f\xb8\xe4\xbb\x96\xe9\x9f\xa6\xc2\xa0\r\n") ==
        "奥司他韦");
  CHECK(autoime::PinyinReadingSource::TrimText("\xe3\x80\x80\x20") == "");
  CHECK(autoime::PinyinReadingSource::TrimText(
            " \xef\xbb\xbf\xe5\xa5\xa5\xe5\x8f\xb8 ") == "奥司");
  CHECK(!autoime::PinyinReadingSource::ValidateText("奥司他韦\r\n", &message));
  CHECK(autoime::PinyinReadingSource::ValidateText(
      autoime::PinyinReadingSource::TrimText("奥司他韦\r\n"), &message));
}

void CasePersonalLexiconFile() {
  char temp[MAX_PATH]{};
  GetTempPathA(MAX_PATH, temp);
  const std::string dir = std::string(temp) +
                          "autoime-fixture-lexicon-" +
                          std::to_string(GetCurrentProcessId());
  CreateDirectoryA(dir.c_str(), nullptr);
  autoime::PersonalLexicon lexicon;
  std::string error;
  CHECK(lexicon.Load(dir, &error));
  CHECK(!lexicon.existed());
  CHECK(lexicon.entries().empty());
  bool already = false;
  CHECK(lexicon.Add("奥司他韦", "AO SI TA WEI", &already, &error));
  CHECK(!already);
  CHECK(lexicon.entries().size() == 1);
  CHECK(lexicon.entries()[0].reading == "ao si ta wei");
  // Idempotent: the same text+reading is not stored twice.
  CHECK(lexicon.Add("奥司他韦", "ao si ta wei", &already, &error));
  CHECK(already);
  CHECK(lexicon.entries().size() == 1);
  // A different reading is a separate record.
  CHECK(lexicon.Add("奥司他韦", "yu si ta wei", &already, &error));
  CHECK(!already);
  CHECK(lexicon.entries().size() == 2);
  // Invalid entries are refused before anything is written.
  CHECK(!lexicon.Add("auto", "ao", &already, &error));
  CHECK(!lexicon.Add("奥司他韦", "ao-sita", &already, &error));
  CHECK(lexicon.Commit(&error));
  const std::string table = dir + "\\autoime_personal.dict.yaml";
  // P003-F8: a replace that fails leaves no .tmp behind. A directory in place
  // of the file makes the replace fail after the temporary file was written.
  CHECK(DeleteFileA(table.c_str()));
  CHECK(CreateDirectoryA(table.c_str(), nullptr));
  CHECK(!lexicon.Commit(&error));
  CHECK(!error.empty());
  CHECK(!FileExistsA((table + ".tmp").c_str()));
  CHECK(RemoveDirectoryA(table.c_str()));
  // Final-review finding (data loss): a table whose YAML front matter is gone
  // must be refused, never "rebuilt" with its rows dropped.
  {
    CHECK(lexicon.Commit(&error));  // two records on disk again
    const std::string body = ReadFileUtf8(table);
    const size_t sep = body.find("...\n");
    CHECK(sep != std::string::npos);
    if (sep != std::string::npos) {
      WriteTextFile(table, body.substr(sep + 4));  // rows without front matter
      autoime::PersonalLexicon damaged;
      CHECK(!damaged.Load(dir, &error));
      CHECK(error.find("缺少 YAML 头") != std::string::npos);
      CHECK(damaged.entries().empty());
      CHECK(ReadFileUtf8(table).find("奥司他韦") != std::string::npos);
      WriteTextFile(table, body);  // restore for the rest of the case
    }
  }
  // P003-F2: an unreadable table is an error, not "never existed". While it
  // is locked the caller must not be told the profile is empty.
  CHECK(lexicon.Commit(&error));  // the two records again, on disk
  autoime::PersonalLexicon locked;
  HANDLE lock = CreateFileA(table.c_str(), GENERIC_READ, FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, 0, nullptr);
  CHECK(lock != INVALID_HANDLE_VALUE);
  CHECK(!locked.Load(dir, &error));
  CHECK(error.find("无法读取现有个人词库") != std::string::npos);
  CHECK(!locked.existed());
  CHECK(locked.entries().empty());
  if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
  // Re-load from disk and remove one record only.
  autoime::PersonalLexicon reloaded;
  CHECK(reloaded.Load(dir, &error));
  CHECK(reloaded.existed());
  CHECK(reloaded.entries().size() == 2);
  bool removed = false;
  CHECK(reloaded.Remove("奥司他韦", "yu si ta wei", &removed, &error));
  CHECK(removed);
  CHECK(reloaded.Commit(&error));
  std::string serialized = reloaded.Serialize();
  CHECK(serialized.find("yu si ta wei") == std::string::npos);
  CHECK(serialized.find("ao si ta wei") != std::string::npos);
  // Removing the last record re-emits the inert placeholder row.
  CHECK(reloaded.Remove("奥司他韦", "", &removed, &error));
  CHECK(removed);
  CHECK(reloaded.entries().empty());
  serialized = reloaded.Serialize();
  CHECK(serialized.find("AutoIME\tz z z") != std::string::npos);
  RemoveTree(dir);
}

// The production transaction: write, redeploy, verify the three spellings,
// then remove the record and confirm it is gone.
void CasePersonalTransactionEngine() {
  if (!RequirePersonalResources("personal_transaction_engine")) return;
  const std::string user = CloneCompiledProfile("personal");
  RimeEngine engine;
  engine.SetPaths(ResourcesDirUtf8(), user);
  std::string error;
  if (!engine.EnsureReady(&error)) {
    std::printf("FAIL personal_transaction_engine: engine unavailable: %s\n",
                error.c_str());
    CHECK(false);
    RemoveTreeUtf8(user);
    return;
  }
  bool already = false;
  std::string detail;
  // P003-F10: an unnormalised reading (as typed on the command line with
  // --code) is stored normalised and verified with the normalised keys.
  CHECK(autoime::PersonalAdd(engine, "奥司他韦", "AO SI TA WEI", &already,
                             &detail));
  CHECK(!already);
  CHECK(detail.find("aositawei") != std::string::npos);
  CHECK(detail.find("AOSITAWEI") == std::string::npos);
  // All three spellings recall the stored record (V-03).
  const char* const spellings[] = {"aositawei", "astw", "asitw"};
  {
    autoime::RecallProbe probe(engine);
    CHECK(probe.ok());
    for (const char* keys : spellings) {
      const int rank = probe.Rank(keys, L"奥司他韦");
      std::printf("PERSONAL spelling=%s rank=%d\n", keys, rank);
      CHECK(rank > 0);
    }
    // What the pre-fix verification replayed: Shift held on every letter.
    std::printf("PERSONAL f10 shifted_rank=%d\n",
                probe.Rank("AOSITAWEI", L"奥司他韦"));
    // The record is one row with the standard syllables (V-03).
    autoime::PersonalLexicon lexicon;
    CHECK(lexicon.Load(user, &error));
    CHECK(lexicon.entries().size() == 1);
    CHECK(lexicon.entries()[0].text == "奥司他韦");
    CHECK(lexicon.entries()[0].reading == "ao si ta wei");
  }
  // Idempotent save (V-05); the whitespace a paste adds is not part of the word
  // (P003-F11), so this is the same record.
  CHECK(autoime::PersonalAdd(engine, "\r\n奥司他韦 \t", "ao si ta wei", &already,
                             &detail));
  CHECK(already);
  // P003-F7: two records where one word is a prefix of the other. Deleting
  // one must leave the other untouched.
  {
    // A probe session does not survive a redeploy: make a new one per step.
    bool builtin_aosi = false;
    {
      autoime::RecallProbe probe(engine);
      builtin_aosi = probe.Rank("aosi", L"奥司") > 0;
    }
    CHECK(autoime::PersonalAdd(engine, "奥司", "ao si", &already, &detail));
    CHECK(!already);
    {
      autoime::RecallProbe probe(engine);
      CHECK(probe.Rank("aosi", L"奥司") > 0);
    }
    int removed = 0;
    CHECK(autoime::PersonalDelete(engine, "奥司", "", &removed, &detail));
    CHECK(removed == 1);
    {
      autoime::RecallProbe probe(engine);
      // The deleted record is gone from the table and (unless the built-in
      // dictionaries list it) from the candidates.
      CHECK((probe.Rank("aosi", L"奥司") > 0) == builtin_aosi);
      // The longer word survived all three spellings.
      for (const char* keys : spellings) CHECK(probe.Rank(keys, L"奥司他韦") > 0);
    }
    autoime::PersonalLexicon lexicon;
    CHECK(lexicon.Load(user, &error));
    CHECK(lexicon.entries().size() == 1);
    CHECK(lexicon.entries()[0].text == "奥司他韦");
  }
  // Delete removes only the named record.
  int removed = 0;
  CHECK(autoime::PersonalDelete(engine, "奥司他韦", "", &removed, &detail));
  CHECK(removed == 1);
  {
    autoime::RecallProbe probe(engine);
    for (const char* keys : spellings) CHECK(probe.Rank(keys, L"奥司他韦") == 0);
  }
  engine.Shutdown();
  RemoveTreeUtf8(user);
}

// P003-F3 (part 1) / P003-F12 / P003-F11: the headless command line with no
// owner. The tool owns the profile and writes it itself; a list never starts
// librime; an unreadable table is an error, never an empty list; without a UI
// thread the open-window request is answered "not done".
void CasePersonalHeadlessLocal() {
  if (!RequirePersonalResources("personal_headless_local")) return;
  if (!ExistsUtf8(EngineExePathUtf8())) {
    std::printf("FAIL personal_headless_local: %s missing (run build.cmd)\n",
                EngineExePathUtf8().c_str());
    CHECK(false);
    return;
  }
  const std::string user = CloneCompiledProfile("headless-local");
  const std::string table = user + "\\autoime_personal.dict.yaml";
  auto run = [&](std::vector<std::string> args) {
    const std::vector<std::string> common = {
        "--user-data-dir", user, "--resources-dir", ResourcesDirUtf8()};
    args.insert(args.begin(), common.begin(), common.end());
    int code = -1;
    const ULONGLONG started = GetTickCount64();
    const std::string out = RunEngineExe(args, &code);
    std::printf("PERSONAL headless op=%s exit=%d ms=%llu json=%s\n",
                args[4].c_str(), code,
                static_cast<unsigned long long>(GetTickCount64() - started),
                LastJson(out).c_str());
    return std::pair<int, std::string>(code, LastJson(out));
  };
  // No UI thread in this process: the request cannot be served and the
  // answer must say so (P003-F12).
  CHECK(!autoime::RequestUi(autoime::UiKind::kQuickAdd));

  // The tool is the single writer. The word arrives the way a paste can
  // deliver it (P003-F11).
  {
    const auto r = run({"--personal-add", "\r\n奥司他韦 \t"});
    CHECK(r.first == 0);
    CHECK(Has(r.second, "\"ok\":true"));
    CHECK(Has(r.second, "\"via\":\"local\""));
    CHECK(Has(r.second, "\"reading\":\"ao si ta wei\""));
    CHECK(Has(r.second, "\"text\":\"奥司他韦\""));
    autoime::PersonalLexicon lexicon;
    std::string error;
    CHECK(lexicon.Load(user, &error));
    CHECK(lexicon.entries().size() == 1);
    CHECK(lexicon.entries()[0].text == "奥司他韦");
    CHECK(!ExistsUtf8(table + ".tmp"));
    CHECK(!ExistsUtf8(table + ".restore"));
  }
  {
    const auto r = run({"--personal-list"});
    CHECK(r.first == 0);
    CHECK(Has(r.second, "\"count\":1"));
    CHECK(Has(r.second, "\"via\":\"local\""));
  }
  // An unreadable table is reported as an error, never as an empty list
  // (P003-F12). While the table is locked the tool must not say "no records".
  {
    HANDLE lock = CreateFileW(U8ToWide(table).c_str(), GENERIC_READ,
                              FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                              nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    const auto r = run({"--personal-list"});
    CHECK(r.first != 0);
    CHECK(Has(r.second, "\"ok\":false"));
    CHECK(Has(r.second, "无法读取"));
    const auto w = run({"--personal-add", "新词"});
    CHECK(w.first != 0);
    CHECK(Has(w.second, "\"ok\":false"));
    CHECK(Has(w.second, "无法读取现有个人词库"));
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    autoime::PersonalLexicon lexicon;
    std::string error;
    CHECK(lexicon.Load(user, &error));
    CHECK(lexicon.entries().size() == 1);  // nothing was overwritten
  }

  // `--batch` (P003-F5): several operations, one process, one profile. The
  // engine starts lazily, so a save given with --code as the very first
  // operation runs before librime was ever started in that process: the
  // transaction must then still address the profile on the command line (it
  // used to fall back to a relative path, i.e. the working directory).
  {
    const std::string batch_profile = CloneCompiledProfile("headless-batch");
    std::string batch_error;
    const std::string batch_file = batch_profile + ".batch.txt";
    const char* kTab = "\t";
    const std::string lines = std::string("--personal-list\n") +
        "--personal-add" + kTab + "奥司他韦" + kTab + "--code" + kTab + "ao si ta wei\n" +
        "--personal-add" + kTab + "奥司他韦" + kTab + "--code" + kTab + "ao si ta wei\n" +
        "--personal-recall" + kTab + "奥司他韦\n" +
        "--personal-delete" + kTab + "奥司他韦" + kTab + "--code" + kTab + "ao si ta wei\n" +
        "--personal-recall" + kTab + "奥司他韦\n";
    FILE* f = std::fopen(batch_file.c_str(), "wb");
    CHECK(f != nullptr);
    if (f) {
      std::fwrite(lines.data(), 1, lines.size(), f);
      std::fclose(f);
    }
    int code = -1;
    const std::string out = RunEngineExe(
        {"--batch", batch_file, "--user-data-dir", batch_profile,
         "--resources-dir", ResourcesDirUtf8()},
        &code);
    const std::vector<std::string> json = JsonLines(out);
    for (const std::string& line : json)
      std::printf("PERSONAL batch json=%s\n", line.c_str());
    DeleteFileW(U8ToWide(batch_file).c_str());
    CHECK(code == 0);  // every operation succeeded
    CHECK(json.size() == 6);
    if (json.size() == 6) {
      CHECK(Has(json[0], "\"count\":0"));
      CHECK(Has(json[1], "\"ok\":true"));
      CHECK(Has(json[1], "\"already\":false"));
      CHECK(Has(json[1], "\"via\":\"local\""));
      CHECK(Has(json[2], "\"already\":true"));
      CHECK(Has(json[3], "\"full\":1"));
      CHECK(Has(json[3], "\"abbrev\":1"));
      CHECK(Has(json[3], "\"mixed\":1"));
      CHECK(Has(json[3], "\"keys\":{\"full\":\"aositawei\",\"abbrev\":\"astw\",\"mixed\":\"asitw\"}"));
      CHECK(Has(json[4], "\"removed\":1"));
      CHECK(Has(json[5], "\"full\":0"));
      CHECK(Has(json[5], "\"abbrev\":0"));
      CHECK(Has(json[5], "\"mixed\":0"));
    }
    // The record went to the profile, never to a relative path.
    {
      wchar_t cwd[MAX_PATH]{};
      GetCurrentDirectoryW(MAX_PATH, cwd);
      CHECK(!ExistsUtf8(WideToU8(cwd) + "\\autoime_personal.dict.yaml"));
      CHECK(!ExistsUtf8(ExeDir() + "\\autoime_personal.dict.yaml"));
      autoime::PersonalLexicon lexicon;
      CHECK(lexicon.Load(batch_profile, &batch_error));
      CHECK(lexicon.entries().empty());
    }
    RemoveTreeUtf8(batch_profile);
  }
  RemoveTreeUtf8(user);
}

// P003-F3 (part 2): an owner serves the very profile the command line is
// aimed at. Every write is forwarded to it over IPC (one writer, no lost
// records), the owner's live tables follow, and once the owner is gone the
// tool owns the profile again.
void CasePersonalHeadlessOwner() {
  if (!RequirePersonalResources("personal_headless_owner")) return;
  if (!ExistsUtf8(EngineExePathUtf8())) {
    std::printf("FAIL personal_headless_owner: %s missing (run build.cmd)\n",
                EngineExePathUtf8().c_str());
    CHECK(false);
    return;
  }
  const std::string user = CloneCompiledProfile("headless-owner");
  const std::string table = user + "\\autoime_personal.dict.yaml";
  auto run = [&](std::vector<std::string> args) {
    const std::vector<std::string> common = {
        "--user-data-dir", user, "--resources-dir", ResourcesDirUtf8()};
    args.insert(args.begin(), common.begin(), common.end());
    int code = -1;
    const ULONGLONG started = GetTickCount64();
    const std::string out = RunEngineExe(args, &code);
    std::printf("PERSONAL headless op=%s exit=%d ms=%llu json=%s\n",
                args[4].c_str(), code,
                static_cast<unsigned long long>(GetTickCount64() - started),
                LastJson(out).c_str());
    return std::pair<int, std::string>(code, LastJson(out));
  };
  RimeEngine owner;
  owner.SetModuleDir(ExeDir());
  owner.SetRemote(true);
  owner.SetPaths(ResourcesDirUtf8(), user);
  std::string error;
  if (!owner.EnsureReady(&error)) {
    std::printf("FAIL personal_headless_owner: owner unavailable: %s\n",
                error.c_str());
    CHECK(false);
    owner.ShutdownOwner(&error);
    RemoveTreeUtf8(user);
    return;
  }
  std::string instance;
  CHECK(autoime::ProfileInstanceForUserDir(user, &instance, nullptr));
  // The IPC contract the forwarded calls use (P003-F12): a table the owner
  // cannot read is an error, not an empty list.
  {
    autoime::EngineClient client;
    std::wstring pipe;
    CHECK(autoime::UserPipeName(instance, &pipe, &error));
    CHECK(client.Connect(&error, 5000, pipe));
    CHECK(client.Hello(&error));
    std::vector<autoime::EngineClient::PersonalRecord> records;
    CHECK(client.PersonalList(&records, &error));
    CHECK(records.empty());
    // Pre-seed one record through the owner itself (kPersonalAdd).
    bool already = false;
    std::string detail;
    CHECK(client.PersonalAdd("奥司他韦", "ao si ta wei", &already, &detail, &error));
    CHECK(!already);
    CHECK(client.PersonalList(&records, &error));
    CHECK(records.size() == 1);
    HANDLE lock = CreateFileW(U8ToWide(table).c_str(), GENERIC_READ,
                              FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                              nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    error.clear();
    records.clear();
    CHECK(!client.PersonalList(&records, &error));
    CHECK(error.find("无法读取") != std::string::npos);
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
  }
  {
    // Reading resolution runs on the owner as well (it needs a session).
    const auto reading = run({"--reading", "长大"});
    CHECK(reading.first == 0);
    CHECK(Has(reading.second, "\"via\":\"owner\""));
    CHECK(Has(reading.second, "\"needs_confirmation\":true"));
    const auto add = run({"--personal-add", "新词"});
    CHECK(add.first == 0);
    CHECK(Has(add.second, "\"ok\":true"));
    CHECK(Has(add.second, "\"via\":\"owner\""));
    const auto again = run({"--personal-add", "新词"});
    CHECK(again.first == 0);
    CHECK(Has(again.second, "\"via\":\"owner\""));
    CHECK(Has(again.second, "\"already\":true"));
    const auto remove = run({"--personal-delete", "奥司他韦"});
    CHECK(remove.first == 0);
    CHECK(Has(remove.second, "\"via\":\"owner\""));
    CHECK(Has(remove.second, "\"removed\":1"));
    const auto list = run({"--personal-list"});
    CHECK(list.first == 0);
    CHECK(Has(list.second, "\"count\":1"));
    CHECK(Has(list.second, "\"text\":\"新词\""));
  }
  // The owner's engine applied every forwarded write: its live tables recall
  // the forwarded record and no longer recall the deleted one.
  {
    const uintptr_t session = owner.CreateSession();
    CHECK(session != 0);
    auto first_page_has = [&](const wchar_t* keys, const wchar_t* word) {
      owner.ClearComposition(session);
      for (const wchar_t* p = keys; *p; ++p)
        owner.ProcessKey(session, static_cast<int>(*p), 0);
      RimeEngine::Snapshot snapshot;
      const bool ok = owner.GetContext(session, &snapshot);
      bool found = false;
      for (const std::wstring& candidate : snapshot.candidates)
        found = found || candidate == word;
      owner.ClearComposition(session);
      return ok && found;
    };
    CHECK(first_page_has(L"xinci", L"新词"));
    CHECK(!first_page_has(L"aositawei", L"奥司他韦"));
    owner.DestroySession(session);
  }

  // The owner is gone: nobody holds the profile any more and the tool owns it
  // again (a session-owning operation now runs in this process, not forwarded).
  owner.ShutdownOwner(&error);
  owner.Shutdown();
  CHECK(WaitProfileReleased(user, 15000));
  {
    const auto reading = run({"--reading", "奥司他韦"});
    CHECK(reading.first == 0);
    CHECK(Has(reading.second, "\"via\":\"local\""));
    CHECK(Has(reading.second, "\"reading\":\"ao si ta wei\""));
    const auto list = run({"--personal-list"});
    CHECK(list.first == 0);
    CHECK(Has(list.second, "\"count\":1"));
    autoime::PersonalLexicon lexicon;
    CHECK(lexicon.Load(user, &error));
    CHECK(lexicon.entries().size() == 1);
    CHECK(lexicon.entries()[0].text == "新词");
  }
  RemoveTreeUtf8(user);
}

// The first character after a dictionary rebuild must be processed on the
// existing connection, with no stale candidate or cross-host mode change.
void CasePersonalLiveRecovery() {
  if (!RequirePersonalResources("personal_live_recovery")) return;
  const std::string user = CloneCompiledProfile("personal-live-recovery");
  RimeEngine owner;
  owner.SetModuleDir(ExeDir());
  owner.SetRemote(true);
  owner.SetPaths(ResourcesDirUtf8(), user);
  std::string error;
  if (!owner.EnsureReady(&error)) {
    std::printf("FAIL personal_live_recovery: owner unavailable: %s\n", error.c_str());
    CHECK(false);
    owner.ShutdownOwner(&error);
    RemoveTreeUtf8(user);
    return;
  }
  {
    std::string instance;
    std::wstring pipe;
    autoime::EngineClient client;
    CHECK(autoime::ProfileInstanceForUserDir(user, &instance, &error));
    CHECK(autoime::UserPipeName(instance, &pipe, &error));
    CHECK(client.Connect(&error, 5000, pipe) && client.Hello(&error));
    // Keep two hosts connected while the owner rebuilds the live dictionary.
    autoime::EngineClient second;
    CHECK(second.Connect(&error, 5000, pipe));
    CHECK(second.Hello(&error));
    uint64_t chinese = 0, english = 0;
    CHECK(client.CreateSession(&chinese, &error));
    CHECK(second.CreateSession(&english, &error));
    bool applied = false;
    CHECK(second.SetOption(english, "ascii_mode", true, &applied, &error) && applied);
    bool consumed = false;
    CHECK(client.Key(chinese, 'n', 0, &consumed, &error) && consumed);
    autoime::RemoteSnapshot snapshot;
    CHECK(client.Context(chinese, &snapshot, &error) && !snapshot.candidates.empty());
    bool already = false;
    std::string detail;
    CHECK(second.PersonalAdd("奥司他韦", "ao si ta wei", &already, &detail, &error));
    CHECK(!already);
    bool selected = true;
    CHECK(client.Select(chinese, 0, &selected, &error) && !selected);
    CHECK(client.Context(chinese, &snapshot, &error) && snapshot.candidates.empty());
    for (const char* spelling : {"aositawei", "astw", "asitw"}) {
      for (const char* key = spelling; *key; ++key)
        CHECK(client.Key(chinese, *key, 0, &consumed, &error) && consumed);
      CHECK(client.Context(chinese, &snapshot, &error));
      const auto candidate = std::find(snapshot.candidates.begin(), snapshot.candidates.end(), L"奥司他韦");
      CHECK(candidate != snapshot.candidates.end());
      if (candidate != snapshot.candidates.end()) {
        CHECK(client.Select(chinese, static_cast<int>(candidate - snapshot.candidates.begin()), &selected, &error) && selected);
        std::string commit;
        bool committed = false;
        CHECK(client.Commit(chinese, &commit, &committed, &error) && committed && commit == "奥司他韦");
      }
      CHECK(client.Clear(chinese, &error));
    }
    bool ascii = false, disabled = true;
    CHECK(second.Status(english, &ascii, &disabled, &error) && ascii && !disabled);
    CHECK(client.Status(chinese, &ascii, &disabled, &error) && !ascii && !disabled);
    CHECK(client.Key(chinese, 'n', 0, &consumed, &error) && consumed);
    CHECK(second.PersonalAdd("奥司他韦", "ao si ta wei", &already, &detail, &error) && already);
    CHECK(client.Context(chinese, &snapshot, &error) && !snapshot.candidates.empty());
    CHECK(second.DestroySession(english, &error));
    CHECK(client.DestroySession(chinese, &error));
  }
  owner.ShutdownOwner(&error);
  owner.Shutdown();
  CHECK(WaitProfileReleased(user, 5000));
  RemoveTreeUtf8(user);
}

// ---- PLAN-004 review F2/F3/F7/F10: settings through the owner's pipe -------

// An environment override for one case; restores the previous value.
class EnvOverride {
 public:
  EnvOverride(const char* name, const std::string& value) : name_(name) {
    wchar_t buffer[32768]{};
    const DWORD n =
        GetEnvironmentVariableW(U8ToWide(name).c_str(), buffer, 32768);
    had_ = n > 0 && n < 32768;
    if (had_) previous_ = WideToU8(std::wstring(buffer, n));
    Set(value);
  }
  ~EnvOverride() {
    _putenv_s(name_.c_str(), had_ ? previous_.c_str() : "");
  }
  void Set(const std::string& value) {
    _putenv_s(name_.c_str(), value.c_str());
  }

 private:
  std::string name_;
  std::string previous_;
  bool had_ = false;
};

// Integer that follows `needle` in a JSON line (-1 when absent).
long long JsonInt(const std::string& json, const char* needle) {
  const size_t at = json.find(needle);
  if (at == std::string::npos) return -1;
  return std::atoll(json.c_str() + at + std::strlen(needle));
}

// Waits until the clock is 20 ms past the file's timestamp, so a file written
// afterwards cannot land on the same coarse timestamp tick (the owner and the
// TSF cache key their re-read on that stamp).
void WaitForLaterStamp(const std::string& path) {
  const ULONGLONG deadline = GetTickCount64() + 3000;
  while (GetTickCount64() < deadline) {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const uint64_t now_stamp =
        (static_cast<uint64_t>(now.dwHighDateTime) << 32) |
        now.dwLowDateTime;
    if (now_stamp > autoime::FileStamp(path) + 200000ULL) return;
    Sleep(20);
  }
}

// Two windows (two sessions on one owner), one of them mid-composition, plus
// the owner's settings pipe: a save through kSettingsSet, an out-of-band write
// of the file, the command line through the serving owner, and what the option
// calls really answer.
void CaseEnglishOwnerCandidates() {
  const std::string resources = ResourcesDirUtf8();
  CHECK(ExistsUtf8(resources + "\\" + autoime::kEnglishWordList));
  const std::string user = CloneCompiledProfile("english-owner");
  const std::string phrases = user + "\\" + autoime::kEnglishPhraseFile;
  WriteTextFile(phrases, "lmk\tlet me know\nlmk\tleave me keys\nnh\tnever hesitate\n");
  EnvOverride settings_env("AUTOIME_SETTINGS_FILE", user + "\\settings.ini");
  EnvOverride log_env("AUTOIME_HOST_LOG", user + "\\host.log");
  RimeEngine owner;
  owner.SetRemote(true);
  owner.SetModuleDir(ExeDir());
  owner.SetPaths(resources, user);
  std::string error;
  const bool ready = owner.EnsureReady(&error);
  CHECK(ready);
  if (ready) {
    std::vector<std::wstring> english;
    bool more = false;
    CHECK(owner.EnglishCandidates("enviro", 0, &english, &more) && !english.empty() &&
          english.front() == L"environment");
    CHECK(owner.EnglishCandidates("lmk", 0, &english, &more) && !more &&
          (english == std::vector<std::wstring>{L"let me know", L"leave me keys"}));
    const uintptr_t session = owner.CreateSession();
    CHECK(session != 0);
    CHECK(owner.ProcessKey(session, 'n', 0));
    CHECK(owner.ProcessKey(session, 'h', 0));
    RimeEngine::Snapshot chinese;
    CHECK(owner.GetContext(session, &chinese));
    CHECK(std::find(chinese.candidates.begin(), chinese.candidates.end(), L"你好") !=
          chinese.candidates.end());
    CHECK(std::find(chinese.candidates.begin(), chinese.candidates.end(), L"never hesitate") ==
          chinese.candidates.end());
    owner.DestroySession(session);
  }
  owner.ShutdownOwner(&error);
  RemoveTreeUtf8(user);
}

void CaseProgrammingVocabularyOwnerPipe() {
  if (!RequirePersonalResources("programming_vocabulary_owner_pipe")) return;
  if (!ExistsUtf8(EngineExePathUtf8())) {
    std::printf("FAIL programming_vocabulary_owner_pipe: %s missing\n",
                EngineExePathUtf8().c_str());
    CHECK(false);
    return;
  }
  const std::string user = CloneCompiledProfile("programming-vocabulary");
  const std::string settings_path = user + "\\settings.ini";
  const std::string phrases_path =
      user + "\\" + autoime::kEnglishPhraseFile;
  const std::string vocabulary_path =
      user + "\\" + autoime::kProgrammingVocabularyFile;
  WriteTextFile(phrases_path, "auto\tmanual-auto\n");
  auto write_settings = [&](bool english, bool learning, uint32_t generation) {
    WriteTextFile(settings_path,
                  "version=1\ntraditional=0\nfull_width=0\nascii_punct=0\n"
                  "programmer_mode=1\nenglish_candidates=" +
                      std::to_string(english ? 1 : 0) +
                      "\nprogramming_vocabulary_learning=" +
                      std::to_string(learning ? 1 : 0) + "\ngeneration=" +
                      std::to_string(generation) + "\n");
  };
  write_settings(false, false, 3);
  EnvOverride settings_env("AUTOIME_SETTINGS_FILE", settings_path);
  EnvOverride log_env("AUTOIME_HOST_LOG", user + "\\host.log");
  autoime::EngineClient client;
  std::string error;
  std::unique_ptr<RimeEngine> owner;
  auto connect = [&] {
    std::string instance;
    std::wstring pipe;
    CHECK(autoime::ProfileInstanceForUserDir(user, &instance, &error));
    CHECK(autoime::UserPipeName(instance, &pipe, &error));
    client.Close();
    CHECK(client.Connect(&error, 5000, pipe));
    CHECK(client.Hello(&error));
  };
  auto start_owner = [&] {
    owner = std::make_unique<RimeEngine>();
    owner->SetModuleDir(ExeDir());
    owner->SetRemote(true);
    owner->SetPaths(ResourcesDirUtf8(), user);
    std::string start_error;
    const bool ok = owner->EnsureReady(&start_error);
    if (!ok)
      std::printf("FAIL programming_vocabulary_owner_pipe: owner unavailable: %s\n",
                  start_error.c_str());
    CHECK(ok);
    if (!ok) return false;
    connect();
    return true;
  };
  auto stop_owner = [&] {
    client.Close();
    if (owner) {
      std::string stop_error;
      owner->ShutdownOwner(&stop_error);
      owner->Shutdown();
      owner.reset();
    }
    CHECK(WaitProfileReleased(user, 15000));
  };
  auto has = [](const std::vector<std::wstring>& words, const wchar_t* text) {
    return std::find(words.begin(), words.end(), std::wstring(text)) !=
           words.end();
  };

  if (!start_owner()) {
    stop_owner();
    RemoveTreeUtf8(user);
    return;
  }
  autoime::EngineClient::SettingsSnapshot settings;
  CHECK(client.SettingsGet(&settings, &error));
  CHECK(!settings.programming_vocabulary_learning);
  autoime::VocabularyQueryResult query;
  CHECK(client.VocabularyQuery("auto", 0, &query, &error));
  CHECK(query.ok && !query.enabled && query.items.empty());
  autoime::VocabularyObservation observation;
  CHECK(client.VocabularyObserve("auto-lang", 10, &observation, &error));
  CHECK(!observation.ok);  // disabled: no observation enters the store
  CHECK(!ExistsUtf8(vocabulary_path));

  settings.programming_vocabulary_learning = true;
  std::string detail;
  uint32_t generation = 0, pending = 99;
  CHECK(client.SettingsSet(settings, &detail, &generation, &error, &pending));
  CHECK(client.SettingsGet(&settings, &error) &&
        settings.programming_vocabulary_learning);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.ok &&
        query.enabled && query.total == 0 && query.items.empty());
  // Learning alone stores words but does not show them in the English window.
  std::vector<std::wstring> english;
  bool more = false;
  uint64_t revision = 0;
  CHECK(client.EnglishCandidates("auto", 0, &english, &more, &error,
                                 &revision));
  CHECK(has(english, L"manual-auto") && !has(english, L"auto-lang") &&
        !has(english, L"auto-os"));

  CHECK(client.VocabularyObserve("auto-lang", 11, &observation, &error));
  CHECK(observation.ok && observation.accepted && observation.pending &&
        !observation.persisted && observation.typed == 1);
  CHECK(!ExistsUtf8(vocabulary_path));
  auto observation_again = observation;
  CHECK(client.VocabularyObserve("auto-lang", 11, &observation_again, &error));
  CHECK(observation_again.ok && observation_again.duplicate &&
        observation_again.typed == 1);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.total == 0);
  CHECK(client.VocabularyObserve("auto-lang", 12, &observation, &error));
  CHECK(observation.ok && observation.accepted && observation.persisted &&
        observation.typed == 2 && observation.selected == 0);
  CHECK(ExistsUtf8(vocabulary_path));
  CHECK(ReadFileUtf8(vocabulary_path).find("auto-lang\t2\t0\n") !=
        std::string::npos);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.total == 1 &&
        query.items.front().text == "auto-lang");

  // A first sight is memory-only and vanishes with the owner process.
  CHECK(client.VocabularyObserve("auto-os", 20, &observation, &error));
  CHECK(observation.ok && observation.pending);
  stop_owner();
  write_settings(true, true, generation);
  if (!start_owner()) {
    stop_owner();
    RemoveTreeUtf8(user);
    return;
  }

  CHECK(client.VocabularyQuery("auto", 0, &query, &error));
  CHECK(query.ok && query.enabled && query.total == 1 &&
        query.items.front().text == "auto-lang" &&
        query.items.front().typed == 2);
  CHECK(client.VocabularyObserve("auto-os", 21, &observation, &error));
  CHECK(observation.ok && observation.pending && observation.typed == 1);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.total == 1);
  CHECK(client.VocabularyObserve("auto-os", 22, &observation, &error));
  CHECK(observation.ok && observation.persisted && observation.typed == 2);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.total == 2 &&
        query.items.front().text == "auto-lang" &&
        query.items.back().text == "auto-os");

  // Leaving the learning switch alone, turning English off removes only the
  // window's automatic words; PLAN-030's independent query still works.
  settings.programming_vocabulary_learning = false;
  CHECK(client.SettingsSet(settings, &detail, &generation, &error));
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.ok &&
        !query.enabled && query.items.empty());
  CHECK(client.EnglishCandidates("auto", 0, &english, &more, &error,
                                 &revision));
  CHECK(!has(english, L"auto-lang") && !has(english, L"auto-os"));
  CHECK(client.VocabularyObserve("auto-extra", 30, &observation, &error));
  CHECK(!observation.ok);
  settings.programming_vocabulary_learning = true;
  CHECK(client.SettingsSet(settings, &detail, &generation, &error));
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.enabled &&
        query.total == 2);
  // Manual full shortcodes remain first; automatic words follow and precede
  // the bundled word list, with their own output spelling.
  english.clear();
  std::vector<uint8_t> sources;
  CHECK(client.EnglishCandidates("auto", 0, &english, &more, &error, &revision));
  CHECK(!revision && !has(english, L"auto-lang") && !has(english, L"auto-os") &&
        has(english, L"manual-auto"));
  CHECK(client.EnglishCandidates("auto", 0, &english, &more, &error,
                                 &revision, &sources));
  CHECK(english.size() >= 3 && english[0] == L"manual-auto" &&
        english[1] == L"auto-lang" && english[2] == L"auto-os");
  CHECK(sources.size() == english.size() && sources[0] == 0 &&
        sources[1] == 1 && sources[2] == 1);
  const std::string valid_settings = ReadFileUtf8(settings_path);
  WriteTextFile(settings_path, "version=99\n");
  for (int attempt = 0; attempt != 2; ++attempt) {
    uint64_t unavailable = 0;
    CHECK(client.EnglishCandidates("auto", 0, &english, &more, &error,
                                   &unavailable, &sources) && !unavailable &&
          !has(english, L"auto-lang") && !has(english, L"auto-os"));
  }
  WriteTextFile(settings_path, valid_settings);
  uint64_t page_revision = 0;
  english.clear();
  sources.clear();
  CHECK(client.EnglishCandidates("auto-", 0, &english, &more, &error,
                                 &page_revision, &sources));
  CHECK(english.size() == 2 && english[0] == L"auto-lang" &&
        english[1] == L"auto-os" && !has(english, L"AutoUI"));
  CHECK(sources.size() == 2 && sources[0] == 1 && sources[1] == 1);
  CHECK(page_revision != 0 && revision != 0);

  // The page owns a revision. One successful confirmation counts once; its
  // duplicate id remains idempotent while a differently-bound stale page does
  // not increment and a confirmation never becomes a handwritten observation.
  autoime::VocabularyConfirmation confirmation;
  CHECK(client.VocabularyQuery("auto", 0, &query, &error));
  CHECK(query.revision == page_revision);
  CHECK(client.VocabularyConfirm("auto-lang", "auto", page_revision, 4001,
                                 &confirmation, &error));
  CHECK(confirmation.ok && confirmation.counted &&
        confirmation.selected == 1 && confirmation.typed == 2);
  const uint64_t confirmed_revision = confirmation.revision;
  CHECK(confirmed_revision != page_revision);
  auto duplicate_confirmation = confirmation;
  CHECK(client.VocabularyConfirm("auto-lang", "auto", page_revision, 4001,
                                 &duplicate_confirmation, &error));
  CHECK(duplicate_confirmation.ok && duplicate_confirmation.duplicate &&
        !duplicate_confirmation.counted &&
        duplicate_confirmation.selected == 1);
  auto stale_confirmation = confirmation;
  CHECK(client.VocabularyConfirm("auto-lang", "auto", page_revision, 4002,
                                 &stale_confirmation, &error));
  CHECK(!stale_confirmation.ok && stale_confirmation.stale &&
        !stale_confirmation.counted);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) &&
        query.revision == confirmed_revision && query.total == 2 &&
        query.items.front().text == "auto-lang" &&
        query.items.front().selected == 1);

  // Forget removes the stored identity but not the same-spelled manual phrase;
  // two new handwritten hits are required before the automatic row returns.
  bool removed = false;
  uint64_t changed_revision = 0;
  CHECK(client.VocabularyForget("auto-lang", &removed, &changed_revision,
                                &detail, &error) && removed);
  CHECK(changed_revision > confirmed_revision);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.total == 1 &&
        query.items.front().text == "auto-os");
  english.clear();
  CHECK(client.EnglishCandidates("auto", 0, &english, &more, &error) &&
        english.size() >= 2 && english[0] == L"manual-auto" &&
        !has(english, L"auto-lang"));
  CHECK(client.VocabularyObserve("auto-lang", 40, &observation, &error));
  CHECK(observation.ok && observation.pending);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.total == 1);
  CHECK(client.VocabularyObserve("auto-lang", 41, &observation, &error));
  CHECK(observation.ok && observation.persisted && observation.typed == 2 &&
        observation.selected == 0);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) && query.total == 2);

  uint64_t cleared_revision = 0;
  CHECK(client.VocabularyClear(&cleared_revision, &detail, &error));
  CHECK(cleared_revision != 0);
  CHECK(client.VocabularyQuery("auto", 0, &query, &error) &&
        query.enabled && query.total == 0 && query.items.empty());
  std::vector<autoime::ProgrammingVocabularyWord> rows;
  CHECK(client.VocabularyList(&rows, &changed_revision, &detail, &error));
  CHECK(rows.empty());
  CHECK(ReadFileUtf8(phrases_path) == "auto\tmanual-auto\n");
  CHECK(ReadFileUtf8(vocabulary_path) == "version=1\n");

  // PLAN-029 AC-05 frozen budgets: measure the real owner IPC paths on this
  // Debug incremental build. Timings include client framing and owner store
  // work (query/observe/confirm as applicable), not process startup.
  auto percentile_ms = [](std::vector<double> samples, double percentile) {
    std::sort(samples.begin(), samples.end());
    if (samples.empty()) return 0.0;
    size_t index = static_cast<size_t>(
        std::ceil(percentile * samples.size() / 100.0)) - 1;
    if (index >= samples.size()) index = samples.size() - 1;
    return samples[index];
  };
  std::vector<double> query_ms, observe_ms, confirm_ms;
  for (int i = 0; i < 24; ++i) {
    const long long started = NowUs();
    const bool queried =
        client.VocabularyQuery("bench", 0, &query, &error);
    query_ms.push_back((NowUs() - started) / 1000.0);
    CHECK(queried && query.ok);
  }
  for (int i = 0; i < 12; ++i) {
    const long long started = NowUs();
    autoime::VocabularyObservation observed;
    const bool sent = client.VocabularyObserve(
        "bench-word", static_cast<uint64_t>(10000 + i), &observed, &error);
    observe_ms.push_back((NowUs() - started) / 1000.0);
    CHECK(sent && observed.ok);
  }
  for (int i = 0; i < 12; ++i) {
    CHECK(client.VocabularyQuery("bench", 0, &query, &error));
    const long long started = NowUs();
    autoime::VocabularyConfirmation confirmed;
    const bool sent = client.VocabularyConfirm(
        "bench-word", "bench", query.revision,
        static_cast<uint64_t>(20000 + i), &confirmed, &error);
    confirm_ms.push_back((NowUs() - started) / 1000.0);
    CHECK(sent && confirmed.ok && confirmed.counted);
  }
  const double query_p50 = percentile_ms(query_ms, 50);
  const double query_p95 = percentile_ms(query_ms, 95);
  const double observe_p50 = percentile_ms(observe_ms, 50);
  const double observe_p95 = percentile_ms(observe_ms, 95);
  const double confirm_p50 = percentile_ms(confirm_ms, 50);
  const double confirm_p95 = percentile_ms(confirm_ms, 95);
  std::printf("VOCAB_LATENCY ipc_query_p50_ms=%.3f ipc_query_p95_ms=%.3f "
              "ipc_observe_p50_ms=%.3f ipc_observe_p95_ms=%.3f "
              "ipc_confirm_p50_ms=%.3f ipc_confirm_p95_ms=%.3f\n",
              query_p50, query_p95, observe_p50, observe_p95, confirm_p50,
              confirm_p95);
  CHECK(query_p95 <= 100.0 && observe_p95 <= 100.0 && confirm_p95 <= 100.0);
  CHECK(client.VocabularyClear(&cleared_revision, &detail, &error));

  stop_owner();
  RemoveTreeUtf8(user);
}

void CaseProgrammingVocabularyProfile() {
  const std::string root = TempDirUtf8() + "autoime-programming-profile-" +
                           std::to_string(GetCurrentProcessId());
  RemoveTreeUtf8(root);
  CHECK(CreateDirectoryW(U8ToWide(root).c_str(), nullptr) != 0);
  auto write_settings = [&](const std::string& path, bool traditional,
                            bool learning, uint32_t generation) {
    WriteTextFile(path,
                  "version=1\ntraditional=" +
                      std::to_string(traditional ? 1 : 0) +
                      "\nfull_width=0\nascii_punct=0\nprogrammer_mode=1\n"
                      "english_candidates=1\n"
                      "programming_vocabulary_learning=" +
                      std::to_string(learning ? 1 : 0) + "\ngeneration=" +
                      std::to_string(generation) + "\n");
  };
  auto read_settings = [&](const std::string& path, bool* traditional,
                           bool* learning) {
    autoime::UserSettings settings;
    std::string read_error;
    if (!autoime::LoadUserSettings(path, &settings, &read_error)) return false;
    if (traditional) *traditional = settings.traditional;
    if (learning) *learning = settings.programming_vocabulary_learning;
    return true;
  };
  auto find_layer = [](const autoime::ProfileSummary& summary,
                       const char* name) -> const autoime::ProfileLayerInfo* {
    for (const auto& layer : summary.layers)
      if (layer.name == name) return &layer;
    return nullptr;
  };
  std::string detail;
  autoime::ProfileSummary summary;

  // v1/v2 archives keep their original manifest shape when the new layer does
  // not exist; the new reader treats the missing layer metadata as empty.
  const std::string old_source = root + "\\old-source";
  const std::string old_source_settings = root + "\\old-source.ini";
  CHECK(CreateDirectoryW(U8ToWide(old_source).c_str(), nullptr) != 0);
  write_settings(old_source_settings, true, true, 2);
  WriteTextFile(old_source + "\\" + autoime::kEnglishPhraseFile,
                "auto\told-manual\n");
  const autoime::ProfilePaths old_paths{old_source, old_source_settings};
  const std::string old_archive = root + "\\old-v2.aipb";
  CHECK(autoime::WriteProfileBackup(old_paths, old_archive, &summary, &detail));
  CHECK(summary.version == 2);
  CHECK(ReadFileUtf8(old_archive).find("layer.vocabulary.") ==
        std::string::npos);
  CHECK(autoime::ReadProfileBackup(old_archive, "", &summary, &detail));
  CHECK(summary.version == 2);
  const autoime::ProfileLayerInfo* old_vocab =
      find_layer(summary, "vocabulary");
  CHECK(old_vocab && !old_vocab->present && old_vocab->records == 0 &&
        old_vocab->files == 0);

  const std::string old_target = root + "\\old-target";
  const std::string old_target_settings = root + "\\old-target.ini";
  CHECK(CreateDirectoryW(U8ToWide(old_target).c_str(), nullptr) != 0);
  WriteTextFile(old_target + "\\" + autoime::kProgrammingVocabularyFile,
                "version=1\nauto-os\t2\t0\n");
  write_settings(old_target_settings, false, false, 1);
  std::string staging = old_target + ".restore-staging-test";
  CHECK(autoime::ReadProfileBackup(old_archive, staging, &summary, &detail));
  bool rolled_back = true;
  CHECK(autoime::PublishProfileRestore(
      old_target, staging, {old_target, old_target_settings},
      root + "\\old-snapshot.aipb", &rolled_back, &detail));
  CHECK(!rolled_back);
  CHECK(autoime::CommitProfileRestore(old_target, &detail));
  bool traditional = false, learning = true;
  CHECK(read_settings(old_target_settings, &traditional, &learning));
  CHECK(traditional && !learning);
  CHECK(!ExistsUtf8(old_target + "\\" + autoime::kProgrammingVocabularyFile));

  // v3 when the automatic layer exists. Preview metadata carries its record
  // count and archive payload; the target's pre-restore permission wins even
  // when the incoming settings say the opposite.
  const std::string source = root + "\\source";
  const std::string source_settings = root + "\\source.ini";
  CHECK(CreateDirectoryW(U8ToWide(source).c_str(), nullptr) != 0);
  write_settings(source_settings, true, false, 7);
  const std::string vocabulary_body =
      "version=1\nauto-lang\t2\t1\nparse_expr\t3\t0\n";
  WriteTextFile(source + "\\" + autoime::kProgrammingVocabularyFile,
                vocabulary_body);
  const std::string archive_v3 = root + "\\new-v3.aipb";
  CHECK(autoime::WriteProfileBackup({source, source_settings}, archive_v3,
                                    &summary, &detail));
  CHECK(summary.version == 3);
  const autoime::ProfileLayerInfo* written_vocab =
      find_layer(summary, "vocabulary");
  CHECK(written_vocab && written_vocab->present &&
        written_vocab->records == 2 && written_vocab->files == 1 &&
        written_vocab->bytes == vocabulary_body.size());
  CHECK(ReadFileUtf8(archive_v3).find("layer.vocabulary.present=1") !=
        std::string::npos);
  CHECK(autoime::ReadProfileBackup(archive_v3, "", &summary, &detail));
  CHECK(summary.version == 3);
  written_vocab = find_layer(summary, "vocabulary");
  CHECK(written_vocab && written_vocab->present &&
        written_vocab->records == 2);

  const std::string target = root + "\\target";
  const std::string target_settings = root + "\\target.ini";
  CHECK(CreateDirectoryW(U8ToWide(target).c_str(), nullptr) != 0);
  WriteTextFile(target + "\\" + autoime::kProgrammingVocabularyFile,
                "version=1\nwrong-word\t2\t0\n");
  write_settings(target_settings, false, true, 3);
  staging = target + ".restore-staging-test";
  CHECK(autoime::ReadProfileBackup(archive_v3, staging, &summary, &detail));
  rolled_back = true;
  CHECK(autoime::PublishProfileRestore(
      target, staging, {target, target_settings},
      root + "\\new-snapshot.aipb", &rolled_back, &detail));
  CHECK(!rolled_back);
  // Simulate a crash after settings publication but before commit: recovery
  // must be able to reuse the restored-settings copy without falling back to
  // defaults or losing the target's learning permission.
  CHECK(autoime::RecoverProfileJournal(target, {target, target_settings},
                                       &detail));
  CHECK(read_settings(target_settings, &traditional, &learning));
  CHECK(traditional && learning);  // other restored values + target-local flag
  CHECK(ReadFileUtf8(target + "\\" + autoime::kProgrammingVocabularyFile) ==
        vocabulary_body);
  CHECK(!ExistsUtf8(target + ".restore-journal") &&
        !ExistsUtf8(target + ".restore-settings-new") &&
        !ExistsUtf8(target + ".restore-old"));

  // Restoring into a fresh target starts with learning disabled, regardless of
  // the source archive's stored permission.
  const std::string fresh = root + "\\fresh";
  const std::string fresh_settings = root + "\\fresh.ini";
  const std::string fresh_archive = root + "\\fresh.aipb";
  CHECK(autoime::WriteProfileBackup({old_source, old_source_settings},
                                    fresh_archive, &summary, &detail));
  staging = fresh + ".restore-staging-test";
  CHECK(autoime::ReadProfileBackup(fresh_archive, staging, &summary, &detail));
  CHECK(autoime::PublishProfileRestore(
      fresh, staging, {fresh, fresh_settings}, root + "\\fresh-snap.aipb",
      &rolled_back, &detail));
  CHECK(autoime::CommitProfileRestore(fresh, &detail));
  CHECK(read_settings(fresh_settings, &traditional, &learning));
  CHECK(traditional && !learning);

  // A failed publish rolls both data and settings back to the original target,
  // keeping its programming layer byte-identical.
  const std::string failed_target = root + "\\failed-target";
  const std::string failed_settings = root + "\\failed.ini";
  CHECK(CreateDirectoryW(U8ToWide(failed_target).c_str(), nullptr) != 0);
  const std::string failed_vocab = "version=1\nauto-old\t5\t2\n";
  WriteTextFile(failed_target + "\\" + autoime::kProgrammingVocabularyFile,
                failed_vocab);
  write_settings(failed_settings, false, true, 11);
  staging = failed_target + ".restore-staging-test";
  CHECK(autoime::ReadProfileBackup(archive_v3, staging, &summary, &detail));
  {
    EnvOverride fail_publish("AUTOIME_PROFILE_TEST_FAIL_PUBLISH", "1");
    rolled_back = false;
    CHECK(!autoime::PublishProfileRestore(
        failed_target, staging, {failed_target, failed_settings},
        root + "\\failed-snap.aipb", &rolled_back, &detail));
    CHECK(rolled_back);
  }
  CHECK(read_settings(failed_settings, &traditional, &learning));
  CHECK(!traditional && learning);
  CHECK(ReadFileUtf8(failed_target + "\\" +
                    autoime::kProgrammingVocabularyFile) == failed_vocab);

  // Simulate an interrupted restore after the new directory was moved into
  // place but before settings publication. Recovery must keep the new data
  // and the old target's permission, then remove the journal and old tree.
  const std::string recover_target = root + "\\recover-target";
  const std::string recover_settings = root + "\\recover.ini";
  CHECK(CreateDirectoryW(U8ToWide(recover_target).c_str(), nullptr) != 0);
  WriteTextFile(recover_target + "\\" + autoime::kProgrammingVocabularyFile,
                "version=1\nrecover-old\t2\t0\n");
  write_settings(recover_settings, false, true, 12);
  const std::string recover_stage = recover_target + ".restore-staging-test";
  CHECK(autoime::ReadProfileBackup(archive_v3, recover_stage, &summary,
                                   &detail));
  const std::string old_tree = recover_target + ".restore-old";
  CopyTreeUtf8(recover_target, old_tree);
  CHECK(ExistsUtf8(old_tree + "\\" + autoime::kProgrammingVocabularyFile));
  WriteTextFile(recover_target + ".restore-settings-old",
                ReadFileUtf8(recover_settings));
  RemoveTreeUtf8(recover_target);
  CopyTreeUtf8(recover_stage, recover_target);
  CHECK(ExistsUtf8(recover_target + "\\" +
                  autoime::kProgrammingVocabularyFile));
  WriteTextFile(recover_target + ".restore-journal",
                "state=old_moved\ntarget=" + recover_target +
                    "\nstaging=" + recover_stage + "\nold=" + old_tree +
                    "\nsnapshot=" + root + "\\recover-snap.aipb\n"
                    "settings_existed=1\n");
  {
    autoime::ProfileSummary ignored;
    CHECK(autoime::RecoverProfileJournal(
        recover_target, {recover_target, recover_settings}, &detail));
  }
  CHECK(read_settings(recover_settings, &traditional, &learning));
  CHECK(traditional && learning);
  CHECK(ReadFileUtf8(recover_target + "\\" +
                    autoime::kProgrammingVocabularyFile) == vocabulary_body);
  CHECK(!ExistsUtf8(recover_target + ".restore-journal"));
  CHECK(!ExistsUtf8(old_tree));

  RemoveTreeUtf8(root);
}

// V-05 old-endpoint boundary: a hello that advertises the pre-PLAN-029
// capabilities but not programming vocabulary must receive zero new messages.
void CaseVocabularyLegacyOwnerGate() {
  CHECK(TestVocabularyIdsUnique());
  const std::wstring name =
      L"\\\\.\\pipe\\autoime-plan029-legacy-" +
      std::to_wstring(GetCurrentProcessId()) + L"-" +
      std::to_wstring(GetTickCount64());
  HANDLE pipe = CreateNamedPipeW(
      name.c_str(), PIPE_ACCESS_DUPLEX,
      PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 1, 65536, 65536,
      0, nullptr);
  CHECK(pipe != INVALID_HANDLE_VALUE);
  if (pipe == INVALID_HANDLE_VALUE) return;
  bool server_ok = false;
  bool unexpected = false;
  std::thread server([&] {
    if (!ConnectNamedPipe(pipe, nullptr) &&
        GetLastError() != ERROR_PIPE_CONNECTED)
      return;
    char buffer[4096];
    DWORD got = 0;
    if (!ReadFile(pipe, buffer, sizeof(buffer), &got, nullptr) ||
        got < sizeof(ipc::Header))
      return;
    ipc::Header request{};
    std::memcpy(&request, buffer, sizeof(request));
    if (request.magic != ipc::kMagic ||
        request.version != ipc::kProtocolVersion ||
        request.op != static_cast<uint16_t>(ipc::Op::kHello))
      return;
    ipc::Writer reply_payload;
    reply_payload.I32(1);
    reply_payload.Str("autoime-engine legacy-fixture");
    reply_payload.Str("legacy-resources");
    reply_payload.Str("C:\\legacy-profile");
    reply_payload.U32(ipc::kCapabilityPhraseApply |
                      ipc::kCapabilityDictionaryApply |
                      ipc::kCapabilityEnglishCandidates |
                      ipc::kCapabilityOfflineLookup |
                      ipc::kCapabilityAiCandidateRead |
                      ipc::kCapabilityNeuralRank);
    ipc::Header header{};
    header.magic = ipc::kMagic;
    header.version = ipc::kProtocolVersion;
    header.op = static_cast<uint16_t>(ipc::Op::kHelloReply);
    header.payload_len = static_cast<uint32_t>(reply_payload.data().size());
    std::string message(reinterpret_cast<const char*>(&header), sizeof(header));
    message += reply_payload.data();
    DWORD written = 0;
    if (!WriteFile(pipe, message.data(), static_cast<DWORD>(message.size()),
                   &written, nullptr) ||
        written != message.size())
      return;
    const ULONGLONG deadline = GetTickCount64() + 600;
    while (GetTickCount64() < deadline) {
      DWORD available = 0;
      if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) break;
      if (available != 0) {
        unexpected = true;
        break;
      }
      Sleep(5);
    }
    server_ok = !unexpected;
    DisconnectNamedPipe(pipe);
  });
  autoime::EngineClient client;
  std::string error;
  const bool connected = client.Connect(&error, 5000, name);
  CHECK(connected);
  if (!connected) {
    CloseHandle(pipe);
    server.join();
    return;
  }
  CHECK(client.Hello(&error));
  CHECK(!client.programming_vocabulary_supported());
  CHECK(!client.VocabularyObserve("auto-lang", 1, nullptr, &error));
  CHECK(!client.VocabularyQuery("auto", 0, nullptr, &error));
  CHECK(!client.VocabularyConfirm("auto-lang", "auto", 1, 1, nullptr, &error));
  bool removed = false;
  uint64_t revision = 0;
  CHECK(!client.VocabularyForget("auto-lang", &removed, &revision, nullptr,
                                 &error));
  CHECK(!client.VocabularyClear(&revision, nullptr, &error));
  CHECK(!client.VocabularyList(nullptr, &revision, nullptr, &error));
  client.Close();
  server.join();
  CloseHandle(pipe);
  CHECK(server_ok && !unexpected);
}

void CaseProgrammingVocabularyContract() {
  int checks = 0;
  int failures = 0;
  RunProgrammingVocabularyContract(AUTOIME_PROGRAMMING_VOCABULARY_CORPUS,
                                    &checks, &failures);
  g_checks += checks;
  g_failures += failures;
}

void CaseProgrammingVocabularyStore() {
  int checks = 0;
  int failures = 0;
  RunProgrammingVocabularyStoreContract(&checks, &failures);
  g_checks += checks;
  g_failures += failures;
}

void CaseVocabularyLearningState() {
  int checks = 0;
  int failures = 0;
  RunVocabularyLearningContract(&checks, &failures);
  g_checks += checks;
  g_failures += failures;
}

void CaseSettingsOwnerPipe() {
  if (!RequirePersonalResources("settings_owner_pipe")) return;
  if (!ExistsUtf8(EngineExePathUtf8())) {
    std::printf("FAIL settings_owner_pipe: %s missing (run build.cmd)\n",
                EngineExePathUtf8().c_str());
    CHECK(false);
    return;
  }
  const std::string root = TempDirUtf8() + "autoime-fixture-settings-" +
                           std::to_string(GetCurrentProcessId());
  RemoveTreeUtf8(root);
  CreateDirectoryW(U8ToWide(root).c_str(), nullptr);
  const std::string settings_path = root + "\\settings.ini";
  // The owner this case starts inherits both: its settings file and the host
  // log are isolated, never the real user profile's.
  EnvOverride settings_env("AUTOIME_SETTINGS_FILE", settings_path);
  EnvOverride log_env("AUTOIME_HOST_LOG", root + "\\host.log");
  const std::string user = CloneCompiledProfile("settings-owner");
  RimeEngine owner;
  owner.SetModuleDir(ExeDir());
  owner.SetRemote(true);
  owner.SetPaths(ResourcesDirUtf8(), user);
  std::string error;
  if (!owner.EnsureReady(&error)) {
    std::printf("FAIL settings_owner_pipe: owner unavailable: %s\n",
                error.c_str());
    CHECK(false);
    owner.ShutdownOwner(&error);
    RemoveTreeUtf8(user);
    RemoveTreeUtf8(root);
    return;
  }
  std::string instance;
  CHECK(autoime::ProfileInstanceForUserDir(user, &instance, nullptr));
  autoime::EngineClient a, b;  // "window A" and "window B"
  std::wstring pipe;
  CHECK(autoime::UserPipeName(instance, &pipe, &error));
  CHECK(a.Connect(&error, 5000, pipe) && a.Hello(&error));
  CHECK(b.Connect(&error, 5000, pipe) && b.Hello(&error));
  uint64_t sa = 0, sb = 0;
  CHECK(a.CreateSession(&sa, &error) && sa != 0);
  CHECK(b.CreateSession(&sb, &error) && sb != 0);
  auto press = [](autoime::EngineClient& c, uint64_t s, int keysym) {
    bool consumed = false;
    std::string error;
    const bool ok = c.Key(s, keysym, 0, &consumed, &error);
    CHECK(ok);
    return ok && consumed;
  };
  auto type = [&](autoime::EngineClient& c, uint64_t s, const char* letters) {
    for (const char* p = letters; *p; ++p) press(c, s, static_cast<unsigned char>(*p));
  };
  auto composing = [&](autoime::EngineClient& c, uint64_t s) {
    autoime::RemoteSnapshot snapshot;
    CHECK(c.Context(s, &snapshot, &error));
    return snapshot.is_composing;
  };
  auto commit_first = [&](autoime::EngineClient& c, uint64_t s) {
    bool selected = false;
    CHECK(c.Select(s, 0, &selected, &error));
    std::string text;
    bool has = false;
    CHECK(c.Commit(s, &text, &has, &error));
    return has ? text : std::string();
  };
  // The owner knows a session on the connection that created it: session A
  // is asked through client A, session B through client B.
  auto settings_of = [&](autoime::EngineClient& c, uint64_t session) {
    autoime::EngineClient::SettingsSnapshot snapshot;
    CHECK(c.SettingsGet(&snapshot, &error, session));
    return snapshot;
  };
  auto settings = [&](uint64_t session) {
    return settings_of(session == sb ? b : a, session);
  };

  // 1. A new profile: the documented defaults, nothing pending.
  autoime::EngineClient::SettingsSnapshot current = settings(0);
  CHECK(!current.traditional && !current.full_width && !current.ascii_punct &&
        current.programmer_mode);
  CHECK(current.generation == 0);
  CHECK(current.pending_sessions == 0);
  const autoime::EngineClient::SettingsSnapshot effective_a = settings(sa);
  CHECK(effective_a.effective_known);
  CHECK(!effective_a.effective_traditional && !effective_a.effective_full_width &&
        !effective_a.effective_ascii_punct);

  // 2. F3: window B composes, window A is idle; a save through the owner pipe
  //    (what the settings page does) reports one session pending.
  type(b, sb, "hanzi");
  CHECK(composing(b, sb));
  current.traditional = true;
  std::string detail;
  uint32_t generation = 0;
  uint32_t pending = 99;
  CHECK(a.SettingsSet(current, &detail, &generation, &error, &pending));
  CHECK(generation == 1);
  CHECK(pending == 1);
  // The composition that was open finishes under its starting configuration.
  CHECK(commit_first(b, sb) == "汉字");
  // The idle session already runs the saved values.
  type(a, sa, "hanzi");
  CHECK(commit_first(a, sa) == "漢字");
  const autoime::EngineClient::SettingsSnapshot applied_a = settings(sa);
  CHECK(applied_a.effective_traditional);
  CHECK(applied_a.applied_generation == generation);
  // The next round of the formerly composing window reads the new values.
  type(b, sb, "hanzi");
  CHECK(commit_first(b, sb) == "漢字");
  CHECK(settings(0).pending_sessions == 0);

  // 3. F3: saving does not switch any window's Chinese/English state, and an
  //    idle session uses the saved punctuation at once.
  bool applied = false;
  CHECK(a.SetOption(sa, "ascii_mode", true, &applied, &error) && applied);
  current = settings(0);
  current.ascii_punct = true;
  CHECK(a.SettingsSet(current, &detail, &generation, &error));
  CHECK(generation == 2);
  bool ascii = false;
  bool disabled = false;
  CHECK(a.Status(sa, &ascii, &disabled, &error));
  CHECK(ascii);  // window A was switched to English by its user, and stays so
  CHECK(b.Status(sb, &ascii, &disabled, &error));
  CHECK(!ascii);  // window B stays Chinese
  CHECK(press(b, sb, ';'));  // the engine commits the English `;` itself (F1)
  {
    std::string text;
    bool has = false;
    CHECK(b.Commit(sb, &text, &has, &error));
    CHECK(has && text == ";");
  }
  CHECK(a.SetOption(sa, "ascii_mode", false, &applied, &error) && applied);

  // 4. F2: a write made behind the owner's back (command line of an older
  //    build, a restored backup) converges at the next key. The restored file
  //    carries an older generation number, which must not move the owner's
  //    generation backwards.
  WaitForLaterStamp(settings_path);
  WriteTextFile(settings_path,
                "version=1\ntraditional=0\nfull_width=0\nascii_punct=0\n"
                "programmer_mode=0\ngeneration=1\n");
  CHECK(press(b, sb, ';'));  // the next key on the session applies the file
  {
    std::string text;
    bool has = false;
    CHECK(b.Commit(sb, &text, &has, &error));
    CHECK(has && text == "；");  // Chinese punctuation is back
  }
  current = settings(0);
  CHECK(!current.ascii_punct);
  CHECK(!current.traditional);
  CHECK(current.generation == 3);  // max(file 1, memory 2) + 1
  // A hand edit that leaves the generation number alone is still a change.
  WaitForLaterStamp(settings_path);
  WriteTextFile(settings_path, "version=1\ntraditional=1\nfull_width=1\n"
                               "ascii_punct=0\nprogrammer_mode=1\n"
                               "generation=" +
                                   std::to_string(current.generation) + "\n");
  type(a, sa, "hanzi");
  CHECK(commit_first(a, sa) == "漢字");
  current = settings(0);
  CHECK(current.traditional && current.full_width && current.programmer_mode);
  CHECK(current.generation == 4);

  // 5. F10: the option call answers what the engine did; the settings read
  //    returns the values the session's engine really reports.
  CHECK(a.SetOption(0x7fffffff, "full_shape", false, &applied, &error));
  CHECK(!applied);  // no such session
  CHECK(a.SetOption(sa, "full_shape", false, &applied, &error) && applied);
  CHECK(a.SetOption(sa, "full_shape", true, &applied, &error) && applied);
  const autoime::EngineClient::SettingsSnapshot effective = settings(sa);
  CHECK(effective.effective_known);
  CHECK(effective.effective_traditional && effective.effective_full_width);
  CHECK(!effective.effective_ascii_punct);
  CHECK(!settings(0).effective_known);  // no session named
  CHECK(!settings(0x7fffffff).effective_known);
  CHECK(settings_of(a, sb).effective_known == false);  // not A's session
  CHECK(b.SetOption(sb, "simplification", false, &applied, &error) && applied);
  CHECK(settings(sb).effective_traditional);

  // 6. F2: the command line writes through the serving owner, so nobody
  //    writes the file behind its back.
  auto run = [&](std::vector<std::string> args) {
    const std::vector<std::string> common = {
        "--user-data-dir", user, "--resources-dir", ResourcesDirUtf8()};
    args.insert(args.begin(), common.begin(), common.end());
    int code = -1;
    const ULONGLONG started = GetTickCount64();
    const std::string out = RunEngineExe(args, &code);
    std::printf("SETTINGS headless op=%s exit=%d ms=%llu json=%s\n",
                args[4].c_str(), code,
                static_cast<unsigned long long>(GetTickCount64() - started),
                LastJson(out).c_str());
    return std::pair<int, std::string>(code, LastJson(out));
  };
  const long long before_cli = settings(0).generation;
  const auto got = run({"--settings-get"});
  CHECK(got.first == 0);
  CHECK(Has(got.second, "\"via\":\"owner\""));
  CHECK(JsonInt(got.second, "\"generation\":") == before_cli);
  const auto set = run({"--settings-set", "traditional=0,programmer_mode=0"});
  CHECK(set.first == 0);
  CHECK(Has(set.second, "\"via\":\"owner\""));
  CHECK(JsonInt(set.second, "\"generation\":") == before_cli + 1);
  CHECK(!settings(0).traditional);
  CHECK(!settings(0).programmer_mode);
  CHECK(settings(0).full_width);  // the keys the line did not name are kept
  const std::string body = ReadFileUtf8(settings_path);
  CHECK(Has(body, "traditional=0"));
  CHECK(Has(body, "programmer_mode=0"));
  CHECK(Has(body, "full_width=1"));
  CHECK(a.ToggleProgrammerMode(&error));
  CHECK(settings(0).programmer_mode && settings(0).full_width);
  CHECK(b.ToggleProgrammerMode(&error));
  CHECK(!settings(0).programmer_mode && settings(0).full_width);
  // A failed save is reported and leaves the file alone (read-only file).
  DWORD attributes = GetFileAttributesW(U8ToWide(settings_path).c_str());
  CHECK(attributes != INVALID_FILE_ATTRIBUTES);
  SetFileAttributesW(U8ToWide(settings_path).c_str(),
                     attributes | FILE_ATTRIBUTE_READONLY);
  const std::string before_failure = ReadFileUtf8(settings_path);
  const auto failed = run({"--settings-set", "traditional=1"});
  CHECK(!a.ToggleProgrammerMode(&error));
  SetFileAttributesW(U8ToWide(settings_path).c_str(), attributes);
  CHECK(failed.first != 0);
  CHECK(Has(failed.second, "\"ok\":false"));
  CHECK(ReadFileUtf8(settings_path) == before_failure);
  CHECK(!ExistsUtf8(settings_path + ".tmp"));
  CHECK(settings(0).generation == before_cli + 3);  // unchanged by the failure
  type(a, sa, "hanzi");
  CHECK(commit_first(a, sa) == "汉字");  // input keeps working

  // 7. The owner is gone: the tool owns the profile again and reads the file.
  a.DestroySession(sa, &error);
  b.DestroySession(sb, &error);
  owner.ShutdownOwner(&error);
  owner.Shutdown();
  CHECK(WaitProfileReleased(user, 15000));
  {
    const auto local = run({"--settings-get"});
    CHECK(local.first == 0);
    CHECK(Has(local.second, "\"via\":\"local\""));
    CHECK(JsonInt(local.second, "\"generation\":") == before_cli + 3);
  }
  RemoveTreeUtf8(user);
  RemoveTreeUtf8(root);
}

// P004-F7: an owner started by the DLL runs hidden; a startup failure that
// only reached stderr was invisible. It is recorded in the host log the DLL
// writes (redirected here), next to the machine-readable status line.
void CaseOwnerStartFailureLogged() {
  if (!ExistsUtf8(EngineExePathUtf8())) {
    std::printf("FAIL owner_start_failure_logged: %s missing (run build.cmd)\n",
                EngineExePathUtf8().c_str());
    CHECK(false);
    return;
  }
  const std::string root = TempDirUtf8() + "autoime-fixture-startfail-" +
                           std::to_string(GetCurrentProcessId());
  RemoveTreeUtf8(root);
  CreateDirectoryW(U8ToWide(root).c_str(), nullptr);
  EnvOverride log_env("AUTOIME_HOST_LOG", root + "\\host.log");
  // No loadable rime.dll: the owner cannot start its engine.
  EnvOverride dll_env("AUTOIME_RIME_DLL", root + "\\missing-rime.dll");
  int code = -1;
  const std::string out = RunEngineExe(
      {"--serve", "--instance", "fixture-startfail-" +
                                    std::to_string(GetCurrentProcessId()),
       "--resources-dir", ResourcesDirUtf8(),
       "--user-data-dir", root + "\\profile", "--idle-exit-ms", "1000"},
      &code);
  std::printf("SETTINGS start-failure exit=%d json=%s\n", code,
              LastJson(out).c_str());
  CHECK(code == 4);
  CHECK(Has(LastJson(out), "\"ready\":false"));
  const std::string log = ReadFileUtf8(root + "\\host.log");
  CHECK(log.find("owner start failed") != std::string::npos);
  CHECK(log.find("[engine-owner]") != std::string::npos);
  RemoveTreeUtf8(root);
}

// P003-F5 (second round): the build stamp. A start whose inputs are all what
// the last successful maintenance saw must not pay the full maintenance
// again; every kind of changed input must still rebuild - an edited table,
// a missing build output, a missing stamp (part 1), new shared data and an
// upgraded resource set (part 2) - and the engine must work afterwards.
void RunBuildStampCase(int part) {
  const char* tag = part == 1 ? "stamp" : "stamp-upgrade";
  const char* case_name = part == 1 ? "personal_build_stamp"
                                    : "personal_build_stamp_upgrade";
  if (!RequirePersonalResources(case_name)) return;
  const std::string user = CloneCompiledProfile(tag);
  const std::wstring shared_env = L"AUTOIME_RIME_SHARED_DATA_DIR";
  wchar_t shared_original[1024]{};
  const DWORD shared_len =
      GetEnvironmentVariableW(shared_env.c_str(), shared_original, 1024);
  if (shared_len == 0 || shared_len >= 1024) {
    std::printf("FAIL %s: AUTOIME_RIME_SHARED_DATA_DIR not set\n", case_name);
    CHECK(false);
    RemoveTreeUtf8(user);
    return;
  }
  const std::string shared = WideToU8(shared_original);
  const RimeEngine::MaintenanceLevel kFull = RimeEngine::kMaintenanceFull;
  const RimeEngine::MaintenanceLevel kNonFull = RimeEngine::kMaintenanceNonFull;
  const wchar_t* kRecord = L"\x56de\x6eda\x7532";  // 回滚甲
  const char* kRecordUtf8 = "\xe5\x9b\x9e\xe6\xbb\x9a\xe7\x94\xb2\thui gun jia\t100\n";
  auto start = [&](const std::string& resources, const char* label) {
    RimeEngine* engine = new RimeEngine();
    engine->SetPaths(resources, user);
    std::string error;
    const bool ready = engine->EnsureReady(&error);
    if (!ready) std::printf("FAIL %s: %s: %s\n", case_name, label, error.c_str());
    CHECK(ready);
    std::printf("PERSONAL stamp step=%s maintenance=%d\n", label,
                engine->LastMaintenance());
    return engine;
  };
  auto stop = [&](RimeEngine* engine) {
    engine->Shutdown();
    delete engine;
  };
  auto rank_of = [&](RimeEngine& engine, const char* keys) {
    autoime::RecallProbe probe(engine);
    return probe.Rank(keys, kRecord);
  };
  // The general dictionary answers at all (nihao -> 你好).
  auto greets = [&](RimeEngine& engine) {
    autoime::RecallProbe probe(engine);
    return probe.Rank("nihao", L"\x4f60\x597d") > 0;
  };
  auto append = [&](const std::string& path, const char* extra) {
    CHECK(!ReadFileUtf8(path).empty());
    FILE* f = _wfopen(U8ToWide(path).c_str(), L"ab");
    CHECK(f != nullptr);
    if (f) {
      std::fputs(extra, f);
      std::fclose(f);
    }
  };
  const std::string table = user + "\\autoime_personal.dict.yaml";
  const std::string stamp = user + "\\build\\.autoime-build-stamp";

  if (part == 1) {
    // 1. Nothing changed since the base was compiled and stamped (the clone
    // keeps every file time): non-full, and the engine works.
    {
      RimeEngine* engine = start(ResourcesDirUtf8(), "unchanged");
      CHECK(engine->LastMaintenance() == kNonFull);
      CHECK(greets(*engine));
      CHECK(rank_of(*engine, "huigunjia") == 0);
      stop(engine);
    }
    // 2. The table was edited outside the owner: full, and the record is
    // recalled - the edit is not masked by the stamp. The base table back in
    // place is a change too; then it settles.
    {
      append(table, kRecordUtf8);
      RimeEngine* engine = start(ResourcesDirUtf8(), "table-edited");
      CHECK(engine->LastMaintenance() == kFull);
      CHECK(rank_of(*engine, "huigunjia") > 0);
      stop(engine);
      CopyFileW(U8ToWide(g_profile_base + "\\autoime_personal.dict.yaml").c_str(),
                U8ToWide(table).c_str(), FALSE);
      RimeEngine* settled = start(ResourcesDirUtf8(), "table-restored");
      CHECK(settled->LastMaintenance() == kFull);
      CHECK(rank_of(*settled, "huigunjia") == 0);
      stop(settled);
    }
    // 3. A build output vanished while the sources stayed the same: full
    // (the build listing differs), and the output is back.
    {
      const std::string output = user + "\\build\\autoime_personal.prism.bin";
      CHECK(DeleteFileW(U8ToWide(output).c_str()));
      RimeEngine* engine = start(ResourcesDirUtf8(), "output-missing");
      CHECK(engine->LastMaintenance() == kFull);
      CHECK(ExistsUtf8(output));
      CHECK(greets(*engine));
      stop(engine);
    }
    // 4. No stamp at all (first start after upgrading to this build): full,
    // and the stamp is written for the next start.
    {
      CHECK(DeleteFileW(U8ToWide(stamp).c_str()));
      RimeEngine* engine = start(ResourcesDirUtf8(), "stamp-missing");
      CHECK(engine->LastMaintenance() == kFull);
      CHECK(ExistsUtf8(stamp));
      stop(engine);
      RimeEngine* again = start(ResourcesDirUtf8(), "stamp-rewritten");
      CHECK(again->LastMaintenance() == kNonFull);
      CHECK(greets(*again));
      stop(again);
    }
  } else {
    // 1. A shared-data file changed (a new librime payload): full, still
    // usable; back on the real payload it is a change again, then it settles.
    {
      const std::string shared_copy = TempDirUtf8() + "autoime-fixture-shared-" +
                                      std::to_string(GetCurrentProcessId());
      CopyTreeUtf8(shared, shared_copy);
      append(shared_copy + "\\symbols.yaml",
             "# autoime fixture: changed shared data\n");
      SetEnvironmentVariableW(shared_env.c_str(), U8ToWide(shared_copy).c_str());
      RimeEngine* engine = start(ResourcesDirUtf8(), "shared-changed");
      CHECK(engine->LastMaintenance() == kFull);
      CHECK(greets(*engine));
      stop(engine);
      SetEnvironmentVariableW(shared_env.c_str(), shared_original);
      RimeEngine* settled = start(ResourcesDirUtf8(), "shared-restored");
      CHECK(settled->LastMaintenance() == kFull);
      CHECK(greets(*settled));
      stop(settled);
      RemoveTreeUtf8(shared_copy);
    }
    // 2. The resource set changed (an upgraded install): full, and the new
    // resource content is compiled in - a term that only the new set carries.
    {
      const std::string resources_copy = TempDirUtf8() +
                                         "autoime-fixture-resources-" +
                                         std::to_string(GetCurrentProcessId());
      CopyTreeUtf8(ResourcesDirUtf8(), resources_copy);
      append(resources_copy + "\\autoime_terms.dict.yaml", kRecordUtf8);
      RimeEngine* engine = start(resources_copy, "resources-changed");
      CHECK(engine->LastMaintenance() == kFull);
      CHECK(rank_of(*engine, "huigunjia") > 0);
      stop(engine);
      RemoveTreeUtf8(resources_copy);
    }
  }
  RemoveTreeUtf8(user);
}

void CasePersonalBuildStamp() { RunBuildStampCase(1); }
void CasePersonalBuildStampUpgrade() { RunBuildStampCase(2); }

// ---- quick-add window (P003-F4 / P003-F11) ---------------------------------
//
// The window is created on the calling thread, which must pump messages. The
// host callbacks block on a gate, so the case can observe the window while the
// transaction is still running.

constexpr int kQuickAddSaveId = 110;
constexpr int kQuickAddRemoveId = 111;
constexpr int kQuickAddEditId = 101;
constexpr int kQuickAddListId = 103;
constexpr int kQuickAddStatusId = 104;

struct QuickAddProbe {
  HANDLE gate = nullptr;     // the worker waits here until the case opens it
  HANDLE entered = nullptr;  // set when the worker entered a host callback
  bool block = true;
  int options = 1;
  bool resolve_ok = true;
  bool add_result = true;
  int resolves = 0;
  int adds = 0;
  int removes = 0;
  std::string resolve_text;
  std::string remove_text;
  std::string add_text;
  std::string add_reading;
};

std::wstring WindowText(HWND window) {
  wchar_t buffer[512] = {};
  GetWindowTextW(window, buffer, 512);
  return buffer;
}

// Pumps until `pred` holds or the deadline passes.
bool PumpUntil(const std::function<bool()>& pred, DWORD timeout_ms) {
  const ULONGLONG deadline = GetTickCount64() + timeout_ms;
  MSG msg{};
  for (;;) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (pred()) return true;
    if (GetTickCount64() >= deadline) return false;
    Sleep(5);
  }
}

// The tray entry is the only desktop entry on hosts whose language bar refuses
// AddItem, and Windows keeps it in the overflow. A first run must say where it
// is, exactly once (final-review/user feedback, 2026-11-30).
void CaseTrayFirstRunHint() {
  const std::string dir = TempDirUtf8() + "autoime-fixture-tray-" +
                          std::to_string(GetCurrentProcessId());
  CreateDirectoryW(U8ToWide(dir).c_str(), nullptr);
  const std::string settings = dir + "/settings.ini";
  const std::string marker = dir + "/.tray-hint-shown";
  DeleteFileW(U8ToWide(marker).c_str());
  EnvOverride settings_env("AUTOIME_SETTINGS_FILE", settings);
  diag::Init(dir + "/diag.log");
  autoime::UiHost host;
  host.version = "fixture";
  auto start_and_wait = [&](bool expect_marker) {
    const bool running = autoime::StartUiThread(ExeDir(), host, [] {}, true);
    CHECK(running);
    for (int i = 0; i < 60 && ExistsUtf8(marker) != expect_marker; ++i)
      Sleep(50);
    autoime::StopUiThread();
  };
  // First start: the marker is created, i.e. the hint was shown once.
  start_and_wait(true);
  CHECK(ExistsUtf8(marker));
  // A later start reads the marker and stays quiet: it is neither rewritten
  // nor removed (a sentinel survives, the file time does not move).
  WriteTextFile(marker, "sentinel");
  const uint64_t before = autoime::FileStamp(marker);
  start_and_wait(true);
  CHECK(ReadFileUtf8(marker) == "sentinel");
  CHECK(autoime::FileStamp(marker) == before);
  RemoveDirectoryW(U8ToWide(dir).c_str());
}

void CaseQuickAddWindowSave() {
  HWND owner_window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr,
                                      GetModuleHandleW(nullptr), nullptr);
  CHECK(owner_window != nullptr);
  QuickAddProbe probe;
  probe.gate = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  probe.entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  autoime::UiHost host;
  host.resolve = [&probe](const std::string& text) {
    ++probe.resolves;
    probe.resolve_text = text;
    SetEvent(probe.entered);
    if (probe.block) WaitForSingleObject(probe.gate, 10000);
    autoime::ReadingResult result;
    result.ok = probe.resolve_ok;
    result.error = "读音来源里没有「" + text + "」";
    if (probe.options == 1) {
      result.options.push_back(
          autoime::ReadingOption{"ao si ta wei", "验证召回：第 1 位候选"});
    } else {
      result.options.push_back(
          autoime::ReadingOption{"chang da", "验证召回：第 1 位候选"});
      result.options.push_back(
          autoime::ReadingOption{"zhang da", "验证召回：第 2 位候选"});
    }
    return result;
  };
  host.add_personal = [&probe](const std::string& text,
                               const std::string& reading, bool* already,
                               std::string* detail) {
    ++probe.adds;
    probe.add_text = text;
    probe.add_reading = reading;
    SetEvent(probe.entered);
    if (probe.block) WaitForSingleObject(probe.gate, 10000);
    *already = false;
    *detail = probe.add_result ? "已核验召回（全拼 aositawei 第 1 位）"
                               : "写入后未召回该词，已回滚到上一版本";
    return probe.add_result;
  };
  host.remove_personal = [&probe](const std::string& text,
                                  const std::string& reading, int* removed,
                                  std::string* detail) {
    (void)reading;
    ++probe.removes;
    probe.remove_text = text;
    SetEvent(probe.entered);
    if (probe.block) WaitForSingleObject(probe.gate, 10000);
    *removed = 1;
    *detail = "已删除";
    return true;
  };
  host.load_settings = [](autoime::UserSettings*, std::string*) { return false; };
  host.save_settings = [](autoime::UserSettings*, std::string*) { return false; };
  host.version = "fixture";
  auto arm = [&](bool block) {
    ResetEvent(probe.gate);
    ResetEvent(probe.entered);
    probe.block = block;
  };
  // The quick-add window of THIS process (never the installed IME's).
  auto find_dialog = [&]() {
    const HWND found = FindWindowW(L"AutoInputQuickAddWindow", nullptr);
    if (!found) return static_cast<HWND>(nullptr);
    DWORD pid = 0;
    GetWindowThreadProcessId(found, &pid);
    return pid == GetCurrentProcessId() ? found : static_cast<HWND>(nullptr);
  };
  autoime::ShowQuickAddDialog(owner_window, host);
  PumpUntil([&] { return find_dialog() != nullptr; }, 2000);
  HWND window = find_dialog();
  CHECK(window != nullptr);
  if (!window) {
    autoime::CloseDialogs();
    DestroyWindow(owner_window);
    return;
  }
  HWND edit = GetDlgItem(window, kQuickAddEditId);
  HWND list = GetDlgItem(window, kQuickAddListId);
  HWND status = GetDlgItem(window, kQuickAddStatusId);
  HWND save = GetDlgItem(window, kQuickAddSaveId);
  CHECK(edit && list && status && save);

  // 1. P003-F4: WM_COMMAND returns at once, the pending state is painted
  // before the transaction starts, and the UI thread stays free.
  // P003-F11: the pasted line break and tab are not part of the word.
  arm(true);
  SetWindowTextW(edit, L"\r\n奥司他韦\t ");
  const ULONGLONG sent = GetTickCount64();
  SendMessageW(window, WM_COMMAND, kQuickAddSaveId, 0);
  const ULONGLONG returned = GetTickCount64() - sent;
  std::printf("PERSONAL quickadd wm_command_returned_ms=%llu\n",
              static_cast<unsigned long long>(returned));
  CHECK(returned < 250);
  // The edit shows exactly the word that is being validated.
  CHECK(WindowText(edit) == L"奥司他韦");
  // The worker is inside resolve (held on the gate); nothing was written yet.
  CHECK(WaitForSingleObject(probe.entered, 2000) == WAIT_OBJECT_0);
  CHECK(probe.adds == 0);
  CHECK(probe.resolve_text == "奥司他韦");
  CHECK(WindowText(status) == L"正在保存…");
  CHECK(!IsWindowEnabled(save));
  CHECK(!IsWindowEnabled(edit));
  RECT pending{};
  CHECK(!GetUpdateRect(status, &pending, FALSE));  // painted, not merely queued
  // The UI thread still serves messages while the save is running.
  const ULONGLONG ping = GetTickCount64();
  SendMessageW(window, WM_NULL, 0, 0);
  CHECK(GetTickCount64() - ping < 100);
  // A second click while pending starts nothing.
  SendMessageW(window, WM_COMMAND, kQuickAddSaveId, 0);
  CHECK(probe.resolves == 1);
  SetEvent(probe.gate);
  CHECK(PumpUntil(
      [&] { return WindowText(status).rfind(L"已加入个人词库", 0) == 0; },
      10000));
  CHECK(WindowText(status) ==
        L"已加入个人词库并核验召回：奥司他韦 / ao si ta wei（已核验召回（全拼 "
        L"aositawei 第 1 位））");
  CHECK(WindowText(edit).empty());
  CHECK(IsWindowEnabled(save));
  CHECK(IsWindowEnabled(edit));
  CHECK(probe.resolves == 1);
  CHECK(probe.adds == 1);
  CHECK(probe.add_text == "奥司他韦");
  CHECK(probe.add_reading == "ao si ta wei");

  // 2. Ambiguity: the reading is asked; the second click stores the chosen
  // one; a failed second step keeps the draft and the chosen reading.
  probe.options = 2;
  probe.add_result = false;
  arm(false);
  SetWindowTextW(edit, L"长大");
  SendMessageW(window, WM_COMMAND, kQuickAddSaveId, 0);
  CHECK(PumpUntil([&] { return IsWindowVisible(list); }, 10000));
  CHECK(SendMessageW(list, LB_GETCOUNT, 0, 0) == 2);
  CHECK(WindowText(status) == L"已列出可能的读音，确认后即保存");
  const int adds_before = probe.adds;
  arm(true);  // a slow save for the chosen reading
  SendMessageW(window, WM_COMMAND, kQuickAddSaveId, 0);
  CHECK(WaitForSingleObject(probe.entered, 2000) == WAIT_OBJECT_0);
  // Pending too: the list stays visible, nothing is resolved again.
  CHECK(probe.resolves == 2);
  CHECK(WindowText(status) == L"正在保存…");
  CHECK(IsWindowVisible(list));
  SetEvent(probe.gate);
  CHECK(PumpUntil([&] { return WindowText(status).rfind(L"保存失败", 0) == 0; },
                  10000));
  CHECK(WindowText(status) ==
        L"保存失败：写入后未召回该词，已回滚到上一版本（草稿已保留）");
  CHECK(probe.adds == adds_before + 1);
  CHECK(probe.add_text == "长大");
  CHECK(probe.add_reading == "chang da");
  // Failure keeps the draft and the offered readings ...
  CHECK(WindowText(edit) == L"长大");
  CHECK(IsWindowVisible(list));
  CHECK(SendMessageW(list, LB_GETCOUNT, 0, 0) == 2);
  // ... and a retry stores the chosen reading without asking again.
  probe.add_result = true;
  arm(false);
  SendMessageW(window, WM_COMMAND, kQuickAddSaveId, 0);
  CHECK(PumpUntil(
      [&] { return WindowText(status).rfind(L"已加入个人词库", 0) == 0; },
      10000));
  CHECK(probe.adds == adds_before + 2);
  CHECK(probe.add_reading == "chang da");
  CHECK(probe.resolves == 2);
  CHECK(WindowText(edit).empty());
  CHECK(!IsWindowVisible(list));

  // 3. Whitespace only is an empty word; an unresolved word keeps the draft.
  probe.options = 1;
  arm(false);
  SetWindowTextW(edit, L"\r\n\t ");
  SendMessageW(window, WM_COMMAND, kQuickAddSaveId, 0);
  CHECK(WindowText(status) == L"请先输入或粘贴词条");
  CHECK(probe.resolves == 2);
  probe.resolve_ok = false;
  SetWindowTextW(edit, L" 奥司他韦\r\n");
  SendMessageW(window, WM_COMMAND, kQuickAddSaveId, 0);
  CHECK(PumpUntil([&] { return WindowText(status).rfind(L"无法判定读音", 0) == 0; },
                  10000));
  CHECK(WindowText(status) == L"无法判定读音：读音来源里没有「奥司他韦」");
  CHECK(WindowText(edit) == L"奥司他韦");
  CHECK(probe.resolve_text == "奥司他韦");
  probe.resolve_ok = true;

  // 3b. Final-review finding: 删除该记录 runs on the same worker and pending
  // state as a save instead of blocking the UI thread over the redeploy.
  {
    SetEnvironmentVariableW(L"AUTOIME_QUICKADD_TEST_CONFIRM", L"1");
    arm(true);
    SetWindowTextW(edit, L"奥司他韦");
    const ULONGLONG sent = GetTickCount64();
    SendMessageW(window, WM_COMMAND, kQuickAddRemoveId, 0);
    const ULONGLONG returned = GetTickCount64() - sent;
    std::printf("PERSONAL quickadd remove_command_returned_ms=%llu\n",
                static_cast<unsigned long long>(returned));
    CHECK(returned < 250);
    CHECK(WaitForSingleObject(probe.entered, 2000) == WAIT_OBJECT_0);
    CHECK(probe.remove_text == "奥司他韦");
    CHECK(WindowText(status) == L"正在删除…");
    CHECK(!IsWindowEnabled(save));
    RECT pending_remove{};
    CHECK(!GetUpdateRect(status, &pending_remove, FALSE));
    SetEvent(probe.gate);
    CHECK(PumpUntil([&] { return WindowText(status).rfind(L"已删除", 0) == 0; },
                    10000));
    CHECK(WindowText(status) == L"已删除 1 条个人记录");
    CHECK(probe.removes == 1);
    CHECK(IsWindowEnabled(save));
    SetEnvironmentVariableW(L"AUTOIME_QUICKADD_TEST_CONFIRM", nullptr);
  }

  // 4. Closing while a save is running waits for it; the callback finishes
  // and the window is gone afterwards.
  arm(true);
  SetWindowTextW(edit, L"奥司他韦");
  SendMessageW(window, WM_COMMAND, kQuickAddSaveId, 0);
  CHECK(WaitForSingleObject(probe.entered, 2000) == WAIT_OBJECT_0);
  {
    // Open the gate from a helper while this thread closes the window.
    std::thread opener([&probe] {
      Sleep(300);
      SetEvent(probe.gate);
    });
    const ULONGLONG closing = GetTickCount64();
    DestroyWindow(window);
    const ULONGLONG closed_after = GetTickCount64() - closing;
    opener.join();
    std::printf("PERSONAL quickadd close_waited_ms=%llu\n",
                static_cast<unsigned long long>(closed_after));
    CHECK(closed_after >= 250);
  }
  CHECK(!IsWindow(window));
  // A new window is independent of the closed one.
  arm(false);
  probe.resolve_ok = true;
  autoime::ShowQuickAddDialog(owner_window, host);
  CHECK(PumpUntil([&] { return find_dialog() != nullptr; }, 2000));
  CHECK(find_dialog() != nullptr);
  autoime::CloseDialogs();
  DestroyWindow(owner_window);
  CloseHandle(probe.gate);
  CloseHandle(probe.entered);
}

// P004-F7: the settings page. A failed read shows the reason and keeps 保存
// disabled, so a later click cannot write the defaults over good values; the
// next open retries the read. After a save the status line tells a save every
// session already runs from one that some sessions still wait for.
void CaseSettingsWindowLoadError() {
  HWND owner_window = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr,
                                      GetModuleHandleW(nullptr), nullptr);
  CHECK(owner_window != nullptr);
  struct Probe {
    bool load_ok = false;
    std::string load_error = "settings file unreadable";
    autoime::UserSettings current;
    bool save_ok = true;
    int saves = 0;
    int pending_queries = 0;
    uint32_t pending = 0;
    autoime::UserSettings saved;
  } probe;
  probe.current.generation = 5;
  autoime::UiHost host;
  host.load_settings = [&probe](autoime::UserSettings* out, std::string* detail) {
    if (!probe.load_ok) {
      *detail = probe.load_error;
      return false;
    }
    *out = probe.current;
    return true;
  };
  host.save_settings = [&probe](autoime::UserSettings* next, std::string* detail) {
    ++probe.saves;
    probe.saved = *next;
    if (!probe.save_ok) {
      *detail = "cannot write settings file";
      return false;
    }
    return true;
  };
  host.pending_settings_sessions = [&probe]() -> uint32_t {
    ++probe.pending_queries;
    return probe.pending;
  };
  host.version = "fixture";
  // The settings window of THIS process (never the installed IME's).
  auto find_dialog = [&]() {
    const HWND found = FindWindowW(L"AutoInputSettingsWindow", nullptr);
    if (!found) return static_cast<HWND>(nullptr);
    DWORD pid = 0;
    GetWindowThreadProcessId(found, &pid);
    return pid == GetCurrentProcessId() ? found : static_cast<HWND>(nullptr);
  };
  constexpr int kTraditional = 201, kFullShape = 203, kEnPunct = 205;
  constexpr int kStatus = 207, kSave = 220;

  // 1. The read fails: the reason is visible and nothing can be saved.
  autoime::ShowSettingsDialog(owner_window, host);
  HWND window = find_dialog();
  CHECK(window != nullptr);
  if (!window) {
    DestroyWindow(owner_window);
    return;
  }
  HWND save = GetDlgItem(window, kSave);
  HWND status = GetDlgItem(window, kStatus);
  HWND traditional = GetDlgItem(window, kTraditional);
  HWND full_shape = GetDlgItem(window, kFullShape);
  HWND vocabulary = GetDlgItem(window, 214);
  HWND vocabulary_manager = GetDlgItem(window, 215);
  CHECK(save && status && traditional && full_shape);
  CHECK(vocabulary && vocabulary_manager);
  // PLAN-005: the backup row made the dialog taller; 保存/关闭 must stay in
  // the client area or the user can only close via the title bar.
  RECT client{};
  GetClientRect(window, &client);
  for (int id : {kSave, 221, 214, 215}) {
    HWND control = GetDlgItem(window, id);
    CHECK(control != nullptr);
    if (!control) continue;
    RECT rect{};
    GetWindowRect(control, &rect);
    MapWindowPoints(HWND_DESKTOP, window, reinterpret_cast<POINT*>(&rect), 2);
    CHECK(rect.bottom <= client.bottom && rect.right <= client.right);
  }
  CHECK(GetDlgItem(window, 208) && GetDlgItem(window, 209) &&
        GetDlgItem(window, 210));
  CHECK(WindowText(status).rfind(L"读取设置失败：settings file unreadable", 0) == 0);
  CHECK(!IsWindowEnabled(save));
  CHECK(!IsWindowEnabled(traditional));
  CHECK(!IsWindowEnabled(vocabulary));
  CHECK(!IsWindowEnabled(vocabulary_manager));
  SendMessageW(window, WM_COMMAND, kSave, 0);
  CHECK(probe.saves == 0);  // the click does not write anything

  // 2. The next open retries the read; a good read shows the saved values and
  //    enables 保存.
  probe.load_ok = true;
  probe.current.traditional = true;
  probe.current.full_width = true;
  probe.current.ascii_punct = true;
  probe.current.programmer_mode = true;
  probe.current.programming_vocabulary_learning = true;
  autoime::ShowSettingsDialog(owner_window, host);
  CHECK(IsWindowEnabled(save));
  CHECK(IsWindowEnabled(traditional));
  CHECK(SendMessageW(traditional, BM_GETCHECK, 0, 0) == BST_CHECKED);
  CHECK(SendMessageW(full_shape, BM_GETCHECK, 0, 0) == BST_CHECKED);
  CHECK(SendMessageW(GetDlgItem(window, kEnPunct), BM_GETCHECK, 0, 0) ==
        BST_CHECKED);
  CHECK(SendMessageW(vocabulary, BM_GETCHECK, 0, 0) == BST_CHECKED);
  CHECK(IsWindowEnabled(vocabulary));
  CHECK(IsWindowEnabled(vocabulary_manager));
  CHECK(WindowText(status).empty());

  // 3. A save some sessions still wait for is distinguished from one that is
  //    applied everywhere.
  probe.pending = 1;
  SendMessageW(window, WM_COMMAND, kSave, 0);
  CHECK(probe.saves == 1);
  CHECK(probe.saved.traditional && probe.saved.full_width &&
        probe.saved.ascii_punct && probe.saved.programmer_mode);
  CHECK(probe.saved.generation == 5);
  CHECK(probe.pending_queries == 1);
  CHECK(WindowText(status) ==
        L"已保存。1 个窗口正在编辑组合，将在其下一次输入生效；其余窗口已生效。"
        L"正在编辑的组合按原设置完成。");
  probe.pending = 0;
  SendMessageW(window, WM_COMMAND, kSave, 0);
  CHECK(probe.saves == 2);
  CHECK(WindowText(status) == L"已保存，并已应用到所有窗口。");

  // 4. A failed save keeps the last valid settings and says so; the pending
  //    count is not asked for a save that did not happen.
  const int queries_before = probe.pending_queries;
  probe.save_ok = false;
  SendMessageW(window, WM_COMMAND, kSave, 0);
  CHECK(probe.saves == 3);
  CHECK(WindowText(status) ==
        L"保存失败：cannot write settings file（保留上一次有效设置）");
  CHECK(probe.pending_queries == queries_before);

  // 5. A host that cannot report pending sessions keeps the generic line.
  probe.save_ok = true;
  host.pending_settings_sessions = nullptr;
  SendMessageW(window, WM_COMMAND, kSave, 0);
  CHECK(probe.saves == 4);
  CHECK(WindowText(status) ==
        L"已保存。已打开窗口的下一次输入生效；正在编辑的组合按原设置完成。");

  // PLAN-029: the independent learning opt-in is loaded and saved separately
  // from both the programmer preset and the existing English window switch.
  SendMessageW(vocabulary, BM_CLICK, 0, 0);
  CHECK(SendMessageW(vocabulary, BM_GETCHECK, 0, 0) == BST_UNCHECKED);
  SendMessageW(window, WM_COMMAND, kSave, 0);
  CHECK(probe.saves == 5);
  CHECK(probe.saved.programming_vocabulary_learning == false);
  CHECK(probe.saved.traditional && probe.saved.programmer_mode);
  CHECK(probe.saved.english_candidates == probe.current.english_candidates);

  autoime::CloseDialogs();
  DestroyWindow(owner_window);
}

// Test the real inherited mapping without accessing a microphone or model.
int SimulateVoice(HANDLE mapping) {
  auto* channel = static_cast<voice::Channel*>(
      MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(voice::Channel)));
  if (!channel) return voice::kInvalid;
  wchar_t fail_mode[32]{};
  const DWORD fn = GetEnvironmentVariableW(L"AUTOIME_VOICE_SIM_FAIL", fail_mode, ARRAYSIZE(fail_mode));
  if (channel->enable_stream || (fn > 0 && fn < ARRAYSIZE(fail_mode)))
    return RunSimulatedVoiceChild(mapping, channel, channel->enable_stream != 0, fail_mode);
  InterlockedExchange(&channel->recording, 1);
  const DWORD start = GetTickCount();
  while (!channel->stop && GetTickCount() - start < 3000) Sleep(5);
  if (!channel->stop) return voice::kInvalid;
  InterlockedExchange(&channel->recording, 0);
  strcpy_s(channel->text, "你好，AutoInput。");
  UnmapViewOfFile(channel);
  CloseHandle(mapping);
  return voice::kOk;
}

void CaseVoicePanel() {
  using State = autoime::VoicePanel::State;
  g_hInst = GetModuleHandleW(nullptr);
  CandidateWindow window;
  auto& voice = window.voice();
  voice.Show({});
  CHECK(voice.state() == State::Error);
  voice.Hide();
  CHECK(!voice.visible() && voice.text().empty());
  CHECK(window.EnsureCreated(nullptr));
  RimeEngine::Snapshot snap;
  snap.candidates = {L"你好"};
  snap.version = 101;
  snap.preedit_utf16 = L"ni hao";
  const RECT caret{70, 70, 72, 90};
  const HWND focus = GetFocus();
  window.SetVoiceHandler([&](uint64_t version) {
    CHECK(version == snap.version);
    if (voice.visible()) voice.Stop();
    else CHECK(window.OpenPanel(PanelKind::Voice, nullptr, caret));
  });
  window.Show(snap, caret);
  auto mic = [&] {
    const RECT& r = window.layout().voice_button;
    CHECK(!IsRectEmpty(&r) && r.right == window.layout().segment_button.left);
    const auto pt = MAKELPARAM((r.left+r.right)/2, (r.top+r.bottom)/2);
    SendMessageW(window.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, pt);
    SendMessageW(window.hwnd(), WM_LBUTTONUP, 0, pt);
  };
  const DWORD start = GetTickCount();
  auto await_state = [&](State expected) {
    while (voice.state() != expected && voice.state() != State::Error &&
           GetTickCount() - start < 4000) {
      voice.Poll();
      Sleep(5);
    }
    CHECK(voice.state() == expected);
  };
  mic();
  await_state(State::Recording);
  mic();
  CHECK(voice.state() == State::Decoding);
  await_state(State::Preview);
  CHECK(voice.text() == L"你好，AutoInput。" && GetFocus() == focus);
  UpdateWindow(window.hwnd());
  window.ClosePanel(true);
  CHECK(voice.text().empty() && window.visible() && window.version() == 101);
  mic();
  await_state(State::Recording);
  CHECK(window.OpenEmoji(nullptr, caret, {}));
  CHECK(!voice.visible() && voice.text().empty() && window.emoji().visible());
  window.ClosePanel(true);
  CHECK(window.visible() && window.version() == 101 && GetFocus() == focus);
  mic();
  window.Hide();
  CHECK(!voice.visible() && !window.visible());
}

void CaseGrammarPackDeploymentFallback() {
  const std::string root = TempDirUtf8() + "autoime-grammar-pack-" +
      std::to_string(GetCurrentProcessId()) + "-" +
      std::to_string(GetTickCount64());
  const std::string res = root + "\\resources";
  const std::string user = root + "\\profile";
  const std::string res_lua = res + "\\lua";
  CreateDirectoryW(U8ToWide(root).c_str(), nullptr);
  CreateDirectoryW(U8ToWide(res).c_str(), nullptr);
  CreateDirectoryW(U8ToWide(res_lua).c_str(), nullptr);
  const std::string shipped = ResourcesDirUtf8();
  WIN32_FIND_DATAW fd{};
  HANDLE find = FindFirstFileW(U8ToWide(shipped + "\\*").c_str(), &fd);
  if (find != INVALID_HANDLE_VALUE) {
    do {
      if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
        continue;
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
      const std::string name = WideToU8(fd.cFileName);
      CopyFileW(U8ToWide(shipped + "\\" + name).c_str(),
                U8ToWide(res + "\\" + name).c_str(), FALSE);
    } while (FindNextFileW(find, &fd));
    FindClose(find);
  }
  CopyFileW(U8ToWide(shipped + "\\lua\\autoime_segment.lua").c_str(),
            U8ToWide(res + "\\lua\\autoime_segment.lua").c_str(), FALSE);

  std::string body = "Rime::Grammar/1.0";
  for (int i = 0; i < 4096 - 17; ++i) body.push_back(char('A' + (i % 23)));
  const std::string model = root + "\\synthetic.gram";
  WriteTextFile(model, body);
  const std::string manifest =
      "{\n"
      "  \"language\": \"wanxiang-lts-zh-hans\",\n"
      "  \"file_name\": \"wanxiang-lts-zh-hans.gram\",\n"
      "  \"bytes\": 4096,\n"
      "  \"sha256\": \"09CEBB30AC4D04C5144390AF0FC00C6E7034928D2D776E10CF30EC4F3470CB95\",\n"
      "  \"collocation_max_length\": 6,\n"
      "  \"collocation_min_length\": 2,\n"
      "  \"collocation_penalty\": -14,\n"
      "  \"non_collocation_penalty\": -6,\n"
      "  \"weak_collocation_penalty\": -100,\n"
      "  \"rear_penalty\": -18\n"
      "}\n";
  const std::string manifest_path = res + "\\grammar-model.json";
  WriteTextFile(manifest_path, manifest);

  std::string stem = model;
  for (char& c : stem) if (c == '\\') c = '/';
  stem.resize(stem.size() - 5);  // drop ".gram"

  EnvOverride en("AUTOIME_GRAMMAR_ENABLE", "1");
  EnvOverride mp("AUTOIME_GRAMMAR_MODEL", model);

  const deployment::GrammarPackStatus ready =
      deployment::InspectGrammarPack(res, model, true);
  CHECK(ready.state == deployment::GrammarPackState::kReady);
  CHECK(ready.yaml_content.find("language: \"" + stem + "\"") != std::string::npos);

  const deployment::Status st1 = deployment::Prepare(res, user);
  const std::string grammar_yaml = user + "\\autoime_grammar.yaml";
  CHECK(st1.ok && st1.copied && st1.grammar_state == std::string("ready"));
  CHECK(ExistsUtf8(grammar_yaml) &&
        ReadFileUtf8(grammar_yaml).find(stem) != std::string::npos);
  deployment::Commit(user);

  en.Set("0");
  const deployment::Status st2 = deployment::Prepare(res, user);
  CHECK(st2.ok && st2.copied && st2.grammar_state == std::string("disabled"));
  CHECK(!ExistsUtf8(grammar_yaml) && st2.version != st1.version);

  std::string detail;
  CHECK(deployment::Rollback(user, &detail));
  CHECK(ExistsUtf8(grammar_yaml) &&
        ReadFileUtf8(grammar_yaml).find(stem) != std::string::npos);

  en.Set("1");
  mp.Set(model);
  const deployment::Status st_reen = deployment::Prepare(res, user);
  CHECK(st_reen.ok && st_reen.grammar_state == std::string("ready"));
  deployment::Commit(user);

  en.Set("");
  mp.Set("");
  const deployment::Status st_on_persist = deployment::Prepare(res, user);
  CHECK(st_on_persist.ok && st_on_persist.unchanged &&
        st_on_persist.grammar_state == std::string("ready"));
  CHECK(ExistsUtf8(grammar_yaml));

  const auto missing = deployment::InspectGrammarPack(
      res, user + "\\no-such-model.gram", true);
  CHECK(missing.state == deployment::GrammarPackState::kMissing);
  mp.Set(user + "\\no-such-model.gram");
  const deployment::Status st4 = deployment::Prepare(res, user);
  CHECK(st4.ok && st4.grammar_state == std::string("missing"));
  CHECK(!ExistsUtf8(grammar_yaml));
  CHECK(deployment::Rollback(user, &detail) && ExistsUtf8(grammar_yaml));

  en.Set("1");
  mp.Set(model);
  std::string bad_magic = body;
  bad_magic[0] = 'X';
  WriteTextFile(model, bad_magic);
  const auto bad_fmt = deployment::InspectGrammarPack(res, model, true);
  CHECK(bad_fmt.state == deployment::GrammarPackState::kCorrupt &&
        bad_fmt.detail == "model-format-mismatch");

  WriteTextFile(model, body.substr(0, 512));
  const auto bad_size = deployment::InspectGrammarPack(res, model, true);
  CHECK(bad_size.state == deployment::GrammarPackState::kCorrupt &&
        bad_size.detail == "model-size-mismatch");

  std::string bad_hash = body;
  bad_hash[100] = bad_hash[100] == 'A' ? 'B' : 'A';
  WriteTextFile(model, bad_hash);
  const auto hash_mismatch = deployment::InspectGrammarPack(res, model, true);
  CHECK(hash_mismatch.state == deployment::GrammarPackState::kCorrupt &&
        hash_mismatch.detail == "model-sha256-mismatch");
  const deployment::Status st5 = deployment::Prepare(res, user);
  CHECK(st5.ok && st5.grammar_state == std::string("corrupt"));
  CHECK(!ExistsUtf8(grammar_yaml));
  deployment::Commit(user);

  en.Set("");
  mp.Set("");
  const deployment::Status st_corrupt_committed = deployment::Prepare(res, user);
  CHECK(st_corrupt_committed.ok &&
        st_corrupt_committed.grammar_state == std::string("corrupt"));
  CHECK(!ExistsUtf8(grammar_yaml));

  WriteTextFile(model, body);
  const deployment::Status st_recovered = deployment::Prepare(res, user);
  CHECK(st_recovered.ok && st_recovered.copied &&
        st_recovered.grammar_state == std::string("ready"));
  deployment::Commit(user);
  CHECK(ExistsUtf8(grammar_yaml));

  en.Set("0");
  mp.Set(model);
  const deployment::Status st_off = deployment::Prepare(res, user);
  CHECK(st_off.ok && st_off.grammar_state == std::string("disabled"));
  deployment::Commit(user);
  en.Set("");
  mp.Set("");
  const deployment::Status st_off_persist = deployment::Prepare(res, user);
  CHECK(st_off_persist.ok && st_off_persist.unchanged &&
        st_off_persist.grammar_state == std::string("disabled"));
  CHECK(!ExistsUtf8(grammar_yaml));

  DeleteFileW(U8ToWide(manifest_path).c_str());
  const auto no_manifest = deployment::InspectGrammarPack(res, model, true);
  CHECK(no_manifest.state == deployment::GrammarPackState::kUnsupported &&
        no_manifest.detail == "manifest-missing");
  WriteTextFile(manifest_path, manifest);

  const auto real_manifest_missing_model =
      deployment::InspectGrammarPack(shipped, user + "\\absent.gram", true);
  CHECK(real_manifest_missing_model.state ==
        deployment::GrammarPackState::kMissing);

  RemoveTreeUtf8(root);
  CHECK(!ExistsUtf8(root));
}

}  // namespace

int TestAiActionsFixture(int* checks);
int TestAiRoutingFixture(int* checks);
int TestAiCommitFixture(int* checks);
int TestVoiceStreamFixture(int* checks);
int TestVoiceCleanupFixture(int* checks);
int TestLookupSelectionFixture(int* checks);
int TestLookupContractFixture(int* checks);
int TestLookupBridgeFixture(int* checks);
int TestLookupStaleFixture(int* checks);
int TestNeuralRankIdentityFixture(int* checks);
int TestNeuralRankStaleFixture(int* checks);
int RunNeuralOwnerFaultForScript(const std::string& kind);
int RunNeuralOwnerLatencyForScript();
int RunNeuralShutdownOwnerForScript(const std::string& instance);

namespace {
void CaseNeuralRankIdentityWrap() {
  const int fails = TestNeuralRankIdentityFixture(&g_checks);
  g_failures += fails;
}
void CaseNeuralRankStaleWrap() {
  const int fails = TestNeuralRankStaleFixture(&g_checks);
  g_failures += fails;
}
}  // namespace

std::string AiFixtureResourcesDir() { return ResourcesDirUtf8(); }
std::string AiFixtureExeDir() { return ExeDir(); }
std::string AiFixtureCloneProfile(const char* tag) { return CloneCompiledProfile(tag); }
void AiFixtureRemoveTree(const std::string& path) { RemoveTreeUtf8(path); }
void AiFixtureCopyTree(const std::string& src, const std::string& dst) {
  CopyTreeUtf8(src, dst);
}

namespace {

void CaseAiActions() {
  const int fails = TestAiActionsFixture(&g_checks);
  g_failures += fails;
}
void CaseAiRouting() {
  const int fails = TestAiRoutingFixture(&g_checks);
  g_failures += fails;
}
void CaseAiCommit() {
  const int fails = TestAiCommitFixture(&g_checks);
  g_failures += fails;
}
void CaseVoiceStream() {
  const int fails = TestVoiceStreamFixture(&g_checks);
  g_failures += fails;
}
void CaseVoiceCleanup() {
  const int fails = TestVoiceCleanupFixture(&g_checks);
  g_failures += fails;
}
void CaseLookupSelection() {
  const int fails = TestLookupSelectionFixture(&g_checks);
  g_failures += fails;
}
void CaseLookupContract() {
  const int fails = TestLookupContractFixture(&g_checks);
  g_failures += fails;
}
void CaseLookupBridge() {
  const int fails = TestLookupBridgeFixture(&g_checks);
  g_failures += fails;
}
void CaseLookupStale() {
  const int fails = TestLookupStaleFixture(&g_checks);
  g_failures += fails;
}

struct CaseEntry {
  const char* name;
  void (*run)();
};

}  // namespace

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  if (__argc == 3 && strcmp(__argv[1], "--neural-fault") == 0) {
    return RunNeuralOwnerFaultForScript(__argv[2]);
  }
  if (__argc == 2 && strcmp(__argv[1], "--neural-owner-lat") == 0) {
    return RunNeuralOwnerLatencyForScript();
  }
  if (__argc == 3 && strcmp(__argv[1], "--neural-owner-shutdown") == 0) {
    return RunNeuralShutdownOwnerForScript(__argv[2]);
  }
  if (__argc == 3 && strcmp(__argv[1], "--capture") == 0)
    return SimulateVoice(reinterpret_cast<HANDLE>(_strtoui64(__argv[2], nullptr, 10)));
  SetConsoleOutputCP(CP_UTF8);
  // Final-review finding: cases that start a real owner inherited the real
  // user's settings file, so a profile with traditional=1 turned checks into
  // failures (and negatives vacuous). The fixture owns an isolated settings
  // file the same way it owns its temp rime profile.
  if (GetEnvironmentVariableW(L"AUTOIME_SETTINGS_FILE", nullptr, 0) == 0) {
    const std::string isolated = TempDirUtf8() + "autoime-fixture-settings.ini";
    SetEnvironmentVariableW(L"AUTOIME_SETTINGS_FILE", U8ToWide(isolated).c_str());
  }
  const CaseEntry cases[] = {
      {"repeated_test", CaseRepeatedTestProcessesOnce},
      {"down_only", CaseDownOnlyProcessesOnce},
      {"auto_repeat", CaseAutoRepeatProcessesEachPress},
      {"stale_focus", CaseStaleFocusCallbackDropped},
      {"shortcuts", CaseShortcutsStayWithHost},
      {"shift_click", CaseShiftClickTogglesMode},
      {"shift_click_cancel", CaseShiftClickCancelsComposition},
      {"sensitive_unready", CaseSensitiveAndUnreadyPassThrough},
      {"ascii_mode", CaseAsciiModeTypesDirectly},
      {"idle_keys", CaseIdleKeysStayWithHost},
      {"composing_keys", CaseComposingKeysAreConsumed},
      {"punctuation", CasePunctuationFollowsMode},
      {"contextual_decimal_point", CaseContextualDecimalPoint},
      {"keysym_mapping", CaseGeneratedKeysymMapping},
      {"shift_symbol_mapping", CaseShiftSymbolMapping},
      {"shift_symbol_routing", CaseShiftSymbolRouting},
      {"shift_test_only_no_toggle", CaseShiftTestOnlyDoesNotToggleMode},
      {"cuas_shift_test_only_toggle", CaseCuasShiftTestOnlySequenceTogglesOnce},
      {"shift_symbols_real_engine", CaseShiftSymbolsRealEngine},
      {"composition_plan", CaseCompositionApplyPlan},
      {"voice_panel", CaseVoicePanel},
      {"emoji_conversion", CaseEmojiConversionKeepsPrefixAndSuffix},
      {"emoji_panel_catalog_keys", CaseEmojiPanelCatalogAndKeys},
      {"offset_mapping", CaseOffsetMapping},
      {"candidate_layout_horizontal", CaseCandidateLayoutHorizontal},
      {"english_prefix_lookup", CaseEnglishPrefixAndLookup},
      {"english_initials_records", CaseEnglishInitialsAndRecords},
      {"english_phrase_profile", CaseEnglishPhraseProfile},
      {"english_phrase_manager", CaseEnglishPhraseManager},
      {"english_owner_candidates", CaseEnglishOwnerCandidates},
      {"programming_vocabulary_owner_pipe",
       CaseProgrammingVocabularyOwnerPipe},
      {"programming_vocabulary_profile",
       CaseProgrammingVocabularyProfile},
      {"programming_vocabulary_legacy_gate", CaseVocabularyLegacyOwnerGate},
      {"programming_vocabulary_contract", CaseProgrammingVocabularyContract},
      {"programming_vocabulary_store", CaseProgrammingVocabularyStore},
      {"vocabulary_learning_state", CaseVocabularyLearningState},
      {"candidate_layout_wrap_narrow", CaseCandidateLayoutWrapNarrow},
      {"candidate_click_version", CaseCandidateClickVersionGuard},
      {"candidate_metrics_dpi", CaseCandidateMetricsScaleWithDpi},
      {"candidate_digit_selection", CaseCandidateDigitSelection},
      {"candidate_window_render_click", CaseCandidateWindowRenderAndClick},
      {"stroke_panel", [] { g_failures += TestStrokePanel(&g_checks); }},
      {"stroke_edit", [] { g_failures += TestStrokeEditFixture(&g_checks); }},
      {"symbol_panel_catalog_keys", CaseSymbolPanelCatalogAndKeys},
      {"symbol_panel_window_render_click", CaseSymbolPanelWindowRenderAndClick},
      {"remote_engine_session", CaseRemoteEngineSession},
      {"supplement_learning_shared_db", CaseSupplementLearningSharedDb},
      {"diagnostics_payload_free", CaseDiagnosticsArePayloadFree},
      {"phrase_rollback_retains_recovery", CasePhraseRollbackRetainsRecovery},
      // PLAN-003 / PLAN-004
      {"user_settings_store", CaseUserSettingsStore},
      {"programmer_mode_punctuation", CaseProgrammerModePunctuation},
      {"personal_reading_source", CasePersonalReadingSource},
      {"personal_lexicon_file", CasePersonalLexiconFile},
      {"personal_transaction_engine", CasePersonalTransactionEngine},
      {"engine_declined_punctuation", CaseEngineDeclinedPunctuationPasses},
      {"english_punctuation_real_engine", CaseEnglishPunctuationRealEngine},
      {"segment_selection_real_engine", CaseSegmentSelectionRealEngine},
      {"tsf_segment_commit", CaseTsfSegmentCommit},
      {"segment_pipe_binding", CaseSegmentPipeBinding},
      {"segment_invalid_binding", CaseSegmentInvalidBinding},
      {"segment_learning_reopen", CaseSegmentLearningReopen},
      {"settings_window_load_error", CaseSettingsWindowLoadError},
      {"personal_transaction_rollback", CasePersonalTransactionRollback},
      {"personal_transaction_restore", CasePersonalTransactionRestore},
      {"personal_headless_local", CasePersonalHeadlessLocal},
      {"personal_headless_owner", CasePersonalHeadlessOwner},
      {"personal_live_recovery", CasePersonalLiveRecovery},
      {"settings_owner_pipe", CaseSettingsOwnerPipe},
      {"owner_start_failure_logged", CaseOwnerStartFailureLogged},
      {"personal_build_stamp", CasePersonalBuildStamp},
      {"personal_build_stamp_upgrade", CasePersonalBuildStampUpgrade},
      {"tray_first_run_hint", CaseTrayFirstRunHint},
      {"quickadd_window_save", CaseQuickAddWindowSave},
      {"grammar_pack_deployment_fallback", CaseGrammarPackDeploymentFallback},
      {"ai_actions", CaseAiActions},
      {"ai_routing", CaseAiRouting},
      {"ai_commit", CaseAiCommit},
      {"voice_stream", CaseVoiceStream},
      {"voice_cleanup", CaseVoiceCleanup},
      {"lookup_selection", CaseLookupSelection},
      {"lookup_contract", CaseLookupContract},
      {"lookup_bridge", CaseLookupBridge},
      {"lookup_stale", CaseLookupStale},
      {"neural_rank_identity", CaseNeuralRankIdentityWrap},
      {"neural_rank_stale", CaseNeuralRankStaleWrap},
  };
  // Optional subset: `autoime_fixture.exe case_a case_b` (default: all).
  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  long long total_us = 0;
  for (const CaseEntry& entry : cases) {
    bool selected = argc <= 1;
    for (int i = 1; i < argc && !selected; ++i) {
      std::string name;
      for (const wchar_t* p = argv[i]; *p; ++p) name += static_cast<char>(*p);
      selected = name == entry.name;
    }
    if (!selected) continue;
    const bool uses_precompiled_profile = entry.run == CaseSegmentSelectionRealEngine ||
        entry.run == CaseTsfSegmentCommit || entry.run == CaseSegmentLearningReopen ||
        entry.run == CaseEnglishOwnerCandidates || entry.run == CaseAiActions ||
        entry.run == CaseAiCommit || entry.run == CaseProgrammingVocabularyOwnerPipe ||
        strcmp(entry.name, "stroke_edit") == 0 ||
        strcmp(entry.name, "neural_rank_identity") == 0 ||
        strcmp(entry.name, "neural_rank_stale") == 0;
    if (uses_precompiled_profile && g_profile_base.empty()) {
      const long long start = NowUs();
      const bool prepared = EnsureProfileBase();
      std::printf("PREPARE compiled_profile_base ms=%.3f ok=%d\n",
                  (NowUs() - start) / 1000.0, prepared ? 1 : 0);
      if (!prepared) return 5;
    }
    const int before = g_failures;
    const long long start = NowUs();
    entry.run();
    const long long elapsed = NowUs() - start;
    total_us += elapsed;
    std::printf("CASE %s ms=%.3f failures=%d\n", entry.name,
                elapsed / 1000.0, g_failures - before);
  }

  ReleaseProfileBase();
  std::printf("SUMMARY {\"fixture\": \"key_router\", \"cases\": %zu, "
              "\"checks\": %d, \"failures\": %d, \"total_ms\": %.3f}\n",
              sizeof(cases) / sizeof(cases[0]), g_checks, g_failures,
              total_us / 1000.0);
  return g_failures == 0 ? 0 : 5;
}
