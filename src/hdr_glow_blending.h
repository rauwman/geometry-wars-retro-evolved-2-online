#pragma once

#include <initializer_list>
#include <string_view>

namespace gw2 {

// How enemies and particles stand out from bright explosions in HDR.
enum class HdrGlowBlending { kSmooth, kVivid, kShadowed, kOriginal };

constexpr std::string_view HdrGlowBlendingName(HdrGlowBlending mode) {
  switch (mode) {
    case HdrGlowBlending::kSmooth:
      return "smooth";
    case HdrGlowBlending::kVivid:
      return "vivid";
    case HdrGlowBlending::kShadowed:
      return "shadowed";
    case HdrGlowBlending::kOriginal:
      return "original";
  }
  return "smooth";
}

// Anything that is not a known name is Smooth, the default.
constexpr HdrGlowBlending ParseHdrGlowBlending(std::string_view value) {
  for (const HdrGlowBlending mode : {HdrGlowBlending::kVivid, HdrGlowBlending::kShadowed, HdrGlowBlending::kOriginal}) {
    if (value == HdrGlowBlendingName(mode)) {
      return mode;
    }
  }
  return HdrGlowBlending::kSmooth;
}

// The value for the composite shader's c3.z, the glow darkening (0.75 in the game). Below 0 the native renderer's HDR
// shader blends with its own formula: Smooth above -1, Vivid from -1 down (patch 0077, hdr_composite.frag). Every other
// renderer only knows the game's formula, so Smooth and Vivid are Shadowed there.
constexpr float HdrGlowDarkening(HdrGlowBlending mode, bool native_renderer) {
  if (mode == HdrGlowBlending::kOriginal) {
    return 0.75f;
  }
  if (!native_renderer || mode == HdrGlowBlending::kShadowed) {
    return 0.5f;
  }
  return mode == HdrGlowBlending::kVivid ? -2.0f : -0.5f;
}

}  // namespace gw2
