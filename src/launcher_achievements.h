#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <rex/system/achievement_store.h>

namespace gw2 {

struct AchievementEntry {
  rex::system::AchievementInfo info;
  bool unlocked = false;
  uint64_t unlocked_at = 0;  // FILETIME; 0 when locked or not known
};

struct AchievementTotals {
  int total = 0;
  int unlocked = 0;
  int gamerscore_total = 0;
  int gamerscore_earned = 0;
};

// The title's achievements with their unlock state, in the title's order.
template <typename Manager>
std::vector<AchievementEntry> LoadAchievementEntries(const Manager& manager) {
  std::vector<AchievementEntry> entries;
  for (rex::system::AchievementInfo& info : manager.ListAchievements()) {
    const uint32_t id = info.id;
    const bool unlocked = manager.IsUnlocked(id);
    entries.push_back({std::move(info), unlocked, unlocked ? manager.GetUnlockTime(id) : 0});
  }
  return entries;
}

AchievementTotals TotalAchievements(const std::vector<AchievementEntry>& entries);

// The unlocked description once earned; the locked one while it is not, falling back to the unlocked
// description when the title has no locked text.
const std::string& AchievementDescription(const AchievementEntry& entry);

// "Locked", "Unlocked 16 Oct 2026" in local time, or "Unlocked" when the time is not known.
std::string AchievementStateText(const AchievementEntry& entry);

}  // namespace gw2
