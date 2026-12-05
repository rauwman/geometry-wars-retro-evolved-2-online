#pragma once

#include <cstdint>

namespace gw2 {

// Turns a held stick into single selection steps. Dear ImGui's own key repeat is far too fast for a stick: one step
// when it is pushed, then a pause, then steady steps while it is held.
class StickSelection {
 public:
  enum Direction { kNone = -1, kLeft, kRight, kUp, kDown };

  static constexpr float kEngage = 0.6f;   // push at least this far (0..1 past the dead zone) to step
  static constexpr float kRelease = 0.35f;  // and fall back below this before it counts as released
  static constexpr uint64_t kDelayMs = 400;
  static constexpr uint64_t kRepeatMs = 160;

  // `amount` holds how far the stick is pushed left, right, up and down. Returns the direction to step on this call.
  Direction Step(const float (&amount)[4], uint64_t now_ms) {
    int strongest = 0;
    for (int i = 1; i < 4; ++i) {
      if (amount[i] > amount[strongest]) {
        strongest = i;
      }
    }
    // Only one direction at a time, so a diagonal push does not step twice.
    if (held_ != kNone && amount[held_] > kRelease) {
      if (now_ms < next_ms_) {
        return kNone;
      }
      next_ms_ = now_ms + kRepeatMs;
      return held_;
    }
    held_ = amount[strongest] > kEngage ? Direction(strongest) : kNone;
    next_ms_ = now_ms + kDelayMs;
    return held_;
  }

  void Reset() { held_ = kNone; }

 private:
  Direction held_ = kNone;
  uint64_t next_ms_ = 0;
};

}  // namespace gw2
