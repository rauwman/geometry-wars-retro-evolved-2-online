#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace gw2 {

inline constexpr char kOptionsMenuTitle[] = "OPTIONS";

// The menu's text height as a share of the window height, so it reads the same from the couch at any size.
inline float OptionsMenuFontSize(float window_height) { return std::max(18.0f, window_height / 46.0f); }
// The title is this much larger than the rows.
inline constexpr float kOptionsMenuTitleScale = 1.2f;
// And the player's name and overall rank on the card this much.
inline constexpr float kOptionsMenuBigScale = 1.75f;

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

// Steam's desktop layout sends a controller button as a keyboard key as well (D-pad as arrows, A as Enter, B as Escape),
// and the menu reads both, so one press would count twice. The second of the two is the echo: the same action from the
// other source right after the first.
class InputEcho {
 public:
  static constexpr uint64_t kWindowMs = 200;  // the two arrive some 20 to 35 ms apart

  bool IsEcho(int action, bool from_keyboard, uint64_t now_ms) {
    if (action == action_ && from_keyboard != from_keyboard_ && now_ms - at_ms_ < kWindowMs) {
      action_ = -1;  // one echo per press
      return true;
    }
    action_ = action;
    from_keyboard_ = from_keyboard;
    at_ms_ = now_ms;
    return false;
  }

 private:
  int action_ = -1;
  bool from_keyboard_ = false;
  uint64_t at_ms_ = 0;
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

// The entry next to `index` in a list shown in two columns, filled from the top: up and down run through the whole list
// and wrap around, left and right change the column. A shorter second column goes to its last entry.
inline int StepTwoColumns(int index, int count, int step_x, int step_y) {
  if (count <= 0) {
    return 0;
  }
  if (step_y != 0) {
    return WrapIndex(index, count, step_y);
  }
  const int rows = (count + 1) / 2;
  if (step_x == 0 || count <= rows) {
    return index;
  }
  return index >= rows ? index - rows : std::min(index + rows, count - 1);
}

// The game may read input unless the menu is open. A pointer over another overlay keeps its clicks from the game.
constexpr bool GameInputAllowed(bool menu_open, bool pointer_over_overlay) {
  return !menu_open && !pointer_over_overlay;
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
