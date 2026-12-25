#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

#include <rex/ppc/context.h>

namespace gw2::replay {

// The replay-engine revision written into every replay file. Bump it whenever a change could alter how a round plays
// (the fixed-step code, the reseed rules, the hooks that make a round deterministic): a replay only plays on an equal one.
// 2: the file also holds the effects' "draw buffer full" answers and checksums of the game state.
constexpr uint32_t kEngineRevision = 2;
// Revision 1 plays like 2 with the buffer answered live (as it was recorded), so it still plays, but a round in which the
// buffer filled up cannot be checked.
constexpr uint32_t kOldestPlayableRevision = 1;

// Rounds are recorded and a new record's replay is saved to `dir` (the signed-in account's replay folder). Without a
// signed-in account this is not called and nothing is recorded.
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

// -- The viewer: plays a replay (a downloaded record) from the game's menu. Nothing of the viewing player's own is written
// while it runs, and the writes open again once the game is back in its menu.

struct ViewerResult {
  bool aborted = false;        // the player ended the playback early
  uint8_t mode = 0;            // the replay's mode (view id)
  uint32_t header_score = 0;   // the score in the replay's header
  int64_t reached_score = -1;  // the score the game wrote at the end of the playback; -1 when it never got that far
};

enum class ViewStart { kOk, kBusy, kBadFile, kWrongBuild };

// Queues the playback of the bytes of a .gw2r file. The file is checked completely first (reason in *why when it is
// refused). The round starts at the game's next pad read in its menu (flow state 0, a pad active), so call this while
// the menu is on screen. Safe to call from any thread.
ViewStart StartPlayback(std::span<const uint8_t> file, std::string* why);

// True from StartPlayback until the game is back in its menu and the writes are open again.
bool ViewerBusy();

// The outcome of the last playback, once it is over (one call per playback).
bool TakeViewerResult(ViewerResult* out);

// The game wrote the score at the end of a playback (the hook that would have recorded it).
void OnPlaybackScore(uint32_t view, int64_t score);

}  // namespace gw2::replay
