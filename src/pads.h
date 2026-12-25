#pragma once
// Which controller plays as which player, and which button does what. The game reads four users and takes user 0 as the
// player; the SDK gives the users out in the order the controllers connect.
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace rex::hid {
class IInputSystem;
}

namespace gw2::pads {

inline constexpr uint32_t kPlayers = 4;
// The controller (0 to 3, in the order they connect) of each player.
using Order = std::array<uint8_t, kPlayers>;
inline constexpr Order kConnected = {0, 1, 2, 3};

enum Button : uint8_t { kA, kB, kX, kY, kLeftBumper, kRightBumper, kLeftTrigger, kRightTrigger, kBack, kStart, kLeftStick, kRightStick, kButtons };
// Which button of the controller presses each button of the game. Always holds every button once, so none gets lost.
using Buttons = std::array<uint8_t, kButtons>;
inline constexpr Buttons kNormal = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};

// The settings as text: "2134" and "a,b,x,y,lb,rb,lt,rt,back,start,ls,rs". Empty text is the default. False: not usable.
bool ParseOrder(std::string_view text, Order& order);
std::string OrderText(const Order& order);
bool ParseButtons(std::string_view text, Buttons& buttons);
std::string ButtonsText(const Buttons& buttons);
// Gives a place another value and hands the old one to the place that had it.
template <class Places>
void Swap(Places& places, size_t place, uint8_t value) {
  for (auto& other : places) {
    if (other == value) other = places[place];
  }
  places[place] = value;
}

// Takes over the settings. An empty order is automatic: the first controller that presses a button becomes player one
// and trades places with the first one. Any thread.
void Configure(std::string_view order, std::string_view buttons);

// The controller the game means with `user`.
uint32_t ControllerOf(uint32_t user);
// What the menu shows of a controller, by its number and not by its player: "Xbox" and so on, empty when there is none.
std::string_view ControllerName(uint32_t controller);
// Also keeps the names up to date. Automatic order: looks for the first press. Not while the UI thread waits for the game (see game_menu.cpp).
void FindPlayerOne(rex::hid::IInputSystem& input);
// Rearranges the buttons of an XINPUT_STATE in the game's memory.
void ApplyButtons(uint8_t* base, uint32_t state);

}  // namespace gw2::pads
