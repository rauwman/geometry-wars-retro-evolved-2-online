#include "pads.h"

#include <algorithm>
#include <atomic>

#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>

#include "guest_memory.h"

namespace gw2::pads {
namespace {
constexpr std::string_view kNames[kButtons] = {"a", "b", "x", "y", "lb", "rb", "lt", "rt", "back", "start", "ls", "rs"};
// The bit of each button in XINPUT_GAMEPAD, 0 for the triggers.
constexpr uint16_t kBits[kButtons] = {rex::hid::kPadA, rex::hid::kPadB, rex::hid::kPadX, rex::hid::kPadY,
    rex::hid::kPadLeftShoulder, rex::hid::kPadRightShoulder, 0, 0, rex::hid::kPadBack, rex::hid::kPadStart,
    rex::hid::kPadLeftThumb, rex::hid::kPadRightThumb};
constexpr uint8_t kTriggerPressed = 128;  // from here on a trigger counts as a pressed button

// Two bits for each player and four for each button, so the game's thread always reads a whole setting.
template <class Places>
constexpr uint64_t Pack(const Places& places, int bits) {
  uint64_t packed = 0;
  for (size_t i = 0; i < places.size(); ++i) packed |= uint64_t(places[i]) << (i * bits);
  return packed;
}
std::atomic<uint64_t> g_order{Pack(kConnected, 2)}, g_buttons{Pack(kNormal, 4)};
std::atomic<bool> g_automatic{true};
std::atomic<int> g_first{-1};  // the controller that pressed a button first
std::atomic<int> g_only{-1};   // the one that is connected, if it is the only one
std::array<std::atomic<uint8_t>, kPlayers> g_types{};  // rex::hid::PadType + 1, 0 without a controller
std::atomic<uint32_t> g_calls{0};

template <class Places>
bool Complete(const Places& places) {
  Places sorted = places;
  std::ranges::sort(sorted);
  for (size_t i = 0; i < sorted.size(); ++i) {
    if (sorted[i] != i) return false;
  }
  return true;
}
}  // namespace

bool ParseOrder(std::string_view text, Order& order) {
  Order read{};
  if (text.size() != read.size()) return false;
  for (size_t i = 0; i < read.size(); ++i) read[i] = uint8_t(text[i] - '1');
  if (!Complete(read)) return false;
  order = read;
  return true;
}

std::string OrderText(const Order& order) {
  std::string text;
  for (const uint8_t controller : order) text += char('1' + controller);
  return text;
}

bool ParseButtons(std::string_view text, Buttons& buttons) {
  Buttons read{};
  for (size_t i = 0; i < read.size(); ++i) {
    const size_t comma = text.find(',');
    if ((comma == text.npos) != (i + 1 == read.size())) return false;
    const auto found = std::ranges::find(kNames, text.substr(0, comma));
    if (found == std::end(kNames)) return false;
    read[i] = uint8_t(found - std::begin(kNames));
    text.remove_prefix(comma == text.npos ? text.size() : comma + 1);
  }
  if (!Complete(read)) return false;
  buttons = read;
  return true;
}

std::string ButtonsText(const Buttons& buttons) {
  std::string text;
  for (const uint8_t button : buttons) (text += text.empty() ? "" : ",") += kNames[button];
  return text;
}

void Configure(std::string_view order, std::string_view buttons) {
  Order players = kConnected;
  if (!order.empty() && !ParseOrder(order, players)) {
    REXLOG_WARN("Controllers: the order \"{}\" is not usable", order);
    order = {};
  }
  Buttons pressed = kNormal;
  if (!buttons.empty() && !ParseButtons(buttons, pressed)) REXLOG_WARN("Controllers: the buttons \"{}\" are not usable", buttons);
  if (!g_automatic && order.empty()) g_first = -1;  // looks again
  g_automatic = order.empty();
  g_order = Pack(players, 2);
  g_buttons = Pack(pressed, 4);
}

uint32_t ControllerOf(uint32_t user) {
  if (user >= kPlayers) return user;
  if (!g_automatic) {
    const auto chosen = [](uint32_t player) { return uint32_t(g_order >> (player * 2)) & 3; };
    // The only controller belongs to player one, whatever was chosen for it: the game's menu listens to nobody else.
    const int only = g_only;
    if (only < 0) return chosen(user);
    return user == 0 ? uint32_t(only) : chosen(user) == uint32_t(only) ? chosen(0) : chosen(user);
  }
  const int first = g_first;
  if (first <= 0) return user;
  return user == 0 ? uint32_t(first) : user == uint32_t(first) ? 0 : user;
}

std::string_view ControllerName(uint32_t controller) {
  if (controller >= kPlayers || !g_types[controller]) return {};
  switch (rex::hid::PadType(g_types[controller] - 1)) {
    case rex::hid::PadType::kX360: return "Xbox 360";
    case rex::hid::PadType::kXOne: return "Xbox";
    case rex::hid::PadType::kPS3: return "PlayStation 3";
    case rex::hid::PadType::kPS4: return "PlayStation 4";
    case rex::hid::PadType::kPS5: return "PlayStation 5";
    case rex::hid::PadType::kSwitchPro: return "Switch Pro";
    case rex::hid::PadType::kSwitchJoyCon: return "Joy-Con";
    default: return "Controller";
  }
}

void FindPlayerOne(rex::hid::IInputSystem& input) {
  if (g_calls++ % 30 == 0) {
    int count = 0, last = -1;
    for (uint32_t i = 0; i < kPlayers; ++i) {
      const auto pad = input.GetPadInfo(i);
      g_types[i] = pad ? uint8_t(uint8_t(pad->type) + 1) : 0;
      if (pad) ++count, last = int(i);
    }
    g_only = count == 1 ? last : -1;
  }
  if (!g_automatic) return;
  if (const int first = g_first; first >= 0) {
    // When player one is gone and at most one controller is left, that one may take over, as on an undocked Steam Deck.
    if (input.GetPadInfo(uint32_t(first))) return;
    int left = 0;
    for (uint32_t i = 0; i < kPlayers; ++i) left += input.GetPadInfo(i) ? 1 : 0;
    if (left > 1) return;
    g_first = -1;
  }
  for (uint32_t i = 0; i < kPlayers; ++i) {
    const auto pad = input.GetState(i);
    if (!pad || !(pad->state.buttons & ~rex::hid::kPadGuide)) continue;
    g_first = int(i);
    REXLOG_INFO("Controllers: number {} pressed a button first and is player one", i + 1);
    return;
  }
}

void ApplyButtons(uint8_t* base, uint32_t state) {
  constexpr uint32_t kButtonsAt = 4, kLeftAt = 6, kRightAt = 7;  // XINPUT_STATE
  const uint64_t map = g_buttons;
  if (map == Pack(kNormal, 4)) return;
  const uint16_t held = GetU16(base, state + kButtonsAt);
  const uint8_t left = base[state + kLeftAt], right = base[state + kRightAt];
  uint16_t all = 0;
  for (const uint16_t bit : kBits) all |= bit;
  uint16_t buttons = held & uint16_t(~all);  // the D-pad stays
  uint8_t triggers[2] = {};
  for (uint32_t i = 0; i < kButtons; ++i) {
    const uint32_t from = uint32_t(map >> (i * 4)) & 15;
    const uint8_t pressure = from == kLeftTrigger ? left : from == kRightTrigger ? right : (held & kBits[from]) ? 255 : 0;
    if (i == kLeftTrigger || i == kRightTrigger) {
      triggers[i - kLeftTrigger] = pressure;
    } else if (pressure >= kTriggerPressed) {
      buttons |= kBits[i];
    }
  }
  PutU16(base, state + kButtonsAt, buttons);
  base[state + kLeftAt] = triggers[0], base[state + kRightAt] = triggers[1];
}

}  // namespace gw2::pads
