#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

#include <rex/cvar.h>
#include <rex/hook.h>

#include "bloom_rules.h"
#include "guest_memory.h"
#include "hdr_glow_blending.h"
#include "launcher_cvars.h"

REXCVAR_DEFINE_STRING(gw2_bloom, "original", "Geometry Wars", "Bloom glow: original, reduced or off");
REXCVAR_DEFINE_STRING(gw2_hdr_glow_blending, "smooth", "Geometry Wars",
                      "How enemies stand out from bright explosions in HDR: smooth, vivid, shadowed or original; "
                      "smooth and vivid need Direct3D 12 or the native renderer");
REXCVAR_DECLARE(bool, hdr_output);

namespace {

// Value fields of Render.BloomBg, Render.BloomFg and MapLight.Bloom.
constexpr std::array<uint32_t, 3> kBloomGainAddresses = {0x821B3A30, 0x821B3A64, 0x821B3D94};

// Value field of the glow darkening: the glow in front takes the picture behind it away, by the sum of its colors times
// this value (0.75, the composite shader's c3.z). In HDR the sum goes past 1.0 and leaves hard-edged holes in an
// explosion, so gw2_hdr_glow_blending chooses the value there (hdr_glow_blending.h).
constexpr uint32_t kGlowDarkeningAddress = 0x821B3CC4;

float LoadFloat(const uint8_t* base, uint32_t addr) {
  return std::bit_cast<float>(gw2::LoadBE32(base, addr));
}

void StoreFloat(uint8_t* base, uint32_t addr, float value) {
  gw2::StoreBE32(base, addr, std::bit_cast<uint32_t>(value));
}

}  // namespace

// The scales apply to this call only, so the stored tuning values are the game's again afterwards.
REX_EXTERN(__imp__sub_820653C8);
REX_HOOK_RAW(sub_820653C8) {
  const float scale = gw2::bloom::Scale(gw2::bloom::ParseMode(REXCVAR_GET(gw2_bloom)));
  // The first value stays, as in the presenter: a later change of HDR waits for a restart.
  static const bool hdr = REXCVAR_GET(hdr_output);
  if (scale == 1.0f && !hdr) {
    __imp__sub_820653C8(ctx, base);
    return;
  }

  std::array<float, kBloomGainAddresses.size()> original{};
  for (std::size_t i = 0; i < kBloomGainAddresses.size(); ++i) {
    original[i] = LoadFloat(base, kBloomGainAddresses[i]);
    StoreFloat(base, kBloomGainAddresses[i], original[i] * scale);
  }
  const float original_darkening = LoadFloat(base, kGlowDarkeningAddress);
  if (hdr) {
    static const bool own_shader = gw2::HdrGlowBlendingAvailable();
    static const bool d3d12 = gw2::ChosenGraphicsApi() == gw2::GraphicsApi::kD3D12;
    StoreFloat(base, kGlowDarkeningAddress,
               gw2::HdrGlowDarkening(gw2::ParseHdrGlowBlending(REXCVAR_GET(gw2_hdr_glow_blending)), own_shader, d3d12));
  }
  __imp__sub_820653C8(ctx, base);
  StoreFloat(base, kGlowDarkeningAddress, original_darkening);
  for (std::size_t i = 0; i < kBloomGainAddresses.size(); ++i) {
    StoreFloat(base, kBloomGainAddresses[i], original[i]);
  }
}
