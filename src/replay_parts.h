#pragma once
// What the files that play a round from a replay share: replay_round.cpp (records a round, or feeds it from a file),
// replay_viewer.cpp (starts a replay from the menu and gets back there) and replay_autostart.cpp (test runs).
#include <cstdint>
#include <string>
#include <vector>

#include <rex/ppc/context.h>

#include "replay_file.h"

namespace gw2::replay {

// Ends the process at once.
[[noreturn]] void EndProcess();

// -- The round, for the viewer.
// Hands over a replay: the next round setup plays it. On the guest thread, not under a lock the guest code could take.
void BeginViewer(const replay_file::Replay& replay);
// The round is over and the game is back in its menu: recording (or nothing) goes on, the writes open again.
void EndViewer();
bool ViewerRoundEnded();
bool AbortRequested();
void RequestAbort();
struct CheckReport {
  bool from_file = false;
  int64_t diverged_step = -1;
  uint32_t buffer_full_live = 0;
};
CheckReport LastCheck();
// The buffer answers and checksums the last round produced; returns the steps it ran.
uint64_t LastLists(std::vector<uint32_t>* buffer_full, std::vector<uint32_t>* checksums);

// -- The viewer.
void PollViewer(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state);
// A test run plays a file (GW2_REPLAY_VIEWTEST).
void PlayTestFile(const std::string& path);
// Starts a round of a mode without its menu; `setup` is the mode's setup callback.
void StartRound(PPCContext& ctx, uint8_t* base, uint32_t setup, uint32_t pad);

// -- Test runs that start a round or tap keys by themselves.
void PollAutostart(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state);

}  // namespace gw2::replay
