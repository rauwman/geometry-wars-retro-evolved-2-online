#pragma once

#include <cstdint>
#include <vector>

#include <SDL3/SDL_gamepad.h>

#include "stick_selection.h"

struct ImGuiIO;
enum ImGuiKey : int;

namespace gw2 {

// Feeds every connected SDL controller to Dear ImGui navigation. Release() lets go of every key, so nothing read here
// stays held in the game.
class ImGuiGamepad {
 public:
  ImGuiGamepad() = default;
  // For the launcher: Dear ImGui moves its selection with the D-pad only and scrolls with the left stick. With this
  // set, the left stick moves the selection like the D-pad, each press of either is a single step without repeat,
  // and the right stick scrolls (see patches/trg-launcher).
  explicit ImGuiGamepad(bool left_stick_selects) : left_stick_selects_(left_stick_selects) {}
  ~ImGuiGamepad();
  ImGuiGamepad(const ImGuiGamepad&) = delete;
  ImGuiGamepad& operator=(const ImGuiGamepad&) = delete;

  void Update(ImGuiIO& io);
  void Release(ImGuiIO& io);

  // The union of every connected pad as of the last Update, read synchronously: ImGui's own IsKeyDown only sees it
  // a frame later, since AddKeyEvent queues it for the next NewFrame.
  bool Held(ImGuiKey key) const;
  bool AnyConnected() const { return !pads_.empty(); }
  // Whether any button is down or the left stick is pushed, as of the last Update.
  bool InUse() const { return in_use_; }

 private:
  void DrainEvents();
  void CloseAll();

  std::vector<SDL_Gamepad*> pads_;
  uint32_t held_ = 0;  // bit i: kButtons[i] is down
  bool subsystem_ = false;
  bool in_use_ = false;
  bool left_stick_selects_ = false;
  StickSelection stick_;
  uint32_t dpad_before_ = 0;  // bit i: D-pad direction i was down on the last Update
};

}  // namespace gw2
