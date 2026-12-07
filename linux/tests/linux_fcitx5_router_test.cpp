// AutoInput Linux - XKB key router unit tests (PLAN-022 V-01).
#include <cstdio>
#include <cstdlib>

#include "xkb_key_router.h"

#define REQUIRE(cond)                                                          \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "REQUIRE failed at %s:%d: %s\n", __FILE__,          \
                   __LINE__, #cond);                                           \
      std::abort();                                                            \
    }                                                                          \
  } while (0)

namespace {

using autoime::linux_fcitx5::RouteAction;
using autoime::linux_fcitx5::RouteInput;
using autoime::linux_fcitx5::XkbKeyRouter;

void TestShiftTapAndRepeat() {
  XkbKeyRouter router;

  // Normal single Shift tap toggles ASCII mode on release.
  RouteInput p{};
  p.keysym = 0xffe1;
  p.engine_ready = true;
  REQUIRE(router.Route(p).action == RouteAction::kPassThrough);
  // Key repeat while held must not break or re-arm twice.
  REQUIRE(router.Route(p).action == RouteAction::kPassThrough);
  RouteInput r = p;
  r.is_release = true;
  REQUIRE(router.Route(r).action == RouteAction::kToggleAsciiMode);

  // Shift + A must NOT toggle ASCII mode on Shift release.
  REQUIRE(router.Route(p).action == RouteAction::kPassThrough);
  RouteInput shift_a{};
  shift_a.keysym = 'A';
  shift_a.shift = true;
  shift_a.engine_ready = true;
  auto dec = router.Route(shift_a);
  REQUIRE(dec.action == RouteAction::kForwardToEngine);
  REQUIRE(dec.keysym == 'A' && dec.rime_modifiers == 1);
  REQUIRE(router.Route(r).action == RouteAction::kPassThrough);

  std::printf("[PASS] V-01 Shift tap & repeat\n");
}

void TestProgrammerModeAndShortcuts() {
  XkbKeyRouter router;
  const char literal[] = "/?-_[]{}|\\<>";
  for (size_t i = 0; literal[i]; ++i) {
    RouteInput in{};
    in.keysym = static_cast<unsigned char>(literal[i]);
    in.engine_ready = true;
    in.programmer_mode = true;
    REQUIRE(router.Route(in).action == RouteAction::kPassThrough);
  }

  // Programmer mode OFF sends '/' to engine.
  RouteInput slash_off{};
  slash_off.keysym = '/';
  slash_off.engine_ready = true;
  slash_off.programmer_mode = false;
  REQUIRE(router.Route(slash_off).action == RouteAction::kForwardToEngine);

  // Ctrl/Alt/Super shortcuts always pass through even while composing.
  RouteInput ctrl_c{};
  ctrl_c.keysym = 'c';
  ctrl_c.ctrl = true;
  ctrl_c.composing = true;
  ctrl_c.engine_ready = true;
  REQUIRE(router.Route(ctrl_c).action == RouteAction::kPassThrough);

  // Sensitive / Password / !engine_ready always pass through.
  RouteInput pwd{};
  pwd.keysym = 'a';
  pwd.sensitive = true;
  pwd.engine_ready = true;
  REQUIRE(router.Route(pwd).action == RouteAction::kPassThrough);

  RouteInput dead{};
  dead.keysym = 'a';
  dead.engine_ready = false;
  REQUIRE(router.Route(dead).action == RouteAction::kPassThrough);

  std::printf("[PASS] V-01 Programmer mode, shortcuts & sensitive pass-through\n");
}

void TestCandidateDigitsAndSegment() {
  XkbKeyRouter router;

  // Visible candidate page digit selects directly (prevents SQ+1 merge).
  RouteInput d1{};
  d1.keysym = '1';
  d1.composing = true;
  d1.engine_ready = true;
  d1.has_candidates = true;
  d1.candidate_count = 3;
  auto dec = router.Route(d1);
  REQUIRE(dec.action == RouteAction::kSelectCandidate);
  REQUIRE(dec.candidate_index == 0);

  // Out-of-range digit forwards to engine.
  RouteInput d5 = d1;
  d5.keysym = '5';
  REQUIRE(router.Route(d5).action == RouteAction::kForwardToEngine);

  // Tab while composing toggles segment.
  RouteInput tab{};
  tab.keysym = 0xff09;
  tab.composing = true;
  tab.engine_ready = true;
  REQUIRE(router.Route(tab).action == RouteAction::kToggleSegment);

  // '|' toggles segment even if frontend normalized away Shift modifier.
  RouteInput bar{};
  bar.keysym = '|';
  bar.shift = false;
  bar.composing = true;
  bar.engine_ready = true;
  REQUIRE(router.Route(bar).action == RouteAction::kToggleSegment);

  std::printf("[PASS] V-01 Visible-page digit select & segment toggle\n");
}

}  // namespace

int main() {
  TestShiftTapAndRepeat();
  TestProgrammerModeAndShortcuts();
  TestCandidateDigitsAndSegment();
  return 0;
}
