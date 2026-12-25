#pragma once
// What the files of the menu share: game_menu.cpp (the box and how to move in it), menu_pages.cpp (what is on the pages),
// menu_in_game.cpp (the menu over the running game) and menu_test.cpp (presses for tests).
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>

#include <imgui.h>

#include "menu_ui.h"

namespace gw2::menu {

// The box in units of a 1280x720 picture.
constexpr float kBoxX = 160, kBoxY = 60, kBoxWidth = 960, kBoxHeight = 600, kNavWidth = 214, kFooter = 80;
constexpr float kPageWidth = kBoxWidth - kNavWidth - 60, kNarrow = 560;

const char* PageName(Icon page);

// What the settings hold, also a value that waits for the next start.
std::string Setting(const char* name);
bool Switched(const char* name);
double Number(const char* name);

// A text field has the cursor. ImGui's own flag stays set after the field was left.
bool Typing();

constexpr uint32_t kUp = 1, kDown = 2, kLeft = 4, kRight = 8;  // as on the D-pad
// The buttons with the left stick as the D-pad.
uint32_t WithStick(uint32_t buttons, int x, int y);
// What the game read last from each controller, for the menu over the running game.
extern std::array<std::atomic<uint32_t>, 4> guest_pads;
extern std::atomic<uint16_t> test_pad;  // pressed by a test
extern std::atomic<uint32_t> test_user;  // the player who presses it

// Tests: GW2_TEST_MENU="wait:3000 open down a type:Name click:640,360 ..." presses without a controller.
class TestInput {
 public:
  static TestInput& Get() {
    static TestInput input;
    return input;
  }
  void Start();
  uint32_t Buttons() {
    ++frames_;
    return buttons_;
  }
  std::string TakeText() {
    std::lock_guard lock(mutex_);
    return std::exchange(text_, {});
  }
  bool Click(ImVec2& at) {
    at = {float(x_), float(y_)};
    return click_;
  }
  bool Pointing() const { return x_ >= 0; }

 private:
  void Run(const std::string& script);
  std::atomic<bool> started_{false}, click_{false};
  std::atomic<uint32_t> buttons_{0}, frames_{0};
  std::atomic<int> x_{-1}, y_{-1};
  std::mutex mutex_;
  std::string text_;
};

}  // namespace gw2::menu
