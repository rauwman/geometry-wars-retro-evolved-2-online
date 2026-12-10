#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "online_client.h"

// The player card (A on a leaderboard row): what the server says about a player, and what the card does with the
// controller. Nothing here touches the runtime, so tests\player_profile_tests.cpp covers all of it.
namespace gw2::online {

constexpr int kProfileModes = 6;  // views 0 Deadline, 1 Evolved, 2 Sequence, 3 Waves, 4 Pacifism, 5 King

struct ProfileRecord {
  int64_t score = 0;
  uint32_t rank = 0;
  bool replay = false;
};

enum class Relation { kSelf, kFriends, kSent, kNone };

struct PlayerProfile {
  std::string xuid;  // the server's id, 16 hex digits
  std::string name;
  int64_t member_since = 0;              // unix seconds
  std::optional<uint32_t> overall_rank;  // only with a score in every mode
  Relation relation = Relation::kNone;
  std::array<std::optional<ProfileRecord>, kProfileModes> records;
};

// The answer of GET /v1/profile/<xuid>. Nothing when it is not that.
std::optional<PlayerProfile> ParseProfile(std::string_view json);
// Blocks. Nothing when the server cannot be reached or does not know the player.
std::optional<PlayerProfile> FetchProfile(HttpTransport& transport, const std::string& base_url,
                                          const std::string& token, std::string_view xuid);

std::string MemberSinceText(int64_t unix_seconds);  // "December 2026"
std::string ScoreText(int64_t score);               // "18,966,420"

// The XInput buttons the card listens to.
constexpr uint16_t kCardUp = 0x0001;
constexpr uint16_t kCardDown = 0x0002;
constexpr uint16_t kCardLeft = 0x0004;
constexpr uint16_t kCardRight = 0x0008;
constexpr uint16_t kCardA = 0x1000;
constexpr uint16_t kCardB = 0x2000;

class ProfileCard {
 public:
  enum class State { kClosed, kLoading, kFailed, kReady };
  enum class Action { kNone, kClose, kWatch, kAddFriend, kRemoveFriend };
  static constexpr int kFriendButton = -1;  // the cursor on the button beside the name; 0..5 are the records

  struct View {
    State state = State::kClosed;
    PlayerProfile profile;
    int cursor = 0;
    bool confirming = false;      // "Remove this friend?"
    bool confirm_remove = false;  // which of its two answers is marked; Cancel at first
    bool busy = false;            // a friend change is on its way
    std::string message;          // why the last change did not work
  };

  const View& view() const { return view_; }
  bool open() const { return view_.state != State::kClosed; }
  int watch_view() const { return view_.cursor; }  // the mode to play after kWatch

  void Open();
  void Close() { view_ = {}; }
  // The mouse points at an entry.
  void SetCursor(int cursor) {
    const int first = view_.profile.relation == Relation::kSelf ? 0 : kFriendButton;
    if (view_.state == State::kReady && !view_.confirming && cursor >= first && cursor < kProfileModes) view_.cursor = cursor;
  }
  // The answer for an open card, the first one or a reload after a friend change. Nothing: it could not be loaded.
  void Loaded(std::optional<PlayerProfile> profile);
  // A friend change did not work.
  void FriendChangeFailed(std::string why);

  // `pressed`: the buttons that went down since the last call.
  Action Press(uint16_t pressed);

 private:
  View view_;
};

}  // namespace gw2::online
