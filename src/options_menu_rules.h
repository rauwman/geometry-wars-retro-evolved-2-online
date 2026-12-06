#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gw2 {

inline constexpr char kOptionsMenuTitle[] = "OPTIONS";

// L3 + R3 (XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB) on the guest gamepad state: opens and closes the
// in-game Options menu together.
inline constexpr uint16_t kXinputButtonLeftThumb = 0x0040;
inline constexpr uint16_t kXinputButtonRightThumb = 0x0080;
inline constexpr uint16_t kOptionsMenuButtons = kXinputButtonLeftThumb | kXinputButtonRightThumb;

// True once per press of the pair, on the poll where both are first down together.
class OptionsComboDetector {
 public:
  bool Poll(uint16_t buttons) {
    const bool down = (buttons & kOptionsMenuButtons) == kOptionsMenuButtons;
    const bool pressed = down && !held_;
    held_ = down;
    return pressed;
  }
  bool held() const { return held_; }

 private:
  bool held_ = false;
};

// The index of `value` among the choice values, or -1 when it isn't one of them.
inline int ChoiceIndex(const std::vector<std::string>& values, std::string_view value) {
  for (size_t i = 0; i < values.size(); ++i) {
    if (values[i] == value) {
      return int(i);
    }
  }
  return -1;
}

// The choice one step from `current` (-1 or 1), stopping at the ends. A value that isn't a choice moves to the
// first choice for either direction.
inline int StepChoice(int current, int count, int step) {
  if (count <= 0) {
    return -1;
  }
  if (current < 0 || current >= count) {
    return 0;
  }
  const int next = current + step;
  return next < 0 ? 0 : (next >= count ? count - 1 : next);
}

// The next choice, wrapping around, so a toggle flips.
inline int NextChoiceWrapping(int current, int count) {
  if (count <= 0) {
    return -1;
  }
  return current < 0 || current + 1 >= count ? 0 : current + 1;
}

// The page or row one step away, wrapping around.
inline int WrapIndex(int index, int count, int step) {
  if (count <= 0) {
    return 0;
  }
  return ((index + step) % count + count) % count;
}

// The largest of each page's row count, so a window height fixed to it fits every page.
inline size_t MaxRowCount(const std::vector<size_t>& page_row_counts) {
  size_t max_rows = 0;
  for (const size_t rows : page_row_counts) {
    max_rows = std::max(max_rows, rows);
  }
  return max_rows;
}

// A button that is never reported released (a controller unplugged as the menu closes) cannot block the game forever.
inline constexpr double kReleaseTimeoutSeconds = 1.0;

// Whether the menu may release the game's input: nothing it received is still held, or the wait ran out.
inline bool InputReleased(bool anything_held, double waited_seconds, double timeout_seconds) {
  return !anything_held || waited_seconds >= timeout_seconds;
}

// Closing the menu (B, Escape, F1) starts a wait, and the game gets its input back only after what was
// pressed in the menu is released, so the closing press never also reaches the game.
class CloseGate {
 public:
  void Request() { requested_ = true; }
  bool requested() const { return requested_; }

  // Once per frame. True when the menu may go and the game may read its input again.
  bool Step(bool anything_held, double now) {
    if (!requested_) {
      return false;
    }
    if (since_ < 0.0) {
      since_ = now;
    }
    return InputReleased(anything_held, now - since_, kReleaseTimeoutSeconds);
  }

 private:
  bool requested_ = false;
  double since_ = -1.0;
};

}  // namespace gw2
