#include "imgui_gamepad.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <iterator>

#include <imgui.h>

#include <SDL3/SDL.h>

namespace gw2 {
namespace {

// The buttons that drive ImGui navigation. SDL names them by position (south, east, ...), so a Steam Controller's
// or a DualSense's face buttons map exactly as an Xbox pad's.
struct ButtonKey {
  ImGuiKey key;
  SDL_GamepadButton button;
};
constexpr ButtonKey kButtons[] = {
    {ImGuiKey_GamepadStart, SDL_GAMEPAD_BUTTON_START},
    {ImGuiKey_GamepadBack, SDL_GAMEPAD_BUTTON_BACK},
    {ImGuiKey_GamepadFaceDown, SDL_GAMEPAD_BUTTON_SOUTH},
    {ImGuiKey_GamepadFaceRight, SDL_GAMEPAD_BUTTON_EAST},
    {ImGuiKey_GamepadFaceLeft, SDL_GAMEPAD_BUTTON_WEST},
    {ImGuiKey_GamepadFaceUp, SDL_GAMEPAD_BUTTON_NORTH},
    {ImGuiKey_GamepadDpadLeft, SDL_GAMEPAD_BUTTON_DPAD_LEFT},
    {ImGuiKey_GamepadDpadRight, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
    {ImGuiKey_GamepadDpadUp, SDL_GAMEPAD_BUTTON_DPAD_UP},
    {ImGuiKey_GamepadDpadDown, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
    {ImGuiKey_GamepadL1, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
    {ImGuiKey_GamepadR1, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
    {ImGuiKey_GamepadL3, SDL_GAMEPAD_BUTTON_LEFT_STICK},
    {ImGuiKey_GamepadR3, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
};

// The left stick dead zone XInput uses. SDL's Y axis points down.
constexpr int kStickDeadZone = 7849;
struct StickKey {
  ImGuiKey key;
  SDL_GamepadAxis axis;
  int direction;
};
constexpr StickKey kSticks[] = {
    {ImGuiKey_GamepadLStickLeft, SDL_GAMEPAD_AXIS_LEFTX, -1},
    {ImGuiKey_GamepadLStickRight, SDL_GAMEPAD_AXIS_LEFTX, 1},
    {ImGuiKey_GamepadLStickUp, SDL_GAMEPAD_AXIS_LEFTY, -1},
    {ImGuiKey_GamepadLStickDown, SDL_GAMEPAD_AXIS_LEFTY, 1},
};

// How far the stick must be pushed to count as a D-pad press or a scroll, as a share of the range past the dead zone.
constexpr float kStickPress = 0.5f;

bool Tracks(const std::vector<SDL_Gamepad*>& pads, SDL_JoystickID id) {
  for (SDL_Gamepad* pad : pads) {
    if (SDL_GetGamepadID(pad) == id) {
      return true;
    }
  }
  return false;
}

void OpenPad(std::vector<SDL_Gamepad*>& pads, SDL_JoystickID id) {
  if (Tracks(pads, id)) {
    return;
  }
  if (SDL_Gamepad* pad = SDL_OpenGamepad(id)) {
    pads.push_back(pad);
  }
}

void ClosePad(std::vector<SDL_Gamepad*>& pads, SDL_JoystickID id) {
  for (auto it = pads.begin(); it != pads.end(); ++it) {
    if (SDL_GetGamepadID(*it) == id) {
      SDL_CloseGamepad(*it);
      pads.erase(it);
      return;
    }
  }
}

// Opens the controllers that appeared and drops those that are gone, by asking SDL for its list. The events alone are
// not enough: on Linux the runtime reads the same queue and can take a controller's arrival before it is seen here.
void SyncPads(std::vector<SDL_Gamepad*>& pads) {
  for (size_t i = pads.size(); i-- > 0;) {
    if (!SDL_GamepadConnected(pads[i])) {
      SDL_CloseGamepad(pads[i]);
      pads.erase(pads.begin() + static_cast<std::ptrdiff_t>(i));
    }
  }
  int count = 0;
  SDL_JoystickID* ids = SDL_GetGamepads(&count);
  for (int i = 0; ids && i < count; ++i) {
    OpenPad(pads, ids[i]);
  }
  SDL_free(ids);
}

}  // namespace

ImGuiGamepad::~ImGuiGamepad() {
  CloseAll();
}

void ImGuiGamepad::Update(ImGuiIO& io) {
  if (!subsystem_) {
    // Started here and quit in Release; on Linux the runtime shares this SDL and counts the same starts, and on
    // Windows it has its own instance, so either way the game's own input is unaffected.
    if (!(subsystem_ = SDL_InitSubSystem(SDL_INIT_GAMEPAD))) {
      return;
    }
  }
  DrainEvents();
  SyncPads(pads_);
  io.BackendFlags |= ImGuiBackendFlags_HasGamepad;
  // The union of every connected pad, so any of them navigates. All-false when none is connected, which is what
  // releases the keys of a pad that was unplugged while a button was held.
  std::array<bool, std::size(kButtons)> down{};
  std::array<float, std::size(kSticks)> amount{};
  for (SDL_Gamepad* pad : pads_) {
    for (size_t i = 0; i < std::size(kButtons); ++i) {
      down[i] = down[i] || SDL_GetGamepadButton(pad, kButtons[i].button);
    }
    for (size_t i = 0; i < std::size(kSticks); ++i) {
      const int value = kSticks[i].direction * int(SDL_GetGamepadAxis(pad, kSticks[i].axis));
      const float reached =
          std::clamp(float(value - kStickDeadZone) / float(32767 - kStickDeadZone), 0.0f, 1.0f);
      amount[i] = std::max(amount[i], reached);
    }
  }
  held_ = 0;
  for (size_t i = 0; i < std::size(kButtons); ++i) {
    held_ |= uint32_t(down[i]) << i;
  }
  in_use_ = held_ != 0 || std::any_of(amount.begin(), amount.end(), [](float a) { return a > 0.0f; });
  if (left_stick_selects_) {
    // kSticks is left, right, up, down. ImGui would repeat a held key and skips entries that way, so it gets the D-pad
    // key for the one frame in which the D-pad or the stick was newly pushed. It gets no left stick, so it does not
    // scroll with it either.
    constexpr ImGuiKey kDpad[] = {ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadDpadUp,
                                  ImGuiKey_GamepadDpadDown};
    const float pushed[4] = {amount[0], amount[1], amount[2], amount[3]};
    const StickSelection::Direction step = stick_.Step(pushed);
    for (size_t d = 0; d < std::size(kDpad); ++d) {
      for (size_t i = 0; i < std::size(kButtons); ++i) {
        if (kButtons[i].key != kDpad[d]) {
          continue;
        }
        const bool now = down[i];
        down[i] = (now && !((dpad_before_ >> d) & 1)) || int(step) == int(d);
        dpad_before_ = (dpad_before_ & ~(1u << d)) | (uint32_t(now) << d);
      }
    }
    amount.fill(0.0f);
    int right_y = 0;
    for (SDL_Gamepad* pad : pads_) {
      const int value = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY);
      if (std::abs(value) > std::abs(right_y)) {
        right_y = value;
      }
    }
    const int press = kStickDeadZone + int(kStickPress * float(32767 - kStickDeadZone));
    io.AddKeyEvent(ImGuiKey_GamepadRStickUp, right_y < -press);
    io.AddKeyEvent(ImGuiKey_GamepadRStickDown, right_y > press);
  }
  for (size_t i = 0; i < std::size(kButtons); ++i) {
    io.AddKeyEvent(kButtons[i].key, down[i]);
  }
  for (size_t i = 0; i < std::size(kSticks); ++i) {
    io.AddKeyAnalogEvent(kSticks[i].key, amount[i] > 0.1f, amount[i]);
  }
}

bool ImGuiGamepad::Held(ImGuiKey key) const {
  for (size_t i = 0; i < std::size(kButtons); ++i) {
    if (kButtons[i].key == key) {
      return (held_ >> i) & 1;
    }
  }
  return false;
}

void ImGuiGamepad::Release(ImGuiIO& io) {
  held_ = 0;
  in_use_ = false;
  stick_.Reset();
  dpad_before_ = 0;
  for (const ButtonKey& b : kButtons) {
    io.AddKeyEvent(b.key, false);
  }
  for (const StickKey& s : kSticks) {
    io.AddKeyAnalogEvent(s.key, false, 0.0f);
  }
  io.AddKeyEvent(ImGuiKey_GamepadRStickUp, false);
  io.AddKeyEvent(ImGuiKey_GamepadRStickDown, false);
  CloseAll();
}

void ImGuiGamepad::DrainEvents() {
  SDL_Event event;
  auto handle = [this](const SDL_Event& e) {
    if (e.type == SDL_EVENT_GAMEPAD_ADDED) {
      OpenPad(pads_, e.gdevice.which);
    } else if (e.type == SDL_EVENT_GAMEPAD_REMOVED) {
      ClosePad(pads_, e.gdevice.which);
    }
  };
#if defined(_WIN32)
  // The program's own SDL, with a queue of its own (the runtime DLL has a separate instance): everything queued
  // here is ours. SDL_PollEvent pumps and updates the joysticks on the way.
  while (SDL_PollEvent(&event)) {
    handle(event);
  }
#else
  // The program and the runtime share one SDL, whose queue also holds the window's events (its paint requests, the
  // keys and the mouse): take only the controllers' and leave the rest for the window.
  SDL_PumpEvents();
  while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_JOYSTICK_AXIS_MOTION, SDL_EVENT_FINGER_DOWN - 1) > 0) {
    handle(event);
  }
#endif
}

void ImGuiGamepad::CloseAll() {
  for (SDL_Gamepad* pad : pads_) {
    SDL_CloseGamepad(pad);
  }
  pads_.clear();
  if (subsystem_) {
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    subsystem_ = false;
  }
}

}  // namespace gw2
