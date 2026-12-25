#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>

#include "account_progress.h"

// The game's saved progress as a file, and how it takes in what the server has. Nothing here touches the SDK.
namespace gw2 {

// The game's 48-byte profile (title setting 0x63E83FFF), twelve big-endian words:
//   0-3   options (never changed here)
//   4     mask of unlocked modes, bit i = mode i
//   5-10  progress of mode i; at kFullProgress the next mode of the unlock chain opens
//   11    mask of modes with a score above kMillion
// Mode i: 0 Evolved, 1 Deadline, 2 Pacifism, 3 Waves, 4 King, 5 Sequence.
using GameProfile = std::array<uint8_t, 48>;

// What the game writes on its first start.
GameProfile DefaultGameProfile();

// Opens what the scores (leaderboard view -> best score) prove was open: every mode with a score and the modes before
// it in the unlock chain. Only ever adds; options and anything already unlocked stay.
void UnlockFromScores(GameProfile& profile, const std::map<uint32_t, int64_t>& scores);

// The account's side of the profile, and back. Adding never locks anything again or lowers a number; options stay. True
// when the profile changed.
AccountProgress ProgressOf(const GameProfile& profile);
bool AddProgress(GameProfile& profile, const AccountProgress& progress);

// Nothing when the file is missing or not a profile (or just being written).
std::optional<GameProfile> ReadGameProfile(const std::filesystem::path& file);
// Adds the progress to the profile file and creates it when it is missing. False when it could not be read or written.
bool AddProgressToFile(const std::filesystem::path& file, const AccountProgress& progress);

}  // namespace gw2
