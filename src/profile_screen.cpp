#include "profile_screen.h"

#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include <rex/logging.h>

#include "live_fix.h"
#include "options_menu.h"

namespace gw2::profile_screen {
namespace {

std::mutex g_mutex;
online::ProfileCard g_card;  // guarded by g_mutex, like everything below
uint64_t g_game_id = 0;      // whose card it is
uint32_t g_generation = 0;   // a late answer for a card that was closed meanwhile is dropped
bool g_watch = false;        // a replay was chosen on the card
uint64_t g_watch_id = 0;
uint32_t g_watch_mode = 0;

// Loads the card in the background.
void Load(uint64_t game_id, uint32_t generation) {
  std::thread([game_id, generation] {
    auto profile = live::FetchPlayerProfile(game_id);
    if (!profile) REXLOG_INFO("Profile: the card could not be loaded");
    std::lock_guard lock(g_mutex);
    if (generation == g_generation) g_card.Loaded(std::move(profile));
  }).detach();
}

void ChangeFriend(bool add, uint64_t game_id, std::string name, std::string xuid, uint32_t generation) {
  std::thread([add, game_id, name = std::move(name), xuid = std::move(xuid), generation] {
    const std::string problem = add ? live::AddFriend(name) : live::RemoveFriend(xuid);
    REXLOG_INFO("Profile: {} friend: {}", add ? "add" : "remove", problem.empty() ? "done" : problem);
    {
      std::lock_guard lock(g_mutex);
      if (generation != g_generation) return;
      if (!problem.empty()) {
        g_card.FriendChangeFailed(problem);
        return;
      }
    }
    Load(game_id, generation);
  }).detach();
}

}  // namespace

bool Open(uint64_t game_id) {
  if (!game_id || !live::ProfileAvailable()) return false;
  uint32_t generation;
  {
    std::lock_guard lock(g_mutex);
    if (g_card.open()) return true;
    g_card.Open();
    g_game_id = game_id;
    g_watch = false;
    generation = ++g_generation;
  }
  REXLOG_INFO("Profile: card of player {:016X}", game_id);
  OpenOptionsMenuOnPlayer();
  Load(game_id, generation);
  return true;
}

void Close() {
  std::lock_guard lock(g_mutex);
  g_card.Close();
  ++g_generation;
}

online::ProfileCard::Action Press(uint16_t pressed) {
  std::lock_guard lock(g_mutex);
  const online::ProfileCard::Action action = g_card.Press(pressed);
  const online::PlayerProfile& shown = g_card.view().profile;
  if (action == online::ProfileCard::Action::kWatch) {
    g_watch = true;
    g_watch_id = g_game_id;
    g_watch_mode = static_cast<uint32_t>(g_card.watch_view());
  } else if (action == online::ProfileCard::Action::kAddFriend) {
    ChangeFriend(true, g_game_id, shown.name, shown.xuid, g_generation);
  } else if (action == online::ProfileCard::Action::kRemoveFriend) {
    ChangeFriend(false, g_game_id, shown.name, shown.xuid, g_generation);
  }
  return action;
}

void SetCursor(int cursor) {
  std::lock_guard lock(g_mutex);
  g_card.SetCursor(cursor);
}

online::ProfileCard::View Snapshot() {
  std::lock_guard lock(g_mutex);
  return g_card.view();
}

bool TakeWatch(uint64_t* game_id, uint32_t* mode) {
  std::lock_guard lock(g_mutex);
  if (!g_watch || g_card.open()) return false;
  g_watch = false;
  *game_id = g_watch_id;
  *mode = g_watch_mode;
  return true;
}

}  // namespace gw2::profile_screen
