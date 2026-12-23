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

// The value for the composite shader's c3.z, the glow darkening (0.75 in the game). Below 0 the HDR shaders blend with
// their own formulas: in the native Vulkan renderer (patch 0077) Smooth above -1 and Vivid from -1 down, in Direct3D 12
// (patch 0079) Smooth above -0.51 and Vivid from there down. Where the Direct3D 12 shader does not fit, the game's
// formula darkens by the absolute value, so both are about Shadowed. The emulated Vulkan renderer only knows the game's
// formula, so both are Shadowed there.
constexpr float HdrGlowDarkening(HdrGlowBlending mode, bool own_shader, bool d3d12 = false) {
  if (mode == HdrGlowBlending::kOriginal) {
    return 0.75f;
  }
  if (!own_shader || mode == HdrGlowBlending::kShadowed) {
    return 0.5f;
  }
  if (mode == HdrGlowBlending::kVivid) {
    return d3d12 ? -0.53f : -2.0f;
  }
  return -0.5f;
}

}  // namespace gw2
