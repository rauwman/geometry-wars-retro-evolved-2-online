#include "frame_limiter.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <optional>

#include <rex/hook.h>

#include "crash_report.h"
#include "replay_round.h"
#include "guest_memory.h"
#include "visual_interpolation.h"

namespace gw2 {
namespace {

constexpr uint32_t kPresentIntervalMask = 0xF00;
// The float the game's update reads as its time step, set once from the video mode's refresh rate.
constexpr uint32_t kGameDeltaAddress = 0x8219D280;
// Effect clock advanced by sub_82090CD8 outside the simulation update.
constexpr uint32_t kVisualTimeAddress = 0x821EBA28;
constexpr uint32_t kVisualPhaseAddress = 0x821EBA34;
constexpr uint32_t kVisualPulseAddress = 0x821993D0;
constexpr double kVisualStep = 1.0 / 60.0;

FrameLimiter g_limiter;

struct GameDeltaState {
  std::optional<uint32_t> original_bits;
  std::optional<LimiterClock::time_point> previous_frame;
  std::optional<LimiterClock::time_point> previous_simulation;
  GameDeltaClock clock;
  SimulationPacer pacer;
  bool gated = false;
  bool modified = false;
  // Replay round: real time not yet turned into steps (the round runs fixed steps of the game's own length).
  double round_remainder = 0.0;
};

GameDeltaState g_delta;
std::mutex g_delta_mutex;

std::atomic<bool> g_replay_round{false};
std::atomic<uint64_t> g_simulation_ticks{0};
thread_local bool t_in_simulation = false;

struct VisualClockState {
  std::optional<LimiterClock::time_point> previous;
  FixedStepGate gate;
};

VisualClockState g_visual_clock;

double SecondsSinceEpoch(LimiterClock::time_point now) {
  return std::chrono::duration<double>(now.time_since_epoch()).count();
}

// The game's own step, not the delta written for the last tick, which can span several steps.
double InterpolationStep() {
  std::lock_guard lock(g_delta_mutex);
  const float step = g_delta.original_bits ? std::bit_cast<float>(*g_delta.original_bits) : float(kVisualStep);
  if (!(step > 0.0f)) {
    return kVisualStep;
  }
  return std::clamp(double(step), kGameDeltaMin, kGameDeltaMax);
}

double InterpolationInitialInterval(int fps) {
  if (fps == kFrameRateUnlimited) {
    return kVisualStep;
  }
  return fps > kFrameRateDefault ? 1.0 / double(fps) : kVisualStep;
}

// Replay diagnostics: GW2_REPLAY_FIXED_STEP=1 keeps the game's own time step on every update of the 60 Hz paths, so
// the simulation does not depend on how long the host took for a frame.
bool ReplayFixedStep() {
  static const bool enabled = [] {
    const char* text = std::getenv("GW2_REPLAY_FIXED_STEP");
    const bool on = text && *text && *text != '0';
    if (on) {
      REXLOG_INFO("Replay diagnostics: fixed simulation time step (GW2_REPLAY_FIXED_STEP)");
    }
    return on;
  }();
  return enabled;
}

bool CaptureOriginal(GameDeltaState& state, uint8_t* base) {
  if (state.original_bits) {
    return true;
  }
  const uint32_t bits = LoadBE32(base, kGameDeltaAddress);
  if (bits == 0) {
    return false;
  }
  state.original_bits = bits;
  return true;
}

void SetGated(GameDeltaState& state, uint8_t* base, bool gated) {
  if (state.gated == gated) {
    return;
  }
  state.gated = gated;
  state.previous_frame.reset();
  state.previous_simulation.reset();
  state.clock.Reset();
  state.pacer.Reset();
  if (state.modified && state.original_bits) {
    StoreBE32(base, kGameDeltaAddress, *state.original_bits);
    state.modified = false;
  }
}

}  // namespace

void SetReplayRoundActive(bool active) {
  if (g_replay_round.exchange(active) != active) {
    {
      std::lock_guard lock(g_delta_mutex);
      g_delta.round_remainder = 0.0;
      g_delta.previous_simulation.reset();
    }
    REXLOG_INFO("Replay: the round runs fixed steps of the game's own length ({})",
                active ? "started" : "ended");
  }
}

uint64_t SimulationTicks() {
  return g_simulation_ticks.load(std::memory_order_relaxed);
}

bool InSimulationTick() {
  return t_in_simulation;
}

// A round that is recorded or replayed no longer changes the frame rate: it runs fixed simulation steps of the game's
// own length (BeginSimulationTick), so the drawn rate can be anything.
int RunningFrameRate() {
  return ConfiguredFrameRate();
}

// Replay check (GW2_REPLAY_VERIFY, replay_round.cpp): a replay round runs as fast as the host can, one game step per
// guest frame and no wait for the frame rate. The steps keep the game's own length, so the result is the same.
bool ReplayFast() {
  static const bool on = [] { const char* t = std::getenv("GW2_REPLAY_VERIFY"); return t && *t; }();
  return on && g_replay_round.load(std::memory_order_relaxed);
}

void PaceGuestFrame() {
  if (ReplayFast()) return;
  const int rate = ProjectLimiterRate(RunningFrameRate());
  if (const auto deadline = g_limiter.Next(ExactLimiterRate(rate, HostPresentRate()), LimiterClock::now())) {
    WaitUntil(*deadline);
  }
}

void SyncGameDelta(uint8_t* base, LimiterClock::time_point now) {
  std::lock_guard lock(g_delta_mutex);
  GameDeltaState& state = g_delta;
  if (!CaptureOriginal(state, base)) {
    return;
  }
  const int fps = RunningFrameRate();
  SetGated(state, base, GatesSimulation(fps));
  if (state.gated) {
    return;
  }
  if (ReplayFixedStep() || g_replay_round.load(std::memory_order_relaxed)) {
    state.previous_frame = now;
    state.clock.Reset();
    if (state.modified) {
      StoreBE32(base, kGameDeltaAddress, *state.original_bits);
      state.modified = false;
    }
    return;
  }
  const auto previous = state.previous_frame;
  state.previous_frame = now;
  const float original = std::bit_cast<float>(*state.original_bits);
  const double interval = previous ? std::chrono::duration<double>(now - *previous).count() : 0.0;
  if (KeepsOriginalGameDelta(fps)) {
    if (previous && original > 0.0f) {
      const double delta = state.clock.Take(interval, original);
      StoreBE32(base, kGameDeltaAddress, std::bit_cast<uint32_t>(float(delta)));
      state.modified = true;
    } else if (state.modified) {
      StoreBE32(base, kGameDeltaAddress, *state.original_bits);
      state.modified = false;
    }
    return;
  }
  state.clock.Reset();
  if (!previous) {
    return;
  }
  const float delta = GameFrameDelta(interval);
  StoreBE32(base, kGameDeltaAddress, std::bit_cast<uint32_t>(delta));
  state.modified = true;
}

bool BeginSimulationTick(uint8_t* base, LimiterClock::time_point now) {
  std::lock_guard lock(g_delta_mutex);
  GameDeltaState& state = g_delta;
  if (!CaptureOriginal(state, base)) {
    return true;
  }
  // A replay round starts inside a frame, so the step written for that frame can still be in place: without this the
  // first step of the round would run with it (measured at 30: 1/30 instead of the game's 1/60).
  if (g_replay_round.load(std::memory_order_relaxed) && state.modified) {
    StoreBE32(base, kGameDeltaAddress, *state.original_bits);
    state.modified = false;
  }
  const int fps = RunningFrameRate();
  SetGated(state, base, GatesSimulation(fps));
  if (!state.gated) {
    return true;
  }
  const float original = std::bit_cast<float>(*state.original_bits);
  if (!(original > 0.0f)) {
    return true;
  }
  if (!state.previous_simulation) {
    state.previous_simulation = now;
    return true;
  }
  const double interval = std::chrono::duration<double>(now - *state.previous_simulation).count();
  state.previous_simulation = now;
  if (ReplayFast()) {
    if (state.modified) {
      StoreBE32(base, kGameDeltaAddress, *state.original_bits);
      state.modified = false;
    }
    return true;
  }
  if (ReplayFixedStep() || g_replay_round.load(std::memory_order_relaxed)) {
    // Fixed steps: never a longer step and never two in one frame. A slow frame makes the game run slower for a
    // moment (as on the console); at most two steps of lag are kept.
    state.round_remainder = std::min(state.round_remainder + interval, 2.0 * original);
    if (state.round_remainder < original * (1.0 - kEarlyStepShare)) {
      return false;
    }
    state.round_remainder -= original;
    if (state.modified) {
      StoreBE32(base, kGameDeltaAddress, *state.original_bits);
      state.modified = false;
    }
    return true;
  }
  double delta = original;
  if (!state.pacer.Tick(interval, original, delta)) {
    return false;
  }
  StoreBE32(base, kGameDeltaAddress, std::bit_cast<uint32_t>(float(delta)));
  state.modified = true;
  return true;
}

double SimulationRemainder() {
  std::lock_guard lock(g_delta_mutex);
  if (g_replay_round.load(std::memory_order_relaxed)) {
    return g_delta.round_remainder;
  }
  return g_delta.pacer.remainder();
}

bool BeginVisualClockTick(LimiterClock::time_point now) {
  if (!GatesSimulation(RunningFrameRate())) {
    g_visual_clock.previous.reset();
    g_visual_clock.gate.Reset();
    return true;
  }
  if (!g_visual_clock.previous) {
    g_visual_clock.previous = now;
    g_visual_clock.gate.Reset();
    return true;
  }
  const double interval = std::chrono::duration<double>(now - *g_visual_clock.previous).count();
  g_visual_clock.previous = now;
  return g_visual_clock.gate.Tick(interval, kVisualStep);
}

VisualClockSnapshot SaveVisualClock(uint8_t* base) {
  return {LoadBE32(base, kVisualTimeAddress), LoadBE32(base, kVisualPhaseAddress),
          LoadBE32(base, kVisualPulseAddress)};
}

void RestoreVisualClock(uint8_t* base, const VisualClockSnapshot& snapshot) {
  StoreBE32(base, kVisualTimeAddress, snapshot.time);
  StoreBE32(base, kVisualPhaseAddress, snapshot.phase);
  StoreBE32(base, kVisualPulseAddress, snapshot.pulse);
}

}  // namespace gw2

// The game's present callback. Its argument carries the present interval in bits 8-11: zero swaps at once instead of
// at the next guest vblank, so higher rates do not need a faster vblank. The replay check needs it too: at 60 Hz the
// guest vblank would hold it at real time.
REX_EXTERN(__imp__sub_820A1FA0);
REX_HOOK_RAW(sub_820A1FA0) {
  if (gw2::ReplayFast() || gw2::PresentModeFor(gw2::RunningFrameRate()) == gw2::PresentMode::kImmediate) {
    ctx.r3.u32 &= ~gw2::kPresentIntervalMask;
  }
  __imp__sub_820A1FA0(ctx, base);
}

// The game's simulation update; input sampling and the render/present path stay on the outer loop.
REX_EXTERN(__imp__sub_820366A0);
REX_HOOK_RAW(sub_820366A0) {
  if (gw2::BeginSimulationTick(base, gw2::LimiterClock::now())) {
    gw2::g_simulation_ticks.fetch_add(1, std::memory_order_relaxed);
    gw2::replay::OnSimulationTick(base);
    gw2::t_in_simulation = true;
    __imp__sub_820366A0(ctx, base);
    gw2::t_in_simulation = false;
    gw2::VisualInterpolationSimulationTick(gw2::SecondsSinceEpoch(gw2::LimiterClock::now()),
                                           gw2::SimulationRemainder());
  }
}

// The scene renderer rebuilds its vertex batches from object transforms every frame.
REX_EXTERN(__imp__sub_82065E38);
REX_HOOK_RAW(sub_82065E38) {
  const int fps = gw2::RunningFrameRate();
  const gw2::InterpolationScheduler::Frame interpolation =
      gw2::VisualInterpolationBeginFrame(gw2::SecondsSinceEpoch(gw2::LimiterClock::now()),
                                         gw2::InterpolationPolicyFor(fps), gw2::InterpolationStep(),
                                         gw2::InterpolationInitialInterval(fps));
  static bool reported = false;
  static bool reported_active = false;
  if (gw2::GatesSimulation(fps) && interpolation.render_hz > 0.0 &&
      (!reported || interpolation.wanted != reported_active)) {
    reported = true;
    reported_active = interpolation.wanted;
    REXLOG_INFO("Visual interpolation {}: guest render rate {:.1f} Hz", reported_active ? "enabled" : "inactive",
                interpolation.render_hz);
    gw2::SetCrashInterpolationState(reported_active, interpolation.render_hz);
  }
  __imp__sub_82065E38(ctx, base);
}

// One gameplay object's per-frame draw. Interpolated values are written and restored around the draw.
REX_EXTERN(__imp__sub_82045740);
REX_HOOK_RAW(sub_82045740) {
  const gw2::ObjectTransformOverride override = gw2::VisualInterpolationPrepareObject(base, ctx.r3.u32);
  __imp__sub_82045740(ctx, base);
  gw2::VisualInterpolationRestoreObject(base, override);
}

// The effect clock is advanced by sub_82090CD8; keep its state frozen on render-only frames.
REX_EXTERN(__imp__sub_82090CD8);
REX_HOOK_RAW(sub_82090CD8) {
  if (gw2::BeginVisualClockTick(gw2::LimiterClock::now())) {
    __imp__sub_82090CD8(ctx, base);
    return;
  }
  const gw2::VisualClockSnapshot snapshot = gw2::SaveVisualClock(base);
  __imp__sub_82090CD8(ctx, base);
  gw2::RestoreVisualClock(base, snapshot);
}
