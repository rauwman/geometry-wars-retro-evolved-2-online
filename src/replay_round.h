#pragma once

#include <cstdint>

#include <rex/ppc/func.h>

namespace gw2::replay {

// Called by the guest's XInputGetState hook after the real read, before anything else changes the state. While a round
// is recorded or replayed (GW2_REPLAY_ROUND_RECORD / GW2_REPLAY_ROUND_PLAY), it writes or replaces user 0's pad state.
// Does nothing otherwise.
void ObserveGuestInput(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state);

}  // namespace gw2::replay
