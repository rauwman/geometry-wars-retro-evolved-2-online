#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "aspect_ratio.h"
#include "graphics_adapters.h"
#include "launcher_platform.h"

namespace gw2 {

// One choice of a launcher row: the text the settings store keeps and the label the player reads.
struct SettingChoice {
  std::string value;
  std::string label;
};

enum class PageId { kPlay, kDisplay, kGraphics, kGameplay, kControls, kOnline, kAchievements, kAbout };

inline constexpr PageId kPageOrder[] = {PageId::kPlay,     PageId::kDisplay,      PageId::kGraphics,
                                        PageId::kGameplay, PageId::kControls,     PageId::kOnline,
                                        PageId::kAchievements, PageId::kAbout};

std::string_view PageName(PageId page);

// Whether the size fits the display at its scaling, so the game window is not larger than the screen.
bool WindowSizeFits(WindowSize size, const MonitorInfo& display);

// "1280 × 720", followed by the on-screen size when the display is scaled.
std::string WindowSizeLabel(WindowSize size, float scale);

// "Display 2   2560 × 1440". Monitor 0 is the default, which is the primary display.
std::string MonitorLabel(int monitor, const std::vector<MonitorInfo>& monitors);

std::vector<SettingChoice> AspectRatioChoices();

// The picture the game renders at one Render resolution step, for the selected Aspect Ratio.
std::vector<SettingChoice> RenderScaleChoices(AspectRatio aspect = AspectRatio::k16x9);
std::string RenderScaleLabel(int scale, AspectRatio aspect = AspectRatio::k16x9);

std::vector<SettingChoice> InternalRenderScaleChoices();

// One choice per adapter, numbered when two share a name.
std::vector<SettingChoice> GraphicsAdapterChoices(const std::vector<GraphicsAdapter>& adapters);

std::vector<SettingChoice> AntiAliasingChoices();
std::vector<SettingChoice> TextureFilteringChoices();
std::vector<SettingChoice> BloomChoices();
// Windows D3D12 only.
std::vector<SettingChoice> SmoothGlowChoices();
std::vector<SettingChoice> HdrChoices();
std::vector<SettingChoice> GraphicsApiChoices();
std::vector<SettingChoice> HdrPaperWhiteChoices();
std::vector<SettingChoice> HdrPeakChoices();
// Direct3D 12 has Shadowed and Original only. There Shadowed stands for a stored Smooth or Vivid too and keeps it, so
// going back to Vulkan brings that choice back.
std::vector<SettingChoice> HdrGlowBlendingChoices(bool native_renderer, const std::string& stored);
// "Auto", "60 - Original" and the screen's rates above 60. A stored value outside these stays selectable.
std::vector<SettingChoice> FrameRateChoices(const std::vector<int>& screen_rates, int current_rate, int stored);

std::string KeyList(std::string keys);

}  // namespace gw2
