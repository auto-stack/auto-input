// AutoIME - key routing state machine implementation (PLAN-070 T-01).
#include "key_router.h"

#include "diag.h"

namespace {

bool SameModifiers(const KeyModifiers& a, const KeyModifiers& b) {
  return a.shift == b.shift && a.ctrl == b.ctrl && a.alt == b.alt &&
         a.win == b.win;
}

bool IsLetter(WPARAM vk) { return vk >= 'A' && vk <= 'Z'; }
bool IsDigit(WPARAM vk) { return vk >= '0' && vk <= '9'; }

bool IsPunctuation(WPARAM vk) {
  switch (vk) {
    case VK_OEM_1:
    case VK_OEM_PLUS:
    case VK_OEM_COMMA:
    case VK_OEM_MINUS:
    case VK_OEM_PERIOD:
    case VK_OEM_2:
    case VK_OEM_3:
    case VK_OEM_4:
    case VK_OEM_5:
    case VK_OEM_6:
    case VK_OEM_7:
      return true;
    default:
      return false;
  }
}

// Keys a composition consumes: edit, navigate and commit while composing.
bool IsComposingKey(WPARAM vk) {
  switch (vk) {
    case VK_SPACE:
    case VK_BACK:
    case VK_ESCAPE:
    case VK_RETURN:
    case VK_DELETE:
    case VK_HOME:
    case VK_END:
    case VK_LEFT:
    case VK_UP:
    case VK_RIGHT:
    case VK_DOWN:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_TAB:
      return true;
    default:
      return false;
  }
}

// PLAN-004 programmer punctuation set: the keys whose ASCII form the user asked
// for while typing Chinese. Brackets and the angle brackets are reached with
// Shift on a US layout; unshifted `,` and `.` keep the Chinese forms (and the
// decimal-point rule), so only the shifted forms of those two join the set.
bool IsProgrammerLiteral(WPARAM vk, bool shift) {
  switch (vk) {
    case VK_OEM_2:      // / ?
    case VK_OEM_MINUS:  // - _
    case VK_OEM_4:      // [ {
    case VK_OEM_5:      // \ |
    case VK_OEM_6:      // ] }
      return true;
    case VK_OEM_COMMA:   // < (Shift+,)
    case VK_OEM_PERIOD:  // > (Shift+.)
      return shift;
    default:
      return false;
  }
}

// The routes whose key is punctuation (a punctuation VK or a number-row
// symbol). Only these are handed back when the engine declines them; an
// unanswered space, Return or Backspace stays with the IME (PLAN-004 F1/F6).
bool EngineMayDeclinePunctuation(RouteReason reason, const KeyEvent& key) {
  if (reason == RouteReason::kEatPunctuation ||
      (reason == RouteReason::kEatSupplemental && key.vk == VK_OEM_MINUS))
    return true;
  if (reason != RouteReason::kEatComposingKey) return false;
  return IsPunctuation(key.vk) || (IsDigit(key.vk) && key.mods.shift);
}

}  // namespace

int RimeModifierMask(const KeyModifiers& mods) {
  // librime RimeModifier bits: shift=1, lock=2, control=4, alt=8, super=16.
  int mask = 0;
  if (mods.shift) mask |= 1;
  if (mods.ctrl) mask |= 4;
  if (mods.alt) mask |= 8;
  if (mods.win) mask |= 16;
  return mask;
}

int KeysymForVk(WPARAM vk, bool shift) {
  const DWORD v = static_cast<DWORD>(vk);
  if (v >= 'A' && v <= 'Z')
    return shift ? static_cast<int>(v) : static_cast<int>(v + 0x20);
  switch (v) {
    case VK_SPACE: return 0x0020;
    case VK_BACK: return 0xff08;
    case VK_ESCAPE: return 0xff1b;
    case VK_RETURN: return 0xff0d;
    case VK_TAB: return 0xff09;
    case VK_DELETE: return 0xffff;
    case VK_HOME: return 0xff50;
    case VK_LEFT: return 0xff51;
    case VK_UP: return 0xff52;
    case VK_RIGHT: return 0xff53;
    case VK_DOWN: return 0xff54;
    case VK_PRIOR: return 0xff55;
    case VK_NEXT: return 0xff56;
    case VK_END: return 0xff57;
    default: break;
  }
  // PLAN-073 T-07: Shift must produce the character the user sees. Rime's
  // punctuator maps keysyms by character, not by modifier, so passing the
  // unshifted ';' with the shift mask still commits '；' instead of '：'.
  // Number-row symbols are part of the same rule.
  if (v >= '0' && v <= '9') {
    static const char kShiftedDigits[] = ")!@#$%^&*(";
    return shift ? static_cast<int>(kShiftedDigits[v - '0'])
                 : static_cast<int>(v);
  }
  switch (v) {
    case VK_OEM_1: return shift ? ':' : ';';
    case VK_OEM_PLUS: return shift ? '+' : '=';
    case VK_OEM_COMMA: return shift ? '<' : ',';
    case VK_OEM_MINUS: return shift ? '_' : '-';
    case VK_OEM_PERIOD: return shift ? '>' : '.';
    case VK_OEM_2: return shift ? '?' : '/';
    case VK_OEM_3: return shift ? '~' : '`';
    case VK_OEM_4: return shift ? '{' : '[';
    case VK_OEM_5: return shift ? '|' : '\\';
    case VK_OEM_6: return shift ? '}' : ']';
    case VK_OEM_7: return shift ? '"' : '\'';
    default: return 0;
  }
}

RouteDecision KeyRouter::Decide(const KeyEvent& key,
                                uint64_t generation) const {
  RouteDecision d;
  if (!target_) return d;
  if (generation != generation_) {
    d.reason = RouteReason::kPassStaleContext;
    return d;
  }
  // Without an engine the IME is transparent: the host keeps every key.
  if (!target_->EngineReady()) {
    d.reason = RouteReason::kPassIdle;
    return d;
  }
  if (target_->Sensitive()) {
    d.reason = RouteReason::kPassSensitive;
    return d;
  }
  // Host shortcuts keep ownership; this is also what preserves AltGr input
  // (Windows delivers those characters through the host's WM_CHAR path).
  if (key.mods.ctrl || key.mods.alt || key.mods.win) {
    d.reason = RouteReason::kPassShortcut;
    return d;
  }
  if (key.vk == VK_SHIFT) {
    d.reason = RouteReason::kPassShift;
    return d;
  }
  const int keysym = KeysymForVk(key.vk, key.mods.shift);
  if (keysym == 0) {
    d.reason = RouteReason::kPassUnmapped;
    return d;
  }
  const bool composing = target_->Composing();
  const bool ascii = target_->AsciiMode();
  d.keysym = keysym;
  d.rime_modifiers = RimeModifierMask(key.mods);

  if (!ascii && !composing && target_->IsSupplementalKey(keysym)) {
    d.eat = true;
    d.reason = RouteReason::kEatSupplemental;
    return d;
  }
  if (!ascii && !composing && target_->PassProgrammerFlag()) {
    d.reason = RouteReason::kPassProgrammerLiteral;
    return d;
  }

  if (IsLetter(key.vk)) {
    // English mode types directly; Chinese mode starts/extends a composition.
    if (ascii && !composing) {
      d.reason = RouteReason::kPassAsciiMode;
      return d;
    }
    d.eat = true;
    d.reason = RouteReason::kEatLetter;
    return d;
  }
  if (composing) {
    if (IsDigit(key.vk) || IsPunctuation(key.vk) || IsComposingKey(key.vk)) {
      d.eat = true;
      d.reason = RouteReason::kEatComposingKey;
      return d;
    }
    d.reason = RouteReason::kPassIdle;
    return d;
  }
  if (!ascii && keysym == '.' && target_->CaretFollowsDigit()) {
    d.reason = RouteReason::kPassDecimalPoint;
    return d;
  }
  // PLAN-004: with the programmer preset on, idle Chinese input keeps the ASCII
  // form of the listed keys and the host inserts the character itself.
  if (!ascii && target_->ProgrammerMode() && IsProgrammerLiteral(key.vk, key.mods.shift)) {
    d.reason = RouteReason::kPassProgrammerLiteral;
    return d;
  }
  // Idle Chinese mode: punctuation goes through the schema's punctuator so
  // "," becomes "，". Shift+digit is a number-row symbol (PLAN-073 T-07) and
  // must take the same path; the unshifted digit still belongs to the host.
  const bool number_row_symbol = IsDigit(key.vk) && key.mods.shift;
  if ((IsPunctuation(key.vk) || number_row_symbol) && !ascii) {
    d.eat = true;
    d.reason = RouteReason::kEatPunctuation;
    return d;
  }
  d.reason = RouteReason::kPassIdle;
  return d;
}

bool KeyRouter::MatchesPending(const KeyEvent& key,
                               uint64_t generation) const {
  return pending_.valid && pending_.generation == generation &&
         pending_.key.vk == key.vk && pending_.key.repeat == key.repeat &&
         SameModifiers(pending_.key.mods, key.mods);
}

RouteDecision KeyRouter::OnTestKeyDown(const KeyEvent& key,
                                       uint64_t generation) {
  if (!target_) return RouteDecision{};
  if (generation != generation_) {
    pending_.valid = false;
    RouteDecision d;
    d.reason = RouteReason::kPassStaleContext;
    return d;
  }
  if (key.vk == VK_SHIFT) {
    // CUAS/IMM32 hosts (e.g. winit/iced) skip OnKeyDown when OnTestKeyDown
    // returns *pfEaten=FALSE, so track initial Shift press here as well.
    if (!key.repeat && !shift_down_) {
      shift_down_ = true;
      shift_used_ = key.mods.ctrl || key.mods.alt || key.mods.win;
    } else if (key.mods.ctrl || key.mods.alt || key.mods.win) {
      shift_used_ = true;
    }
    RouteDecision d;
    d.reason = RouteReason::kPassShift;
    return d;
  }
  // PLAN-073 T-07: a host may consume the Test callback and never send the
  // matching KeyDown. Mark Shift as used here so its release is not misread as
  // a bare Shift click that toggles the input mode.
  if (shift_down_) shift_used_ = true;
  // A host can move the caret between two tests in the same context.
  if (key.vk != VK_OEM_PERIOD && key.vk != VK_OEM_MINUS && MatchesPending(key, generation))
    return pending_.decision;
  const RouteDecision d = Decide(key, generation);
  pending_.valid = true;
  pending_.key = key;
  pending_.generation = generation;
  pending_.decision = d;
  diag::Event("key", d.eat ? "test_eat" : "test_pass");
  return d;
}

RouteDecision KeyRouter::OnKeyDown(const KeyEvent& key, uint64_t generation) {
  if (!target_) return RouteDecision{};
  if (generation != generation_) {
    // A late callback from a previous focus generation must not touch the
    // document, and it must not reuse a decision made for the old generation.
    pending_.valid = false;
    RouteDecision d;
    d.reason = RouteReason::kPassStaleContext;
    diag::Event("key", "stale_dropped");
    return d;
  }
  if (key.vk == VK_SHIFT) {
    if (!shift_down_) {
      shift_down_ = true;
      shift_used_ = key.mods.ctrl || key.mods.alt || key.mods.win;
    } else if (key.mods.ctrl || key.mods.alt || key.mods.win) {
      // Ctrl/Alt/Win + Shift is a shortcut chord, never a mode click.
      shift_used_ = true;
    }
    RouteDecision d;
    d.reason = RouteReason::kPassShift;
    return d;
  }
  if (shift_down_) shift_used_ = true;
  if (key.repeat) diag::Count("key", "repeat", 1);

  RouteDecision d;
  if (MatchesPending(key, generation)) {
    d = pending_.decision;
    pending_.valid = false;
  } else {
    pending_.valid = false;
    d = Decide(key, generation);
  }
  if (d.eat) {
    const bool consumed = target_->ProcessKey(d.keysym, d.rime_modifiers);
    diag::Event("key", consumed ? "op" : "op_declined");
    // PLAN-004 F1: a punctuation key the engine declined - idle or over a
    // composition - was not written anywhere; hand it back so the host inserts
    // the character itself. Reporting it eaten dropped it (F1: `nihao;` lost
    // the `;`). F6: only a real engine answer counts. When the key was never
    // answered (no engine, lost owner, dead session) "not consumed" is a
    // failure, and handing the key back would silently type ASCII `,` `;` `/`
    // into a document configured for Chinese punctuation.
    if (!consumed && EngineMayDeclinePunctuation(d.reason, key) &&
        target_->EngineAnsweredLastKey()) {
      d.eat = false;
      d.reason = RouteReason::kPassEngineDeclined;
    }
  } else {
    diag::Event("key", "pass");
  }
  return d;
}

void KeyRouter::OnTestKeyUp(const KeyEvent& key, uint64_t generation) {
  OnKeyUp(key, generation);
}

void KeyRouter::OnKeyUp(const KeyEvent& key, uint64_t generation) {
  pending_.valid = false;
  if (key.vk != VK_SHIFT) return;
  const bool click = shift_down_ && !shift_used_ && generation == generation_;
  shift_down_ = false;
  shift_used_ = false;
  if (!click || !target_ || target_->Sensitive()) return;
  // An explicit mode switch cancels the live composition first.
  if (target_->Composing()) target_->CancelComposition();
  target_->ToggleMode();
  diag::Event("mode", "shift_click_toggle");
}

void KeyRouter::OnFocus(uint64_t generation, bool foreground) {
  if (generation > generation_) generation_ = generation;
  pending_.valid = false;
  shift_down_ = false;
  shift_used_ = false;
  diag::Event("focus", foreground ? "in" : "out");
}

void KeyRouter::Reset() {
  pending_.valid = false;
  shift_down_ = false;
  shift_used_ = false;
  diag::Event("router", "reset");
}
