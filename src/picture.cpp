#include "picture.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "game_functions.h"
#include "guest_memory.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace gw2::picture {
namespace {
constexpr uint32_t kWidth = 1280, kHeight = 720, kWidthStep = 16;
constexpr double kGameShape = 1.7777777910232544;  // 16:9 as the game writes it

std::atomic<float> g_glow{1.0f};
std::atomic<float> g_darkening{0.0f};  // 0 for the game's own
uint32_t g_width = kWidth;  // does not change while the game runs

}  // namespace

void SetGlow(std::string_view glow) { g_glow = glow == "off" ? 0.0f : glow == "reduced" ? 0.5f : 1.0f; }

void SetHdrBlending(std::string_view blending) {
  // hdr_composite.frag and its counterpart for Direct3D 12 blend in their own ways below 0.
  g_darkening = blending == "smooth" ? -0.5f : blending == "vivid" ? -2.0f : blending == "shadowed" ? 0.5f : 0.0f;
}

std::string SetShape(std::string_view shape) {
  unsigned x = 16, y = 9;
  if (std::sscanf(std::string(shape).c_str(), "%u:%u", &x, &y) != 2 || !x || !y || x > 4 * y || y > x) x = 16, y = 9;
  g_width = uint32_t(std::lround(double(kHeight) * x / y / kWidthStep)) * kWidthStep;
  return std::to_string(g_width) + ":" + std::to_string(kHeight);
}

namespace {
bool FindHdrDisplay() {
#if defined(_WIN32)
  // Any display that is on will do, as the game can move to it. It counts too while Windows has its HDR turned off.
  UINT32 path_count = 0, mode_count = 0;
  if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS) return true;
  std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
  std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
  if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) != ERROR_SUCCESS) return true;
  paths.resize(path_count);
  return std::ranges::any_of(paths, [](const DISPLAYCONFIG_PATH_INFO& path) {
#if defined(NTDDI_WIN11_GE)
    DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2 newer{};  // since 24H2, where the older one also counts displays with many colors
    newer.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO_2, sizeof newer, path.targetInfo.adapterId, path.targetInfo.id};
    if (DisplayConfigGetDeviceInfo(&newer.header) == ERROR_SUCCESS) return bool(newer.highDynamicRangeSupported);
#endif
    DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
    color.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof color, path.targetInfo.adapterId, path.targetInfo.id};
    return DisplayConfigGetDeviceInfo(&color.header) != ERROR_SUCCESS || color.advancedColorSupported;
  });
#else
  if (!std::getenv("GAMESCOPE_WAYLAND_DISPLAY")) return false;  // as in the SDK's Presenter
  void* const driver = dlopen("librexgpu-xenos-vulkan.so", RTLD_NOLOAD | RTLD_LAZY);
  if (!driver) return true;
  const auto offered = reinterpret_cast<int (*)()>(dlsym(driver, "gw2_hdr_offered"));
  dlclose(driver);
  return !offered || offered() != 0;
#endif
}
}  // namespace

bool HdrPossible() {
  using Clock = std::chrono::steady_clock;
  static Clock::time_point asked{};
  static bool possible = true;
  if (const auto now = Clock::now(); now - asked > std::chrono::seconds(2)) asked = now, possible = FindHdrDisplay();
  return possible;
}

void ToGame(float& x, float& y, float window_width, float window_height) {
  constexpr float kFullWidth = 640, kFullHeight = 360;
  const float picture_width = std::min(window_width, window_height * float(g_width) / kHeight), picture_height = picture_width * kHeight / float(g_width);
  // Other shapes show more at the sides, or above and below.
  const float unit = std::min(picture_width / kFullWidth, picture_height / kFullHeight);
  if (unit <= 0) return;
  x = (x - window_width / 2) / unit + kFullWidth / 2, y = (y - window_height / 2) / unit + kFullHeight / 2;
}

int HdrState() {
  using State = int (*)();
#if defined(_WIN32)
  for (const wchar_t* name : {L"rexgpu-xenos-vulkan.dll", L"rexgpu-xenos-d3d12.dll"}) {
    const HMODULE driver = GetModuleHandleW(name);
    const auto state = driver ? reinterpret_cast<State>(reinterpret_cast<void*>(GetProcAddress(driver, "gw2_hdr_state"))) : nullptr;
    if (state) return state();
  }
#else
  if (void* const driver = dlopen("librexgpu-xenos-vulkan.so", RTLD_NOLOAD | RTLD_LAZY)) {
    const auto state = reinterpret_cast<State>(dlsym(driver, "gw2_hdr_state"));
    dlclose(driver);
    if (state) return state();
  }
#endif
  return 0;
}

void Draw(PPCContext& ctx, uint8_t* base) {
  // The strength of the three glows: behind everything, of what is in front, of the map's light.
  constexpr std::array<uint32_t, 3> kStrengths = {0x821B3A30, 0x821B3A64, 0x821B3D94};
  // How much of what is behind it the glow in front takes away. With HDR the game's 0.75 leaves holes in explosions.
  constexpr uint32_t kDarkening = 0x821B3CC4;
  static const bool hdr = HdrState() != 0;  // a window that does not take it gets a normal picture
  const float glow = g_glow, darkening = hdr ? g_darkening.load() : 0.0f;
  // The game finds its own values again afterwards.
  std::array<float, kStrengths.size()> strengths;
  for (size_t i = 0; i < strengths.size(); ++i) strengths[i] = GetFloat(base, kStrengths[i]), PutFloat(base, kStrengths[i], strengths[i] * glow);
  const float own_darkening = GetFloat(base, kDarkening);
  if (darkening != 0.0f) PutFloat(base, kDarkening, darkening);
  sub_820653C8(ctx, base);
  for (size_t i = 0; i < strengths.size(); ++i) PutFloat(base, kStrengths[i], strengths[i]);
  PutFloat(base, kDarkening, own_darkening);
}
}  // namespace gw2::picture

using namespace gw2::picture;

// Creates the graphics device. r7 are the present parameters, which begin with the width and the height of the picture.
REX_EXTERN(__imp__sub_820A1D58);
REX_HOOK_RAW(sub_820A1D58) {
  constexpr uint32_t kWidthAsFloat = 0x821A1D7C;  // the game keeps its own copy
  const uint32_t parameters = ctx.r7.u32;
  if (gw2::GetU32(base, parameters) == kWidth && gw2::GetU32(base, parameters + 4) == kHeight) {
    gw2::PutU32(base, parameters, g_width);
    gw2::PutFloat(base, kWidthAsFloat, float(g_width));
  } else {
    REXLOG_WARN("Picture: the game does not draw 1280x720, its shape stays");
    g_width = kWidth;
  }
  __imp__sub_820A1D58(ctx, base);
}

// Sets a camera: f1 is the angle from top to bottom, f2 the shape. A wider picture shows more at the sides. A narrower
// one shows more above and below, so nothing is cut off.
REX_EXTERN(__imp__sub_8206A300);
REX_HOOK_RAW(sub_8206A300) {
  if (g_width != kWidth && ctx.f2.f64 == kGameShape) {
    const double shape = double(g_width) / kHeight;
    if (shape < kGameShape) ctx.f1.f64 = 2.0 * std::atan(std::tan(ctx.f1.f64 / 2.0) * kGameShape / shape);
    ctx.f2.f64 = shape;
  }
  __imp__sub_8206A300(ctx, base);
}

// Draws a flat picture at x, y with a width and height (f1 to f4), where 640x360 is the whole screen. The first image of
// the game keeps its shape; what other callers draw should cover everything.
REX_EXTERN(__imp__sub_8205D8F8);
REX_HOOK_RAW(sub_8205D8F8) {
  constexpr uint32_t kFirstImage = 0x8207E9E0;  // the caller
  constexpr double kFullWidth = 640.0, kFullHeight = 360.0;
  if (g_width != kWidth && uint32_t(ctx.lr) == kFirstImage && ctx.f3.f64 == kFullWidth && ctx.f4.f64 == kFullHeight) {
    const double part = double(g_width) / kHeight / kGameShape;
    if (part > 1.0) {
      ctx.f3.f64 = kFullWidth / part, ctx.f1.f64 = (kFullWidth - ctx.f3.f64) / 2.0;
    } else {
      ctx.f4.f64 = kFullHeight * part, ctx.f2.f64 = (kFullHeight - ctx.f4.f64) / 2.0;
    }
  }
  __imp__sub_8205D8F8(ctx, base);
}
