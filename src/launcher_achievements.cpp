#include "launcher_achievements.h"

#include <ctime>

namespace gw2 {

AchievementTotals TotalAchievements(const std::vector<AchievementEntry>& entries) {
  AchievementTotals totals;
  for (const AchievementEntry& entry : entries) {
    const int gamerscore = static_cast<int>(entry.info.gamerscore);
    ++totals.total;
    totals.gamerscore_total += gamerscore;
    if (entry.unlocked) {
      ++totals.unlocked;
      totals.gamerscore_earned += gamerscore;
    }
  }
  return totals;
}

const std::string& AchievementDescription(const AchievementEntry& entry) {
  if (entry.unlocked || entry.info.unachieved_description.empty()) {
    return entry.info.description;
  }
  return entry.info.unachieved_description;
}

std::string AchievementStateText(const AchievementEntry& entry) {
  if (!entry.unlocked) {
    return "Locked";
  }
  // A FILETIME counts 100 ns steps from 1601.
  constexpr uint64_t kStepsPerSecond = 10'000'000;
  constexpr uint64_t kUnixEpochSeconds = 11'644'473'600;
  const uint64_t seconds = entry.unlocked_at / kStepsPerSecond;
  if (seconds <= kUnixEpochSeconds) {
    return "Unlocked";
  }
  const time_t time = static_cast<time_t>(seconds - kUnixEpochSeconds);
  std::tm local{};
#if defined(_WIN32)
  if (localtime_s(&local, &time) != 0) return "Unlocked";
#else
  if (!localtime_r(&time, &local)) return "Unlocked";
#endif
  static const char* const kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  return "Unlocked " + std::to_string(local.tm_mday) + " " + kMonths[local.tm_mon] + " " +
         std::to_string(local.tm_year + 1900);
}

}  // namespace gw2
