// Presses in the menu without a hand on the controller, for tests.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <sstream>
#include <thread>

#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>

#include "game_menu.h"
#include "menu_keys.h"
#include "menu_mouse.h"
#include "menu_parts.h"

namespace gw2::menu {

void TestInput::Start() {
  const char* script = std::getenv("GW2_TEST_MENU");
  if (!script || started_.exchange(true)) return;
  std::thread([this, text = std::string(script)] { Run(text); }).detach();
}

void TestInput::Run(const std::string& script) {
  const auto wait = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
  // A covered window draws rarely, so a press lasts some frames and not some time.
  const auto frames = [&](uint32_t count) {
    const uint32_t from = frames_;
    for (int i = 0; i < 300 && frames_ - from < count; ++i) wait(10);
  };
  const std::pair<const char*, uint32_t> names[] = {{"up", kUp}, {"down", kDown}, {"left", kLeft}, {"right", kRight},
      {"a", rex::hid::kPadA}, {"b", rex::hid::kPadB}, {"lb", rex::hid::kPadLeftShoulder}, {"rb", rex::hid::kPadRightShoulder}, {"start", rex::hid::kPadStart}, {"y", rex::hid::kPadY}};
  std::istringstream words(script);
  for (std::string word; words >> word;) {
    const std::string value = word.substr(std::min(word.size(), word.find(':') + 1));
    if (word.starts_with("wait:")) {
      wait(std::atoi(value.c_str()));
    } else if (word == "open") {
      RequestOpen();
    } else if (word.starts_with("point:")) {  // the mouse, "x,y" in a window of 1280x720 or "x,y,width,height"
      float x = 0, y = 0;
      unsigned width = 1280, height = 720;
      std::sscanf(value.c_str(), "%f,%f,%u,%u", &x, &y, &width, &height);
      menu_mouse::Point(x, y, width, height);
    } else if (word.starts_with("key:")) {
      if (!menu_keys::Press(value)) REXLOG_WARN("Menu test: no key {}", value);
      continue;
    } else if (word.starts_with("pad:") || word.starts_with("pad2:")) {  // on the controller of player one or two, for the game
      test_user = word[3] == '2' ? 1 : 0;
      for (const auto& [name, button] : names) {
        if (value.starts_with(name) && value.size() <= std::string_view(name).size() + 1) test_pad = uint16_t(button);
      }
      wait(100);
      if (!word.ends_with('+')) test_pad = 0;  // "pad:lb+" stays held
    } else if (word.starts_with("type:")) {
      std::lock_guard lock(mutex_);
      text_ = value;
    } else if (word.starts_with("click:")) {
      x_ = std::atoi(value.c_str()), y_ = std::atoi(value.substr(value.find(',') + 1).c_str());
      frames(3), click_ = true, frames(3), click_ = false, frames(3);
    } else {
      for (const auto& [name, button] : names) {
        if (word == name) buttons_ = button;
      }
      frames(1), buttons_ = 0, frames(4);
    }
    wait(60);
  }
  REXLOG_INFO("Menu test: done after {} frames", frames_.load());
}

}  // namespace gw2::menu
