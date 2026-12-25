// The menu over the running game: opens it, holds the round meanwhile and keeps the presses from the game.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>

#include <rex/app/app.h>
#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/settings_registry.h>

#include "game_menu.h"
#include "guest_memory.h"
#include "menu_keys.h"
#include "menu_parts.h"
#include "overlays.h"
#include "pads.h"
#include "replay_round.h"

namespace gw2::menu {

std::array<std::atomic<uint32_t>, 4> guest_pads{};
std::atomic<uint16_t> test_pad{0};
std::atomic<uint32_t> test_user{0};

uint32_t WithStick(uint32_t buttons, int x, int y) {
  constexpr int kFar = 16000;
  if (y > kFar) buttons |= kUp;
  if (y < -kFar) buttons |= kDown;
  if (x < -kFar) buttons |= kLeft;
  if (x > kFar) buttons |= kRight;
  return buttons;
}

namespace {
struct GameSide {
  rex::ui::IUISystem* ui = nullptr;
  ImFont* font = nullptr;
  std::function<void(Icon, const std::string&)> show;
  std::function<void()> to_launcher;
  std::atomic<bool> wanted{false}, open{false}, resume{false};
  // Only the game's thread uses these.
  bool sticks = false, holding = false, paused = false;
  int reads = 0, press = 0;
  uint32_t packets = 0;
  uint16_t keys = 0;
  std::array<bool, 4> pressing{};  // a button or trigger of each player
  Icon page = Icon::kHome;
  std::string player;
};
GameSide& Side() {
  static GameSide side;
  return side;
}

// The SDK gives keys only to overlays, so a key that does something else is one that never shows.
template <void (*Action)()>
class Shortcut final : public rex::ui::DialogBase {
 public:
  static std::unique_ptr<rex::ui::IDialog> Make(rex::ui::IUISystem&) { return std::make_unique<Shortcut>(); }
  bool Draw(ImGuiIO&) override { return true; }
  bool OnToggle() override {
    Action();
    return true;
  }
};

bool Flip(const char* setting) {
  const bool on = !Switched(setting);
  if (const auto set = REX_SETTINGS().SetText(rex::SettingLayer::kRuntime, setting, on ? "true" : "false"); !set) return !on;
  if (const auto saved = rex::app::SaveSettings(); !saved) REXLOG_WARN("Menu: {} was not saved: {}", setting, saved.error().message);
  return on;
}
void OpenMenu() { RequestOpen(); }
void OpenAchievements() { RequestOpen(Icon::kAchievements); }
void FlipFullscreen() { Flip("ui.fullscreen"); }
void FlipFrameRate() { ShowFrameRate(*Side().ui, Side().font, Flip("game.show_frame_rate")); }
}  // namespace

rex::ScopeGuard ConnectGame(rex::ui::IUISystem& ui, ImFont* font, std::function<void(Icon, const std::string&)> open, std::function<void()> to_launcher) {
  Side().ui = &ui, Side().font = font, Side().show = std::move(open), Side().to_launcher = std::move(to_launcher);
  using rex::VirtualKey;
  const rex::ui::OverlayConfig keys[] = {{"menu", {VirtualKey::kF1}, Shortcut<OpenMenu>::Make},
                                         {"frame_rate", {VirtualKey::kF2}, Shortcut<FlipFrameRate>::Make},
                                         {"achievement_page", {VirtualKey::kF7}, Shortcut<OpenAchievements>::Make},
                                         {"fullscreen", {VirtualKey::kF11}, Shortcut<FlipFullscreen>::Make}};
  // F7 belongs to the SDK's own list of achievements.
  if (const auto set = REX_SETTINGS().SetText(rex::SettingLayer::kTitle, "ui.bind.achievements", ""); !set) REXLOG_WARN("Menu: F7: {}", set.error().message);
  if (const auto added = ui.AddOverlays(keys); !added) REXLOG_WARN("Menu: no key opens it: {}", added.error().message);
  return menu_keys::Connect(ui);
}

void RequestOpen() {
  GameSide& side = Side();
  if (side.ui && !side.open && !replay::PlaybackActive()) side.wanted = true;
}

void RequestOpen(Icon page, std::string player) {
  Side().page = page, Side().player = std::move(player);
  RequestOpen();
}

void ToLauncher() {
  if (Side().to_launcher) Side().to_launcher();
}

void ReturnToGame() {
  Side().resume = true;
  Side().open = false;
}

bool FilterGamePad(uint8_t* base, uint32_t user, uint32_t state, bool connected) {
  constexpr uint32_t kFlowState = 0x821993F0, kRoundRuns = 2, kStateSize = 16;  // XINPUT_STATE: packet, buttons at 4
  constexpr uint16_t kStart = rex::hid::kPadStart, kSticks = rex::hid::kPadLeftThumb | rex::hid::kPadRightThumb;
  constexpr int kPressFor = 3, kPressEvery = 30, kGiveUp = 300;  // in reads, 60 per second
  GameSide& side = Side();
  if (!state || !side.ui) return connected;
  if (const uint16_t test = user == test_user ? test_pad.load() : 0) {
    if (!connected) std::memset(base + state, 0, kStateSize), connected = true;
    PutU16(base, state + 4, GetU16(base, state + 4) | test), ++side.packets;
  }
  uint16_t buttons = connected ? GetU16(base, state + 4) : 0;
  if (user < guest_pads.size()) {
    constexpr uint8_t kPulled = 30;  // Steam makes a click of a trigger early
    side.pressing[user] = connected && (buttons || base[state + 6] > kPulled || base[state + 7] > kPulled);
    guest_pads[user] = connected ? WithStick(buttons, int16_t(GetU16(base, state + 8)), int16_t(GetU16(base, state + 10))) : 0;
  }
  if (connected) pads::ApplyButtons(base, state);  // everything below looks at the real buttons
  const bool runs = GetU32(base, kFlowState) == kRoundRuns;
  const auto replace = [&](uint16_t with) {
    std::memset(base + state + 4, 0, kStateSize - 4);
    PutU16(base, state + 4, with);
  };
  if (user != 0) {
    if (side.open || side.holding) replace(0);
    return connected;
  }
  const uint16_t keys = menu_keys::Read(runs, std::ranges::contains(side.pressing, true));
  if (!connected && !runs && menu_keys::Used()) connected = true, std::memset(base + state, 0, kStateSize);  // no controller at all
  if (connected && (keys || side.keys)) {
    if (keys != side.keys) ++side.packets;
    side.keys = keys, buttons |= keys;
    PutU16(base, state + 4, GetU16(base, state + 4) | keys);
  }
  const bool sticks = (buttons & kSticks) == kSticks;
  if (sticks && !side.sticks) RequestOpen();
  side.sticks = sticks;

  if (side.wanted && !side.open) {
    if (!runs) {
      side.wanted = false, side.open = true, side.holding = true;
      side.paused = side.reads > 0, side.reads = 0;
      side.ui->PostTask([page = std::exchange(side.page, Icon::kHome), player = std::exchange(side.player, {})] { Side().show(page, player); });
    } else {
      replace(side.reads % kPressEvery < kPressFor ? kStart : 0);
      side.holding = true;
      if (++side.reads > kGiveUp) side.wanted = false, side.reads = 0;
    }
  }
  if (side.resume.exchange(false) && side.paused && !runs) side.press = kPressFor + 2;
  if (side.open) {
    replace(0);
  } else if (side.press > 0) {
    replace(--side.press < kPressFor ? kStart : 0);
    if (!side.press) side.paused = false;
  } else if (side.holding && !side.wanted) {
    side.holding = buttons != 0;  // what is still held from the menu does nothing in the game
    replace(0);
  }
  if (side.open || side.holding || side.wanted) ++side.packets;
  PutU32(base, state, GetU32(base, state) + side.packets);
  return connected;
}

}  // namespace gw2::menu
