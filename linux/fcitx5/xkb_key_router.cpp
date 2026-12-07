// AutoInput Linux - XKB key routing state machine implementation (PLAN-022 T-01).
#include "xkb_key_router.h"

namespace autoime {
namespace linux_fcitx5 {
namespace {

constexpr uint32_t kKeyShiftL = 0xffe1;
constexpr uint32_t kKeyShiftR = 0xffe2;
constexpr uint32_t kKeyTab = 0xff09;

bool IsShiftKey(uint32_t keysym) {
  return keysym == kKeyShiftL || keysym == kKeyShiftR;
}

bool IsAsciiLetter(uint32_t keysym) {
  return (keysym >= 'a' && keysym <= 'z') || (keysym >= 'A' && keysym <= 'Z');
}

bool IsPrintableAscii(uint32_t keysym) {
  return keysym > ' ' && keysym <= '~';
}

}  // namespace

bool IsProgrammerLiteralKey(uint32_t keysym) {
  switch (keysym) {
    case '/':
    case '?':
    case '-':
    case '_':
    case '[':
    case ']':
    case '{':
    case '}':
    case '\\':
    case '|':
    case '<':
    case '>':
      return true;
    default:
      return false;
  }
}

void XkbKeyRouter::Reset() {
  shift_down_alone_ = false;
  shift_held_ = false;
}

RouteDecision XkbKeyRouter::Route(const RouteInput& in) {
  RouteDecision out;
  if (in.sensitive || !in.engine_ready) {
    Reset();
    return out;
  }

  if (IsShiftKey(in.keysym)) {
    if (in.is_release) {
      const bool should_toggle = shift_down_alone_;
      shift_down_alone_ = false;
      shift_held_ = false;
      if (should_toggle && !in.ctrl && !in.alt && !in.super) {
        out.action = RouteAction::kToggleAsciiMode;
        return out;
      }
      return out;
    }
    if (in.ctrl || in.alt || in.super) {
      Reset();
      return out;
    }
    // Auto-repeat while Shift is already held must not re-arm tap toggle.
    if (!shift_held_) {
      shift_down_alone_ = true;
      shift_held_ = true;
    }
    return out;
  }

  if (!in.is_release) {
    shift_down_alone_ = false;
  }
  if (in.is_release) {
    return out;
  }

  if (in.ctrl || in.alt || in.super) {
    return out;
  }

  if (in.ascii_mode) {
    return out;
  }

  // Visible candidate page digits always select directly (prevents SQ+1 merge).
  if (in.has_candidates && in.candidate_count > 0 && !in.shift &&
      in.keysym >= '1' && in.keysym <= '9') {
    const int idx = static_cast<int>(in.keysym - '1');
    if (idx < in.candidate_count) {
      out.action = RouteAction::kSelectCandidate;
      out.candidate_index = idx;
      return out;
    }
  }

  const int rime_mods = in.shift ? 1 : 0;

  if (in.composing) {
    if ((in.keysym == kKeyTab && !in.shift) ||
        (in.keysym == '|' && in.shift)) {
      out.action = RouteAction::kToggleSegment;
      return out;
    }
    out.action = RouteAction::kForwardToEngine;
    out.keysym = static_cast<int>(in.keysym);
    out.rime_modifiers = rime_mods;
    return out;
  }

  // Idle Chinese input.
  if (IsAsciiLetter(in.keysym)) {
    out.action = RouteAction::kForwardToEngine;
    out.keysym = static_cast<int>(in.keysym);
    out.rime_modifiers = rime_mods;
    return out;
  }

  if (in.programmer_mode && IsProgrammerLiteralKey(in.keysym)) {
    return out;
  }

  if (IsPrintableAscii(in.keysym) && !(in.keysym >= '0' && in.keysym <= '9')) {
    out.action = RouteAction::kForwardToEngine;
    out.keysym = static_cast<int>(in.keysym);
    out.rime_modifiers = rime_mods;
    return out;
  }

  return out;
}

}  // namespace linux_fcitx5
}  // namespace autoime
