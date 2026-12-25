#pragma once
// The game's clock: 60 simulation steps per second, while pictures are drawn at any rate (main_loop.cpp).
#include <cstdint>
namespace gw2 {
inline constexpr int kFrameRateUnlimited = 0;
// The rate the simulation depends on, not the one of the pictures.
inline int RunningFrameRate() { return 60; }
// Pictures per second to aim for. At 60 each step gives one picture, as on the console.
void SetPictureRate(double rate);
// Without V-sync nothing else holds the pictures back: the main loop waits itself, just before it reads the pads.
void SetOwnPace(bool on);
// Pictures per second the display takes, 0 when it does not tell. Counts a frame limit of the system in.
double ShownRate();
void SetReplayRoundActive(bool active);
uint64_t SimulationTicks();
}  // namespace gw2
