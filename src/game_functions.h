#pragma once
// The game functions this program replaces or calls, by address. A new one goes into game-code/gw2_hooks.inc.
#include <rex/ppc/context.h>
#include <rex/ppc/recompiled_code.h>

#define GW2_HOOK(address)    \
  REX_EXTERN(sub_##address); \
  REX_EXTERN(__imp__sub_##address);
#define GW2_CALL(address) REX_EXTERN(sub_##address);
#include "game-code/gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL
