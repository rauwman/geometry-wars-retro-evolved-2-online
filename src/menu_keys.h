#pragma once
// The game's own menus with keyboard and mouse. Rounds are played with a controller only, the same for everybody: while a
// round runs, only Escape does something, it pauses.
//   Mouse: marks what it points at (menu_mouse.h)
//   Arrows or W A S D: move    Enter, Space, left click: A    Escape, Backspace, right click: B    X, Y: X, Y
//   Q, E, Page Up, Page Down: bumpers    Tab: Back    Mouse wheel: up and down
#include <cstdint>
#include <string_view>

#include <rex/utility.h>

namespace rex::ui {
class IUISystem;
}

namespace gw2::menu_keys {

// Listens until the guard goes, which must be before the UI does.
[[nodiscard]] rex::ScopeGuard Connect(rex::ui::IUISystem& ui);
// The game's thread, once per read of the first pad: the buttons (XINPUT_GAMEPAD) the keys stand for. `pad_held`: a
// button of a real controller is held. Steam's desktop layout types keys along with it, which must do nothing here.
uint16_t Read(bool round_runs, bool pad_held);
// Whether keyboard or mouse did something in a menu since the start. Without a controller the game then still gets a pad.
bool Used();
// Tests: "enter", "wheel-down" and so on, as if pressed for a moment. False: no such name.
bool Press(std::string_view name);

}  // namespace gw2::menu_keys
