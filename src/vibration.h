#pragma once
// Lets the controllers vibrate with what happens in a round. The game itself never does. Everything is read from the
// game's memory after a simulation step and changes nothing there, so replays play the same.
#include <cstdint>

namespace gw2::vibration {
// After every simulation step, on the game's thread.
void AfterStep(uint8_t* base);
}  // namespace gw2::vibration
