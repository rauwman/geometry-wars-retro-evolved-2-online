#pragma once

#include <cstdint>
#include <filesystem>

#include <rex/ppc/func.h>

namespace gw2::replay {

// The replay-engine revision written into every replay file. Bump it whenever a change could alter how a round plays
// (the fixed-step code, the reseed rules, the hooks that make a round deterministic): a replay only plays on an equal one.
constexpr uint32_t kEngineRevision = 1;

// Rounds are recorded and a new record's replay is saved to `dir` (the signed-in account's replay folder). Development
// gate: only with the environment variable GW2_REPLAY_SAVE=1.
void ConfigureSave(const std::filesystem::path& dir);

// The game has written a new best score for the mode `view` (the view ids are the mode numbers).
void OnNewBest(uint32_t view, uint32_t score);

// False while a recorded round is running (the host's options menu would pause it at a step the file does not know).
bool OptionsMenuAllowed();

// True once a round has been played back: the player's score, progress and upload must not change.
bool WritesBlocked();


// Called by the guest's XInputGetState hook after the real read and the host's input filter (what the game would see). While a round
// is recorded or replayed (GW2_REPLAY_ROUND_RECORD / GW2_REPLAY_ROUND_PLAY), it writes or replaces user 0's pad state.
// Does nothing otherwise.
void ObserveGuestInput(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state);

// True while a replay is being played (GW2_REPLAY_ROUND_PLAY): the host's input filter must stay out of the way.
bool PlaybackActive();

// Called by the simulation update hook before every simulation step that runs. While a round is recorded or replayed,
// the pad state of that step is written to (or checked against) the file: one row per simulation step, so the file does
// not depend on how often the game reads the pad per drawn frame.
void OnSimulationTick(uint8_t* base);

}  // namespace gw2::replay
