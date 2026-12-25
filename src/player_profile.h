#pragma once
// What the server tells about one player, for the player card.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "online_client.h"

namespace gw2::online {

struct ProfileRecord {
  int64_t score = 0;
  uint32_t rank = 0;
  bool replay = false;
};

enum class Relation { kSelf, kFriends, kSent, kNone };

struct PlayerProfile {
  std::string xuid;  // the server's id, 16 hex digits
  std::string name;
  int64_t member_since = 0;              // seconds since 1970
  std::optional<uint32_t> overall_rank;  // only with a score in every mode
  Relation relation = Relation::kNone;
  std::array<std::optional<ProfileRecord>, 6> records;  // by the number of the mode's leaderboard
};

// The answer of GET /v1/profile/<xuid>. Nothing when it is not that.
std::optional<PlayerProfile> ParseProfile(std::string_view json);
// Waits for the server. Nothing when it cannot be reached or does not know the player.
std::optional<PlayerProfile> FetchProfile(HttpTransport& transport, const std::string& base_url, const std::string& token,
                                          std::string_view xuid);
std::string MonthAndYear(int64_t seconds);  // "December 2026"

}  // namespace gw2::online
