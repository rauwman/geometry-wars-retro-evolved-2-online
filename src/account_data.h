#pragma once

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "profile_sync.h"

namespace gw2 {

// Scores and progress belong to the online account that played them, not to the installation. The accounts live next
// to the legacy single save:
//
//   <live>/stats.toml                     the legacy save (no account: offline play, unchanged)
//   <live>/accounts/<name>/stats.toml     the bests of one account
//   <live>/accounts/.first_account        the name of the account that took over the legacy save
//   <profile root>/<name>/...             the game's progress of one account (the runtime's own layout)
//
// The first account that signs in takes over what the installation already had (the legacy bests, the newest
// progress of any profile folder). Every later account, whatever its name, starts empty. An account cannot be renamed,
// so the name is the account.

// A name is usable as a folder when it has no path parts.
inline bool AccountNameIsSafe(const std::string& name) {
  if (name.empty() || name == "." || name == "..") return false;
  return name.find_first_of("/\\:*?\"<>|") == std::string::npos;
}

inline std::filesystem::path AccountStatsFile(const std::filesystem::path& live_dir, const std::string& name) {
  return live_dir / "accounts" / name / "stats.toml";
}

// The replays of one account (one file per mode: <view>.gw2r).
inline std::filesystem::path AccountReplayDir(const std::filesystem::path& live_dir, const std::string& name) {
  return live_dir / "accounts" / name / "replays";
}

struct AccountClaim {
  bool first_account = false;  // this account owns the carried-over data (now or since an earlier start)
  bool took_over_now = false;  // this start did the carrying over
  int progress_files = 0;
};

// Run once per start, before the game reads its profile and before the stats file is loaded. Nothing is deleted.
inline AccountClaim ClaimInstallationData(const std::filesystem::path& live_dir, const std::filesystem::path& profile_root,
                                          const std::string& name) {
  namespace fs = std::filesystem;
  AccountClaim claim;
  if (!AccountNameIsSafe(name)) return claim;
  std::error_code ec;
  const fs::path marker = live_dir / "accounts" / ".first_account";
  if (fs::is_regular_file(marker, ec)) {
    std::ifstream in(marker, std::ios::binary);
    std::string owner((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    claim.first_account = (owner == name);
    return claim;
  }

  // No account has claimed anything yet: this one does.
  fs::create_directories(live_dir / "accounts" / name, ec);
  if (ec) return claim;
  const fs::path legacy = live_dir / "stats.toml";
  const fs::path target = AccountStatsFile(live_dir, name);
  std::error_code copy_ec;
  if (fs::is_regular_file(legacy, copy_ec) && !fs::exists(target, copy_ec)) {
    fs::copy_file(legacy, target, fs::copy_options::none, copy_ec);
    if (copy_ec) return claim;  // try again at the next start; nothing is marked yet
  }
  claim.progress_files = SharePlayerProgress(profile_root, name);
  {
    std::ofstream out(marker, std::ios::binary | std::ios::trunc);
    out << name;
    if (!out.good()) return claim;
  }
  claim.first_account = true;
  claim.took_over_now = true;
  return claim;
}

}  // namespace gw2
