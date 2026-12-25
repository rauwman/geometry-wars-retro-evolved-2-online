#pragma once
// Answers the game's Xbox Live questions about scores, leaderboards and friends, and sends new records to the server.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

#include "account_progress.h"
#include "online_client.h"

namespace gw2::live {
// Called once before the game starts.
void Install(const std::filesystem::path& scores_file, uint64_t xuid, std::string name);

struct OnlineParams {
  std::string url;    // the leaderboard server, https://host
  std::string token;  // the account key; empty: offline
  std::string name;   // the name of the account
  std::filesystem::path replay_dir;  // where the replays of this account's records are kept
  // The account's progress on this PC, and what the server made of it. Both are called on a thread of the network.
  std::function<AccountProgress()> progress;
  std::function<void(const AccountProgress&)> progress_merged;
  std::function<void(online::ReplayRefusal)> refused;  // the server did not take a record, on the same thread
};
// After Install and before the game starts. The network is only used on threads of its own.
void ConfigureOnline(const OnlineParams& params);

// The game reported the score of a finished round.
void OnScore(uint64_t xuid, uint32_t view, int64_t score);

// The game saved its progress or unlocked an achievement.
void ProgressChanged();

// -- The players and replays of the leaderboard screen. `player` is the id the game has for the player of a row.
bool IsOwnPlayer(uint64_t player);
std::string ServerId(uint64_t player);  // empty when signed out
bool RowHasReplay(uint64_t player, uint32_t view);
// These two wait for the server, so they belong on a thread of their own. `why` tells what went wrong.
bool FetchReplay(uint64_t player, uint32_t view, std::string& file, std::string& why);
bool ReportReplay(uint64_t player, uint32_t view, int64_t score, std::string& why);
}  // namespace gw2::live
