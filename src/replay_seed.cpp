// Replay diagnostics: the seed of the game's random number generator.
//
// The game seeds one Mersenne Twister at startup (sub_82037C20 calls sub_82030010 with a value read from a guest
// object). The seed differs on every launch. GW2_REPLAY_SEED=<number> (decimal or 0x hexadecimal) replaces it, so two
// runs start with the same generator. Without the variable only the seed in use is logged.
#include <cstdint>
#include <cstdlib>

#include <rex/hook.h>
#include <rex/logging.h>

namespace {

bool ReadSeedOverride(uint32_t& seed) {
  const char* text = std::getenv("GW2_REPLAY_SEED");
  if (!text || !*text) {
    return false;
  }
  char* end = nullptr;
  const unsigned long long value = std::strtoull(text, &end, 0);
  if (end == text || *end != '\0') {
    REXLOG_ERROR("GW2_REPLAY_SEED is not a number, ignored: {}", text);
    return false;
  }
  seed = static_cast<uint32_t>(value);
  return true;
}

}  // namespace

// r3 is the generator state, r4 the seed.
REX_EXTERN(__imp__sub_82030010);
REX_HOOK_RAW(sub_82030010) {
  uint32_t seed = ctx.r4.u32;
  if (ReadSeedOverride(seed)) {
    REXLOG_INFO("Random seed {} replaced by {} (GW2_REPLAY_SEED)", ctx.r4.u32, seed);
    ctx.r4.u64 = seed;
  } else {
    REXLOG_INFO("Random seed {} (set GW2_REPLAY_SEED to reuse it)", seed);
  }
  __imp__sub_82030010(ctx, base);
}
