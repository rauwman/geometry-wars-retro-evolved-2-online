#pragma once
// HDR output: the picture goes to the display as scRGB, linear light where 1.0 is 80 nits.
#include <algorithm>
#include <cstdint>

#if defined(_WIN32)
#include <cwchar>
#include <vector>

#include <dxgi1_6.h>
#include <wrl/client.h>
#endif

namespace gw2 {

// What the display says about itself; 0 where it says nothing.
struct HdrDisplay {
  bool active = false;  // shows HDR now
  float peak_nits = 0.0f;
  float white_nits = 0.0f;  // the brightness Windows gives the white of programs without HDR
  bool advanced_color = false;  // runs with HDR or with the color management of Windows, so with more than 8 bits
};

// The constants of the shaders that make scRGB from the picture (Vulkan: command_processor.cpp, Direct3D 12:
// hdr_output.hlsl).
struct HdrConstants {
  uint32_t size[2];
  float paper_white;  // scRGB value of the game's white and of the menu
  float peak;         // scRGB value nothing goes past
  float strength;     // of what is brighter than white
  float saturation;   // 0: very bright light turns white, 1: it keeps its color
  uint32_t gamma_space;  // the window has no HDR: the result is a normal picture
};

// White and peak in nits, 0 for what the display says.
inline HdrConstants MakeHdrConstants(const HdrDisplay& display, float white_nits, float peak_nits, float strength, float saturation) {
  constexpr float kUnit = 80.0f, kUsualWhite = 200.0f, kUsualPeak = 1000.0f;
  const auto first = [](float a, float b, float c) { return a > 0.0f ? a : b > 0.0f ? b : c; };
  HdrConstants c{{0, 0}, 1.0f, 1.0f, strength, saturation, 0};
  if (display.active) {
    c.paper_white = std::max(first(white_nits, display.white_nits, kUsualWhite) / kUnit, 1.0f);
    c.peak = std::max(first(peak_nits, display.peak_nits, kUsualPeak) / kUnit, c.paper_white);
  }
  return c;
}

#if defined(_WIN32)
// The display the window is on.
inline HdrDisplay FindHdrDisplay(void* window) {
  HdrDisplay result;
  const HMONITOR monitor = MonitorFromWindow(static_cast<HWND>(window), MONITOR_DEFAULTTONEAREST);
  DXGI_OUTPUT_DESC1 found{};
  Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return result;
  Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
  for (UINT a = 0; !found.Monitor && SUCCEEDED(factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf())); ++a) {
    Microsoft::WRL::ComPtr<IDXGIOutput> output;
    for (UINT o = 0; !found.Monitor && SUCCEEDED(adapter->EnumOutputs(o, output.ReleaseAndGetAddressOf())); ++o) {
      Microsoft::WRL::ComPtr<IDXGIOutput6> newer;
      DXGI_OUTPUT_DESC1 desc;
      if (SUCCEEDED(output.As(&newer)) && SUCCEEDED(newer->GetDesc1(&desc)) && desc.Monitor == monitor) found = desc;
    }
  }
  if (!found.Monitor) return result;
  result.active = found.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
  result.peak_nits = found.MaxLuminance;

  UINT32 path_count = 0, mode_count = 0;
  if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS) return result;
  std::vector<DISPLAYCONFIG_PATH_INFO> paths(path_count);
  std::vector<DISPLAYCONFIG_MODE_INFO> modes(mode_count);
  if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr) != ERROR_SUCCESS) return result;
  for (UINT32 i = 0; i < path_count; ++i) {
    DISPLAYCONFIG_SOURCE_DEVICE_NAME name{};
    name.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof name, paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id};
    if (DisplayConfigGetDeviceInfo(&name.header) != ERROR_SUCCESS || std::wcscmp(name.viewGdiDeviceName, found.DeviceName)) continue;
    DISPLAYCONFIG_SDR_WHITE_LEVEL white{};
    white.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SDR_WHITE_LEVEL, sizeof white, paths[i].targetInfo.adapterId, paths[i].targetInfo.id};
    if (DisplayConfigGetDeviceInfo(&white.header) == ERROR_SUCCESS) result.white_nits = float(white.SDRWhiteLevel) * 0.08f;  // in thousandths of 80 nits
    DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO color{};
    color.header = {DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO, sizeof color, paths[i].targetInfo.adapterId, paths[i].targetInfo.id};
    result.advanced_color = DisplayConfigGetDeviceInfo(&color.header) == ERROR_SUCCESS && color.advancedColorEnabled;
    break;
  }
  return result;
}
#endif

}  // namespace gw2
