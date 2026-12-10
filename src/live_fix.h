#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "live_stats.h"
#include "player_profile.h"

namespace gw2::live {

// The app side of what the game asks the host for. Both run on a guest thread.
struct AppBridge {
  std::function<void()> open_achievements;
  std::function<void()> close_achievements;
  // L3 + R3 pressed together on a controller the game reads: opens or closes the in-game Options menu.
  std::function<void()> toggle_options;
};

struct InstallParams {
  std::filesystem::path stats_file;
  LocalUser user;
  AppBridge bridge;
};

// Called once, before the game starts.
void Install(InstallParams params);

// The player's online account, read from the settings once the launcher is closed. A name shows in the game's
// leaderboards; with a server address and token, clean scores also go to the server in the background. Missing parts
// leave the game offline, as before. Call once, before the game starts.
struct OnlineParams {
  std::string url;
  std::string token;
  std::string name;
  std::filesystem::path replay_dir;  // where this account's saved replays are; empty: none are uploaded
};
void ConfigureOnline(const OnlineParams& params);

// The player card (profile_screen.cpp). Available when signed in; the three calls block, so they belong on a worker
// thread. `game_id` is the id the game has for the player. The two friend calls return why it did not work, or nothing.
bool ProfileAvailable();
std::optional<online::PlayerProfile> FetchPlayerProfile(uint64_t game_id);
std::string AddFriend(const std::string& name);
std::string RemoveFriend(const std::string& xuid);

// Reads the scores again from `file`, after "Restore from server" rewrote it. Only before the game starts.
void ReloadStats(const std::filesystem::path& file);

// Downloads the replay of the player the game knows as `game_xuid` (its own id for the signed-in player, the server's id
// as a number for everybody else, see online_board.cpp) for the mode `view`. Blocks on the network:
// never call it from a game thread. False when there is none (or no connection); `why` says which.
bool FetchReplay(uint64_t game_xuid, uint32_t view, std::string* file, std::string* why);
// True when the server's boards say the player has a replay of their best run in this mode (view = mode number).
bool RowHasReplay(uint64_t game_xuid, uint32_t view);
// True when this row is the signed-in player's own (the server refuses reports on one's own replay).
bool IsOwnPlayer(uint64_t game_xuid);
// Reports the replay of a player's run in a mode; `score` is the score of the replay that was watched. True when the server
// noted the report (or had it already); *why says what went wrong otherwise.
bool ReportReplay(uint64_t game_xuid, uint32_t view, int64_t score, std::string* why);

// Set while the achievements overlay is up: the game's controller input stays neutral, and B closes
// the overlay without the game seeing that press.
void SetAchievementsModal(bool modal);

// Whether the achievements gate needs the game's input unfiltered: the overlay is up, or the B that closed it is still
// held. Safe to read from any thread.
bool AchievementsHoldInput();

// Left stick or D-pad direction read from the game's controller while the overlay is up: -1 up .. 1 down.
float AchievementsScrollAxis();

}  // namespace gw2::live
