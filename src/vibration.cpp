#include "vibration.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <vector>

#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "frame_limiter.h"
#include "game_functions.h"
#include "guest_memory.h"
#include "pads.h"
#include "replay_round.h"

namespace gw2::vibration {
namespace {
constexpr uint32_t kFlowState = 0x821993F0, kRoundRuns = 2;
constexpr uint32_t kMode = 0x8219D254, kDeadline = 0, kKing = 5;
constexpr uint32_t kPlayerCount = 0x8219D064, kRecords = 0x8219D068, kRecordSize = 0x78;
constexpr uint32_t kLives = 48, kBombs = 52, kShieldHits = 104;  // in a player's record
constexpr uint32_t kShips = 0x821813A8;                          // the list of ships: nodes {ship, next}
constexpr uint32_t kX = 4, kY = 8, kRadius = 32, kFlags = 36, kGone = 1, kPlayer = 0xA4;  // in a ship

// The original game never vibrates: it has the function for it but nothing calls it. So this is ours, and an option.
// A strength from 0 to 1 for the slow and heavy motor, the fast and fine one, and the ones in the triggers where a
// controller has them. It lasts some steps (60 per second) and fades away over the second half.
struct Pulse {
  const char* name;
  float slow, fast, triggers;
  int steps;
  int wait = 0;  // before it starts
  int age = 0;
};
// A motor needs about 50 ms to start, so nothing is shorter than 7 steps or weaker than a third.
constexpr Pulse kGameOver{"GameOver", 1.0f, 1.0f, 0.8f, 16}, kGameOverEcho{"GameOverEcho", 1.0f, 0.6f, 0.0f, 30, 20}, kDeath{"Death", 1.0f, 0.7f, 0.6f, 26},
    // The blow of the bomb and then its wave, which rolls away: every swell is weaker and longer than the one before.
    kBomb{"Bomb", 1.0f, 1.0f, 0.8f, 16}, kBombWave{"BombWave", 0.75f, 0.35f, 0.4f, 20, 14}, kBombFar{"BombFar", 0.45f, 0.0f, 0.0f, 24, 32},
    kWellBursts{"WellBursts", 0.9f, 0.6f, 0.4f, 16}, kWellDies{"WellDies", 0.65f, 0.4f, 0.0f, 11},
    kExtraLife{"ExtraLife", 0.35f, 0.8f, 0.0f, 14}, kExtraBomb{"ExtraBomb", 0.35f, 0.65f, 0.0f, 10},
    kGate{"Gate", 0.45f, 0.85f, 0.6f, 9}, kShield{"Shield", 0.5f, 0.6f, 0.0f, 8};
constexpr int kShieldPause = 12, kGatePause = 11;  // steps before the same thing counts again

struct Ship {
  uint32_t object = 0;  // 0: none
  float x = 0, y = 0, radius = 0;
};

// Tests: GW2_TEST_VIBRATION=1 only writes what would vibrate to the log, during a replay too.
bool Testing() {
  static const bool on = [] { const char* t = std::getenv("GW2_TEST_VIBRATION"); return t && *t == '1'; }();
  return on;
}

class Player {
 public:
  void Add(const Pulse& pulse) {
    pulses_.push_back(pulse);
    if (Testing()) REXLOG_INFO("Vibration: {} at step {}", pulse.name, SimulationTicks());
  }

  // Compares the counters with those of the step before. `last_ship`: a round ends with the ship that has no life left.
  void Look(const uint8_t* base, uint32_t record, const Ship& ship, bool last_ship, bool fresh) {
    const uint32_t lives = GetU32(base, record + kLives), bombs = GetU32(base, record + kBombs), hits = GetU32(base, record + kShieldHits);
    shield_pause_ = std::max(0, shield_pause_ - 1), gate_pause_ = std::max(0, gate_pause_ - 1);
    if (!fresh) {
      const bool was_here = ship_.object != 0, is_here = ship.object != 0;
      if (was_here && !is_here) {  // the life is only taken when the next ship comes
        if (last_ship && lives_ == 0) Add(kGameOver), Add(kGameOverEcho); else Add(kDeath);
      }
      if (lives == lives_ + 1) Add(kExtraLife);
      if (was_here && is_here) {
        if (bombs + 1 == bombs_) Add(kBomb), Add(kBombWave), Add(kBombFar);
        if (bombs == bombs_ + 1) Add(kExtraBomb);
      }
      if (hits == hits_ + 1 && !shield_pause_) Add(kShield), shield_pause_ = kShieldPause;
    }
    lives_ = lives, bombs_ = bombs, hits_ = hits, ship_ = ship;
  }

  // The gate counts the ship in every step it is inside.
  void AtGate(bool inside) {
    if (inside && !in_gate_ && !gate_pause_) Add(kGate), gate_pause_ = kGatePause;
    in_gate_ = inside;
  }

  // The strongest of all pulses that run now, and of `level`.
  rex::hid::PadVibration Mix(float level) {
    float slow = level, fast = level, triggers = 0;
    for (Pulse& pulse : pulses_) {
      if (pulse.wait > 0) {
        --pulse.wait;
        continue;
      }
      const float left = float(pulse.steps - pulse.age) / float(pulse.steps), strength = std::min(1.0f, 0.3f + 1.4f * left);
      slow = std::max(slow, pulse.slow * strength), fast = std::max(fast, pulse.fast * strength);
      triggers = std::max(triggers, pulse.triggers * strength);
      ++pulse.age;
    }
    std::erase_if(pulses_, [](const Pulse& pulse) { return pulse.age >= pulse.steps; });
    // In 16 parts, so a fading pulse does not send news to the controller in every step.
    const auto motor = [](float strength) { return rex::u16(std::lround(std::clamp(strength, 0.0f, 1.0f) * 16.0f) * 65535 / 16); };
    return {motor(slow), motor(fast), motor(triggers), motor(triggers)};
  }
  const Ship& ship() const { return ship_; }
  void Clear() { *this = {}; }

 private:
  std::vector<Pulse> pulses_;
  Ship ship_;
  uint32_t lives_ = 0, bombs_ = 0, hits_ = 0;
  int shield_pause_ = 0, gate_pause_ = 0;
  bool in_gate_ = false;
};

struct Zone {
  bool on = false;
  float x = 0, y = 0, radius = 0, full = 0;
};

// Only the game's thread uses these.
std::array<Player, pads::kPlayers> g_players;
std::array<rex::hid::PadVibration, pads::kPlayers> g_sent;
std::array<uint32_t, pads::kPlayers> g_sent_to{};
std::array<float, pads::kPlayers> g_level{};
bool g_in_round = false;
// Seen by the hooks below during a step.
Zone g_zone;
bool g_updating_gate = false, g_gate_scored = false;
int g_wells_burst = 0, g_wells_died = 0;


std::array<Ship, pads::kPlayers> Ships(const uint8_t* base) {
  std::array<Ship, pads::kPlayers> ships;
  uint32_t node = GetU32(base, kShips + 4);
  for (int i = 0; node && i < 64; ++i) {
    const uint32_t object = GetU32(base, node);
    if (!object) break;
    const uint32_t player = GetU32(base, object + kPlayer);
    if (player < ships.size() && !(GetU32(base, object + kFlags) & kGone)) {
      ships[player] = {object, GetFloat(base, object + kX), GetFloat(base, object + kY), GetFloat(base, object + kRadius)};
    }
    node = GetU32(base, node + 4);
  }
  return ships;
}

// In King a circle vibrates while the ship is in it, the more the smaller the circle gets.
float ZoneLevel(const Ship& ship) {
  if (!g_zone.on || !ship.object || g_zone.full <= 1.0f) return 0.0f;
  if (std::hypot(ship.x - g_zone.x, ship.y - g_zone.y) > g_zone.radius) return 0.0f;
  return std::lerp(0.42f, 0.08f, std::clamp(g_zone.radius / g_zone.full, 0.0f, 1.0f));
}

void Send(size_t player, const rex::hid::PadVibration& motors) {
  const uint32_t controller = pads::ControllerOf(uint32_t(player));
  const auto same = [&] { return motors.left_motor == g_sent[player].left_motor && motors.right_motor == g_sent[player].right_motor &&
                                    motors.left_trigger == g_sent[player].left_trigger; };
  if (same() && controller == g_sent_to[player]) return;
  auto* input = REX_INPUT();
  if (!input || Testing()) {
    g_sent[player] = motors, g_sent_to[player] = controller;
    return;
  }
  if (controller != g_sent_to[player]) (void)input->SetVibration(g_sent_to[player], {});
  (void)input->SetVibration(controller, motors);  // fails without a controller, which is fine
  g_sent[player] = motors, g_sent_to[player] = controller;
}
}  // namespace

void AfterStep(uint8_t* base) {
  const bool round = GetU32(base, kFlowState) == kRoundRuns && (Testing() || !replay::PlaybackActive());
  const uint32_t count = std::min<uint32_t>(GetU32(base, kPlayerCount), pads::kPlayers);
  const bool fresh = !g_in_round, last_ship = count == 1 && GetU32(base, kMode) != kDeadline;  // Deadline counts no lives
  const auto ships = round ? Ships(base) : std::array<Ship, pads::kPlayers>{};
  if (round && fresh) {
    for (Player& player : g_players) player.Clear();
  }
  for (uint32_t i = 0; i < pads::kPlayers; ++i) {
    Player& player = g_players[i];
    if (round && i < count) {
      player.Look(base, kRecords + i * kRecordSize, ships[i], last_ship, fresh);
      if (i == 0) player.AtGate(g_gate_scored);
      for (int n = 0; n < g_wells_burst; ++n) player.Add(kWellBursts);
      for (int n = 0; n < g_wells_died; ++n) player.Add(kWellDies);
    }
    // The pulses go on after the round: the last one belongs to the end of it.
    const float level = round ? ZoneLevel(player.ship()) : 0.0f;
    if (Testing() && level != g_level[i]) REXLOG_INFO("Vibration: circle {:.2f} at step {}", level, SimulationTicks());
    g_level[i] = level;
    Send(i, player.Mix(level));
  }
  g_in_round = round;
  g_zone.on = g_gate_scored = false;
  g_wells_burst = g_wells_died = 0;
}

}  // namespace gw2::vibration

using namespace gw2::vibration;

// The update of a gate. Its only call of sub_820787F8, which plays a sound, is for a ship that flies through.
REX_EXTERN(__imp__sub_820476F0);
REX_HOOK_RAW(sub_820476F0) {
  g_updating_gate = true;
  __imp__sub_820476F0(ctx, base);
  g_updating_gate = false;
}
REX_EXTERN(__imp__sub_820787F8);
REX_HOOK_RAW(sub_820787F8) {
  g_gate_scored |= g_updating_gate;
  __imp__sub_820787F8(ctx, base);
}

// Runs a function of the game and tells whether something became true in it.
template <class Seen, class Run>
bool Happens(Seen seen, Run run) {
  if (seen()) return run(), false;
  run();
  return seen();
}

// The update of a gravity well. One that has taken too much bursts, which byte 152 says. Byte 133: without a bang.
REX_EXTERN(__imp__sub_82049370);
REX_HOOK_RAW(sub_82049370) {
  const uint8_t* const well = base + ctx.r3.u32;
  const bool loud = !well[133];
  g_wells_burst += Happens([=] { return well[152] != 0; }, [&] { __imp__sub_82049370(ctx, base); }) && loud;
}

// A hit that may destroy a gravity well.
REX_EXTERN(__imp__sub_820497C0);
REX_HOOK_RAW(sub_820497C0) {
  const uint32_t flags = ctx.r3.u32 + kFlags;
  g_wells_died += Happens([=] { return (gw2::GetU32(base, flags) & kGone) != 0; }, [&] { __imp__sub_820497C0(ctx, base); });
}

// The update of a circle in King. State 3: a ship was in it and it shrinks.
REX_EXTERN(__imp__sub_8204AEE8);
REX_HOOK_RAW(sub_8204AEE8) {
  constexpr uint32_t kFullRadius = 0x8219EE34, kState = 140, kShrinks = 3;
  const uint32_t zone = ctx.r3.u32;
  __imp__sub_8204AEE8(ctx, base);
  if (gw2::GetU32(base, kMode) != kKing || gw2::GetU32(base, zone + kState) != kShrinks) return;
  g_zone = {true, gw2::GetFloat(base, zone + kX), gw2::GetFloat(base, zone + kY), gw2::GetFloat(base, zone + kRadius), gw2::GetFloat(base, kFullRadius)};
}
