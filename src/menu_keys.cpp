#include "menu_keys.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>

#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/ui_system.h>
#include <rex/utility.h>

#include "menu_mouse.h"

namespace gw2::menu_keys {
namespace {
using rex::InputEvent;
using rex::MouseButton;
using rex::VirtualKey;

struct Key {
  VirtualKey key;
  uint16_t button;
  std::string_view name;
};
constexpr Key kKeys[] = {
    {VirtualKey::kUp, rex::hid::kPadDPadUp, "up"},
    {VirtualKey::kDown, rex::hid::kPadDPadDown, "down"},
    {VirtualKey::kLeft, rex::hid::kPadDPadLeft, "left"},
    {VirtualKey::kRight, rex::hid::kPadDPadRight, "right"},
    {VirtualKey::kW, rex::hid::kPadDPadUp, "w"},
    {VirtualKey::kS, rex::hid::kPadDPadDown, "s"},
    {VirtualKey::kA, rex::hid::kPadDPadLeft, "a"},
    {VirtualKey::kD, rex::hid::kPadDPadRight, "d"},
    {VirtualKey::kReturn, rex::hid::kPadA, "enter"},
    {VirtualKey::kSpace, rex::hid::kPadA, "space"},
    {VirtualKey::kEscape, rex::hid::kPadB, "escape"},
    {VirtualKey::kBack, rex::hid::kPadB, "backspace"},
    {VirtualKey::kX, rex::hid::kPadX, "x"},
    {VirtualKey::kY, rex::hid::kPadY, "y"},
    {VirtualKey::kQ, rex::hid::kPadLeftShoulder, "q"},
    {VirtualKey::kE, rex::hid::kPadRightShoulder, "e"},
    {VirtualKey::kPrior, rex::hid::kPadLeftShoulder, "page-up"},
    {VirtualKey::kNext, rex::hid::kPadRightShoulder, "page-down"},
    {VirtualKey::kTab, rex::hid::kPadBack, "tab"},
};
constexpr int kPulse = 3;       // reads a short press is held for, and the pause between two turns of the wheel
constexpr int kMostTurns = 6;   // of the wheel that wait
constexpr int kSteamGap = 8;    // reads between a button and the key or click that Steam makes of it, at most
constexpr int kPadCounts = 60;  // reads a held button matters for; a worn trigger that never rests must not block the mouse

const Key* Find(VirtualKey key) {
  const auto found = std::ranges::find(kKeys, key, &Key::key);
  return found == std::end(kKeys) ? nullptr : found;
}

using Clock = std::chrono::steady_clock;

class Listener final : public rex::ui::IUIEventListener {
 public:
  void OnUIEvent(const rex::ui::UIEvent&) override {}
  void OnInputEvent(InputEvent& event) override {
    std::lock_guard lock(mutex_);
    switch (event.type) {
      case InputEvent::Type::kKeyDown:
        if (const Key* key = event.handled || event.repeat || rex::HasFlags(event.modifiers, rex::KeyModifiers::kAlt) ? nullptr : Find(event.key)) {
          Down(size_t(key - kKeys), key->button);
        }
        break;
      case InputEvent::Type::kKeyUp:
        if (const Key* key = Find(event.key)) held_ &= ~(1u << (key - kKeys));
        break;
      case InputEvent::Type::kMotion:
        if (!event.handled) menu_mouse::Point(event.x, event.y, event.width, event.height);
        break;
      case InputEvent::Type::kButtonDown:
        if (event.handled || Clock::now() - focused_ < std::chrono::milliseconds(300)) break;  // a click that only fetched the window
        if (event.button == MouseButton::kLeft) menu_mouse::Point(event.x, event.y, event.width, event.height), Down(kLeftClick, rex::hid::kPadA);
        if (event.button == MouseButton::kRight) Down(kRightClick, rex::hid::kPadB);
        break;
      case InputEvent::Type::kButtonUp:
        if (event.button == MouseButton::kLeft) held_ &= ~(1u << kLeftClick);
        if (event.button == MouseButton::kRight) held_ &= ~(1u << kRightClick);
        break;
      case InputEvent::Type::kWheel:
        if (!event.handled) turned_ += event.scroll_y, used_ = true;
        for (; turned_ >= 1.0f; turned_ -= 1.0f) turns_ = std::min(turns_ + 1, kMostTurns);
        for (; turned_ <= -1.0f; turned_ += 1.0f) turns_ = std::max(turns_ - 1, -kMostTurns);
        break;
      case InputEvent::Type::kFocusGained:
        focused_ = Clock::now();
        break;
      case InputEvent::Type::kFocusLost:
        held_ = 0;
        break;
      default:
        break;
    }
  }

  // On a desktop Steam also types for the controller: Escape for Start and B, Space for Y, clicks for the triggers. What
  // comes along with a button of the controller is not the player's keyboard and does nothing.
  uint16_t Read(bool round_runs, bool pad_held) {
    std::lock_guard lock(mutex_);
    pad_for_ = pad_held ? std::min(pad_for_ + 1, kPadCounts + 1) : 0;
    after_pad_ = pad_held && pad_for_ <= kPadCounts ? kSteamGap : std::max(after_pad_ - 1, 0);
    for (size_t i = 0; i < kInputs; ++i) {
      if (!waits_[i]) continue;
      if (after_pad_ || (i == kLeftClick && !menu_mouse::MayClick())) {
        waits_[i] = 0, held_ &= ~(1u << i);
      } else if (!--waits_[i]) {
        short_ = ButtonOf(i), short_for_ = kPulse;
        if (i < kLeftClick && kKeys[i].key == VirtualKey::kEscape) pause_ = kPulse;
      }
    }
    if (round_runs) {
      // What is held when a round begins must not come back as a press when it is paused.
      short_ = 0, short_for_ = 0, turns_ = 0, wheel_for_ = 0, stale_ |= held_;
      return pause_ > 0 && pause_-- ? rex::hid::kPadStart : 0;
    }
    pause_ = 0;
    stale_ &= held_;
    uint16_t buttons = 0;
    for (size_t i = 0; i < kInputs; ++i) {
      if (!waits_[i] && (held_ & ~stale_ & (1u << i))) buttons |= ButtonOf(i);
    }
    if (short_for_ > 0) buttons |= short_, --short_for_;
    if (wheel_for_ > 0) {
      if (wheel_for_-- > kPulse) buttons |= wheel_;
    } else if (turns_) {
      wheel_ = turns_ > 0 ? rex::hid::kPadDPadUp : rex::hid::kPadDPadDown;
      turns_ += turns_ > 0 ? -1 : 1, wheel_for_ = 2 * kPulse;
    }
    return buttons;
  }
  bool Used() const { return used_; }

 private:
  static constexpr size_t kLeftClick = std::size(kKeys), kRightClick = kLeftClick + 1, kInputs = kRightClick + 1;
  static uint16_t ButtonOf(size_t input) {
    return input < kLeftClick ? kKeys[input].button : input == kLeftClick ? rex::hid::kPadA : rex::hid::kPadB;
  }
  // The keys that Steam types for another button than their own. They wait for that button, the others count at once.
  static bool MayBeSteam(size_t input) {
    constexpr uint16_t kOwn = rex::hid::kPadDPadUp | rex::hid::kPadDPadDown | rex::hid::kPadDPadLeft | rex::hid::kPadDPadRight;
    return !(ButtonOf(input) & kOwn) && (input >= kLeftClick || kKeys[input].key != VirtualKey::kReturn);
  }
  // Also remembered for a moment, so that a press between two reads of the game counts.
  void Down(size_t input, uint16_t button) {
    held_ |= 1u << input, used_ = true;
    if (MayBeSteam(input)) {
      waits_[input] = kSteamGap;
    } else {
      short_ = button, short_for_ = kPulse;
    }
  }

  std::mutex mutex_;
  uint32_t held_ = 0, stale_ = 0;  // bits: places in kKeys, then the mouse buttons
  uint16_t short_ = 0, wheel_ = 0;
  int short_for_ = 0, wheel_for_ = 0, turns_ = 0, pause_ = 0, after_pad_ = 0, pad_for_ = 0;
  std::array<int, kInputs> waits_{};  // reads until a key counts that may come from Steam
  float turned_ = 0;
  Clock::time_point focused_{};
  std::atomic<bool> used_{false};
};

Listener& TheListener() {
  static Listener listener;
  return listener;
}
}  // namespace

rex::ScopeGuard Connect(rex::ui::IUISystem& ui) { return ui.AddEventListener(TheListener()); }

uint16_t Read(bool round_runs, bool pad_held) { return TheListener().Read(round_runs, pad_held); }
bool Used() { return TheListener().Used(); }

bool Press(std::string_view name) {
  InputEvent event;
  if (name == "wheel-up" || name == "wheel-down") {
    event.type = InputEvent::Type::kWheel, event.scroll_y = name == "wheel-up" ? 1.0f : -1.0f;
    TheListener().OnInputEvent(event);
    return true;
  }
  InputEvent::Type up = InputEvent::Type::kKeyUp;
  if (name == "click" || name == "right-click") {
    event.type = InputEvent::Type::kButtonDown, up = InputEvent::Type::kButtonUp;
    event.button = name == "click" ? MouseButton::kLeft : MouseButton::kRight;
  } else {
    const auto key = std::ranges::find(kKeys, name, &Key::name);
    if (key == std::end(kKeys)) return false;
    event.key = key->key;
  }
  TheListener().OnInputEvent(event);
  event.type = up;
  TheListener().OnInputEvent(event);
  return true;
}

}  // namespace gw2::menu_keys
