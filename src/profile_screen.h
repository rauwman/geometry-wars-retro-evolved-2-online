#pragma once

#include <cstdint>

#include "player_profile.h"

// The player card behind the "Player" tab of the F1 menu: opened by A on a leaderboard row, loaded from the server in
// the background, driven and drawn by the menu (options_menu.cpp).
namespace gw2::profile_screen {

// Opens the card of the player with this game id and the menu on it. False when signed out: the game's own call goes
// on then.
bool Open(uint64_t game_id);
// The menu closed (or could not open).
void Close();

// A press on the card, as the online::kCard* buttons. After kClose and kWatch the menu closes itself.
online::ProfileCard::Action Press(uint16_t pressed);
// The mouse points at an entry.
void SetCursor(int cursor);

// What to draw. Any thread.
online::ProfileCard::View Snapshot();

// The replay chosen on the card, once the card is closed. For the game thread, which starts it.
bool TakeWatch(uint64_t* game_id, uint32_t* mode);

}  // namespace gw2::profile_screen
