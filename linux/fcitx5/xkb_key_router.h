// AutoInput Linux - XKB key routing state machine for Fcitx 5 (PLAN-022 T-01).
#ifndef AUTOIME_LINUX_FCITX5_XKB_KEY_ROUTER_H_
#define AUTOIME_LINUX_FCITX5_XKB_KEY_ROUTER_H_

#include <cstdint>

namespace autoime {
namespace linux_fcitx5 {

struct RouteInput {
  uint32_t keysym = 0;
  bool is_release = false;
  bool shift = false;
  bool ctrl = false;
  bool alt = false;
  bool super = false;
  bool composing = false;
  bool ascii_mode = false;
  bool sensitive = false;
  bool engine_ready = false;
  bool programmer_mode = true;
  bool has_candidates = false;
  int candidate_count = 0;
};

enum class RouteAction {
  kPassThrough = 0,
  kToggleAsciiMode,
  kSelectCandidate,
  kToggleSegment,
  kForwardToEngine,
};

struct RouteDecision {
  RouteAction action = RouteAction::kPassThrough;
  int candidate_index = -1;
  int keysym = 0;
  int rime_modifiers = 0;
};

class XkbKeyRouter {
 public:
  RouteDecision Route(const RouteInput& in);
  void Reset();

 private:
  bool shift_down_alone_ = false;
  bool shift_held_ = false;
};

bool IsProgrammerLiteralKey(uint32_t keysym);

}  // namespace linux_fcitx5
}  // namespace autoime

#endif  // AUTOIME_LINUX_FCITX5_XKB_KEY_ROUTER_H_
