#pragma once
// Adds to the game's leaderboard screen: Y plays the replay of the selected row, the right stick reports one that was
// watched, and A opens the player card in the menu.
#include <cstdint>

#include <rex/ppc/context.h>

namespace gw2::leaderboard {
// Every pad read of the game, after the replay code.
void OnPad(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state);
// Plays a replay of the player whose card was opened last. Once the menu is closed, any thread.
void WatchFromCard(uint32_t mode);
}  // namespace gw2::leaderboard
