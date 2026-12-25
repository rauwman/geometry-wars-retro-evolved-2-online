// Connects the replay code to the game: pad reads, simulation steps, the reported score and the present interval.
#include <cstdlib>

#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "game_functions.h"
#include "game_menu.h"
#include "game_texts.h"
#include "guest_memory.h"
#include "live_answers.h"
#include "pads.h"
#include "replay_round.h"
#include "vibration.h"

namespace gw2 {
namespace {
bool Verifying() {
  static const bool on = [] { const char* t = std::getenv("GW2_REPLAY_VERIFY"); return t && *t; }();
  return on;
}
}  // namespace
bool ReplayRoundActive();
void CountSimulationTick();
}  // namespace gw2

// XInputGetState(user, state)
REX_EXTERN(__imp__sub_82094B60);
REX_HOOK_RAW(sub_82094B60) {
  const uint32_t user = ctx.r3.u32, state = ctx.r4.u32;
  if (auto* input = REX_INPUT()) gw2::pads::FindPlayerOne(*input);
  ctx.r3.u64 = gw2::pads::ControllerOf(user);
  __imp__sub_82094B60(ctx, base);
  const bool connected = ctx.r3.u32 == 0;
  if (gw2::menu::FilterGamePad(base, user, state, connected) && !connected) ctx.r3.u64 = 0;
  gw2::replay::ObserveGuestInput(ctx, base, user, state);
}

// XInputSetState(user, vibration)
REX_EXTERN(__imp__sub_82094B70);
REX_HOOK_RAW(sub_82094B70) {
  ctx.r3.u64 = gw2::pads::ControllerOf(ctx.r3.u32);
  __imp__sub_82094B70(ctx, base);
}

// One simulation step.
REX_EXTERN(__imp__sub_820366A0);
REX_HOOK_RAW(sub_820366A0) {
  gw2::CountSimulationTick();
  gw2::replay::OnSimulationTick(base);
  __imp__sub_820366A0(ctx, base);
  gw2::vibration::AfterStep(base);
}

// Present callback: bits 8-11 of the argument are the present interval. A replay check does not wait for the vblank.
REX_EXTERN(__imp__sub_820A1FA0);
REX_HOOK_RAW(sub_820A1FA0) {
  if (gw2::Verifying() && gw2::ReplayRoundActive()) ctx.r3.u64 = ctx.r3.u32 & 0xFFFFF0FFu;
  __imp__sub_820A1FA0(ctx, base);
}

// XSessionWriteStats(session, xuid, view count, XSESSION_VIEW_PROPERTIES*, overlapped)
REX_EXTERN(__imp__sub_820E88F8);
REX_HOOK_RAW(sub_820E88F8) {
  const uint64_t xuid = ctx.r4.u64;
  const uint32_t count = ctx.r5.u32, views = ctx.r6.u32;
  __imp__sub_820E88F8(ctx, base);
  REXLOG_INFO("Score write: {} view(s), result {}", count, ctx.r3.u32);
  for (uint32_t i = 0; views && i < count && i < 16; ++i) {
    const uint32_t view = views + 12 * i, properties = gw2::GetU32(base, view + 8);
    for (uint32_t j = 0, n = gw2::GetU32(base, view + 4); properties && j < n && j < 16; ++j) {
      const uint32_t p = properties + 24 * j;  // XUSER_PROPERTY: id, padding, XUSER_DATA (type at 8, value at 16)
      if (gw2::GetU32(base, p) != 0x20000001 || base[p + 8] != 2) continue;  // the score, a 64-bit integer
      const auto score = int64_t(gw2::GetU64(base, p + 16));
      REXLOG_INFO("  view {} property {:08X} = {}", gw2::GetU32(base, view), gw2::GetU32(base, p), score);
      if (gw2::replay::WritesBlocked()) {
        gw2::replay::OnPlaybackScore(gw2::GetU32(base, view), score);
      } else {
        gw2::live::OnScore(xuid, gw2::GetU32(base, view), score);
      }
    }
  }
}

// XUserWriteProfileSettings(user, count, settings, overlapped): the saved game. After watching a replay the call goes
// through with no settings: the game gets its answer and nothing is written.
REX_EXTERN(__imp__sub_820E8A20);
REX_HOOK_RAW(sub_820E8A20) {
  const bool writes = !gw2::replay::WritesBlocked();
  if (!writes) ctx.r4.u64 = 0;
  __imp__sub_820E8A20(ctx, base);
  if (writes) gw2::live::ProgressChanged();
}

// XUserWriteAchievements(count, achievements, overlapped): likewise, the replay may be somebody else's.
REX_EXTERN(__imp__sub_820954A0);
REX_HOOK_RAW(sub_820954A0) {
  if (gw2::replay::WritesBlocked()) ctx.r3.u64 = 0;
  __imp__sub_820954A0(ctx, base);
}

// XUserGetSigninState(user): the game reports scores only for a player who is signed in to Live (2, not 1 = locally).
REX_EXTERN(__imp__sub_820955C8);
REX_HOOK_RAW(sub_820955C8) {
  const uint32_t user = ctx.r3.u32;
  __imp__sub_820955C8(ctx, base);
  if (user == 0 && ctx.r3.u32 == 1) ctx.r3.u64 = 2;
}

// Reads the saved game, profile setting 0x63E83FFF. The read object holds its step at +36 and the results at +76. A
// console answers a setting that was never written with source 1 (default), and the game then starts a new save. The SDK
// answers 0 (no value), which the game takes for a missing memory unit: "unable to load your profile".
REX_EXTERN(__imp__sub_8207F5B8);
REX_HOOK_RAW(sub_8207F5B8) {
  constexpr uint32_t kSavedGame = 0x63E83FFF, kNoValue = 0, kDefault = 1;
  const uint32_t read = ctx.r3.u32;
  if (gw2::GetU32(base, read + 36) == 1) {
    const uint32_t results = gw2::GetU32(base, read + 76);
    if (results && gw2::GetU32(base, results) == 1) {
      const uint32_t setting = gw2::GetU32(base, results + 4);
      if (setting && gw2::GetU32(base, setting + 16) == kSavedGame) {
        const uint32_t source = gw2::GetU32(base, setting);
        REXLOG_INFO("Saved game: source {}", source);
        if (source == kNoValue) gw2::PutU32(base, setting, kDefault);
      }
    }
  }
  __imp__sub_8207F5B8(ctx, base);
}

// Makes an entry of a menu from the number of its text (r3) and what it does (r4). Only the last one of the main menu ends
// the game. "Return to arcade" means the console's menu, so it takes the text of the pause menu. The screen behind it asks
// whether to exit, with "No" and "Yes"; "Yes" becomes two entries, one for the launcher and one for the desktop.
REX_EXTERN(__imp__sub_820900A8);
REX_HOOK_RAW(sub_820900A8) {
  constexpr uint32_t kEndGame = 0x8208EFC0, kExitGameText = 9, kExit = 0x8208F240, kToLauncher = 0x820383B8;
  if (ctx.r4.u32 == kEndGame) ctx.r3.u64 = kExitGameText;
  if (ctx.r4.u32 == kExit && gw2::ReplaceGameText(base, gw2::kLauncherText, "Play cooperatively", "Launcher") &&
      gw2::ReplaceGameText(base, gw2::kDesktopText, "Show off to", "Desktop")) {
    PPCContext call = ctx;
    call.r3.u64 = gw2::kLauncherText, call.r4.u64 = kToLauncher;
    __imp__sub_820900A8(call, base);
    ctx.r3.u64 = gw2::kDesktopText;
  }
  __imp__sub_820900A8(ctx, base);
}

// Would set the motors of a controller, but nothing in the game calls it. An entry of a menu needs a function of the
// game, so this one is now the way to the launcher.
REX_HOOK_RAW(sub_820383B8) { gw2::menu::ToLauncher(); }
