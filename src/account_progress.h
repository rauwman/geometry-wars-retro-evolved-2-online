#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "online_client.h"

// What an online account has reached besides its scores: unlocked modes, the way to the next one, achievements. The
// server keeps a copy, so a new installation gets it back (POST /v1/progress). It is only ever added to, on both sides:
// whichever device sends, nothing is taken away. Nothing here touches the runtime.
namespace gw2 {

struct AccountProgress {
  static constexpr uint32_t kModes = 6;  // numbered as in the game's profile, see save_restore.h

  uint32_t modes = 0;                          // mask of unlocked modes
  uint32_t million = 0;                        // mask of modes with a score above a million
  std::array<uint32_t, kModes> progress{};     // the way to the next mode, full at 400
  std::map<uint32_t, uint64_t> achievements;   // the game's number -> unlock time in seconds since 1970

  bool operator==(const AccountProgress&) const = default;
};

// Adds what `from` has and `into` lacks: masks are joined, the higher number and the earlier unlock win. True when
// `into` changed.
bool MergeProgress(AccountProgress& into, const AccountProgress& from);

// The server's flat JSON. A text with values the game cannot have gives nothing.
std::string ProgressToJson(const AccountProgress& progress);
std::optional<AccountProgress> ProgressFromJson(std::string_view json);

// The runtime's achievement file: [unlocked.<id>] with `filetime = <Windows file time>`.
std::string AchievementsToToml(const std::map<uint32_t, uint64_t>& achievements);
bool WriteAchievements(const std::filesystem::path& file, const std::map<uint32_t, uint64_t>& achievements);
uint64_t UnixFromFileTime(uint64_t filetime);

// Where an account keeps its achievements. The first account of an installation takes over the ones the installation
// had (`shared`), every other one starts with none; that is decided once, when the file is first made. Empty when the
// file could not be made.
std::filesystem::path PrepareAccountAchievements(const std::filesystem::path& file, const std::filesystem::path& shared,
                                                 bool first_account);

// The server's last answer, kept beside the account's scores. What another device sent while the game was running is
// added at the next start, before the game reads its profile.
std::optional<AccountProgress> ReadProgressFile(const std::filesystem::path& file);
bool WriteProgressFile(const std::filesystem::path& file, const AccountProgress& progress);

namespace online {

struct ProgressResult : ActionResult {
  AccountProgress progress;  // the server's, with the sent one in it
};
ProgressResult SyncProgress(HttpTransport& transport, const std::string& base_url, const std::string& token,
                            const AccountProgress& progress);

}  // namespace online
}  // namespace gw2
