#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace gw2 {

// The graphics API the GPU plugin draws with on Windows: Vulkan (the native renderer, the default) or Direct3D 12
// (Xbox 360 GPU emulation). Linux always uses Vulkan.
enum class GraphicsApi { kVulkan, kD3D12 };

// Reads gw2_graphics_api ("vulkan" or "d3d12"). Unknown values mean Vulkan.
GraphicsApi ConfiguredGraphicsApi();

// The API this run uses: the configured one, or Direct3D 12 when Vulkan has no usable device on this PC. Decided once.
GraphicsApi ChosenGraphicsApi();

// The backend name the GPU plugin takes: "vulkan" or "d3d12".
std::string_view GraphicsApiBackend(GraphicsApi api);

// The Vulkan device index (vulkan_device) of the DXGI adapter with this index, matched by LUID, or none.
std::optional<int> VulkanDeviceForAdapter(int dxgi_adapter_index);

}  // namespace gw2
