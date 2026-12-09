#pragma once

#include <cstdint>

#include <rex/ppc/func.h>

namespace gw2::leaderboard {

// Called with every pad read the game makes (after the replay code). On the game's own leaderboard screen, Y plays the
// replay of the selected row: the replay is fetched in the background, played as a viewer round, and the leaderboard
// opens again afterwards.
void OnPad(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state);

}  // namespace gw2::leaderboard
