#pragma once

namespace gw2 {

// Turns a pushed stick into a single selection step. Holding it does not repeat: it steps again only after it has been
// let go (or pushed in another direction).
class StickSelection {
 public:
  enum Direction { kNone = -1, kLeft, kRight, kUp, kDown };

  static constexpr float kEngage = 0.6f;    // push at least this far (0..1 past the dead zone) to step
  static constexpr float kRelease = 0.35f;  // and fall back below this before it counts as released

  // `amount` holds how far the stick is pushed left, right, up and down. Returns the direction to step on this call.
  Direction Step(const float (&amount)[4]) {
    if (held_ != kNone && amount[held_] > kRelease) {
      return kNone;
    }
    // Only the strongest direction counts, so a diagonal push does not step twice.
    int strongest = 0;
    for (int i = 1; i < 4; ++i) {
      if (amount[i] > amount[strongest]) {
        strongest = i;
      }
    }
    held_ = amount[strongest] > kEngage ? Direction(strongest) : kNone;
    return held_;
  }

  void Reset() { held_ = kNone; }

 private:
  Direction held_ = kNone;
};

}  // namespace gw2
