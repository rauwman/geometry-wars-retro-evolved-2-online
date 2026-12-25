#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

#include "account_progress.h"

// The files of the accounts that play on this PC. The game and the SDK know one place for the save, so the files of the
// account that plays are there, and those of the others wait in <user>/accounts/<account>/.
namespace gw2 {

struct SaveFiles {
  std::filesystem::path accounts;      // <user>/accounts
  std::filesystem::path profile;       // the game's saved progress
  std::filesystem::path achievements;  // the SDK's list of unlocked achievements
  std::filesystem::path scores;        // the best scores on this PC
};

// The name for playing without an account.
inline constexpr const char* kNoAccount = "offline";

// Puts the files of `account` in place and keeps those of the account that played before. The first account ever takes
// over what is there. Call it before anything reads the files. False when a file could not be moved; then the files in
// place may be somebody else's and must not go to the server.
bool UseAccount(const SaveFiles& files, const std::string& account);

// The server's last answer for an account.
std::filesystem::path ProgressFile(const SaveFiles& files, const std::string& account);

// What the account has on this PC.
AccountProgress ReadProgress(const SaveFiles& files);

// Adds to the files what they lack and takes nothing away. The scores (leaderboard view -> best) show which modes were
// open; accounts from before the server kept progress have only those.
bool AddToSave(const SaveFiles& files, const AccountProgress& progress, const std::map<uint32_t, int64_t>& scores = {});

}  // namespace gw2
