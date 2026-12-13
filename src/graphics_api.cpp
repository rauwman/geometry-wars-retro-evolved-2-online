#include "graphics_api.h"

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(gw2_graphics_api, "vulkan", "Geometry Wars",
                      "Windows: vulkan (native renderer) or d3d12 (Xbox 360 GPU emulation)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <dxgi1_6.h>
#include <wrl/client.h>

namespace gw2 {
namespace {

// The few Vulkan declarations needed here; the SDK package ships no Vulkan headers.
using VkInstance = struct VkInstance_T*;
using VkPhysicalDevice = struct VkPhysicalDevice_T*;
using VkResult = int32_t;
using PFN_vkVoidFunction = void(__stdcall*)();

struct VkApplicationInfo {
  int32_t sType = 0;  // VK_STRUCTURE_TYPE_APPLICATION_INFO
  const void* pNext = nullptr;
  const char* pApplicationName = nullptr;
  uint32_t applicationVersion = 0;
  const char* pEngineName = nullptr;
  uint32_t engineVersion = 0;
  uint32_t apiVersion = 0;
};
struct VkInstanceCreateInfo {
  int32_t sType = 1;  // VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO
  const void* pNext = nullptr;
  uint32_t flags = 0;
  const VkApplicationInfo* pApplicationInfo = nullptr;
  uint32_t enabledLayerCount = 0;
  const char* const* ppEnabledLayerNames = nullptr;
  uint32_t enabledExtensionCount = 0;
  const char* const* ppEnabledExtensionNames = nullptr;
};
struct VkPhysicalDeviceIDProperties {
  int32_t sType = 1000071004;  // VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES
  void* pNext = nullptr;
  uint8_t deviceUUID[16];
  uint8_t driverUUID[16];
  uint8_t deviceLUID[8];
  uint32_t deviceNodeMask;
  uint32_t deviceLUIDValid;
};
// VkPhysicalDeviceProperties2: sType, pNext, then VkPhysicalDeviceProperties (under 1 KB). A larger buffer is enough.
struct VkPhysicalDeviceProperties2Buffer {
  int32_t sType = 1000059001;  // VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2
  void* pNext = nullptr;
  alignas(8) uint8_t properties[4096];
};

using GetInstanceProcAddr = PFN_vkVoidFunction(__stdcall*)(VkInstance, const char*);
using CreateInstance = VkResult(__stdcall*)(const VkInstanceCreateInfo*, const void*, VkInstance*);
using DestroyInstance = void(__stdcall*)(VkInstance, const void*);
using EnumeratePhysicalDevices = VkResult(__stdcall*)(VkInstance, uint32_t*, VkPhysicalDevice*);
using GetPhysicalDeviceProperties2 = void(__stdcall*)(VkPhysicalDevice, VkPhysicalDeviceProperties2Buffer*);

struct VulkanDevices {
  bool loaded = false;                      // a Vulkan 1.1 instance could be created
  std::vector<std::vector<uint8_t>> luids;  // per device, in enumeration order; empty if unknown
};

// The devices the Vulkan loader lists, in the order the SDK's vulkan_device index counts them.
const VulkanDevices& ListVulkanDevices() {
  static const VulkanDevices devices = [] {
    VulkanDevices result;
    const HMODULE library = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) {
      return result;
    }
    const auto get_proc =
        reinterpret_cast<GetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(library, "vkGetInstanceProcAddr")));
    const auto create = get_proc ? reinterpret_cast<CreateInstance>(get_proc(nullptr, "vkCreateInstance")) : nullptr;
    VkApplicationInfo application;
    application.apiVersion = (1u << 22) | (1u << 12);  // Vulkan 1.1
    VkInstanceCreateInfo create_info;
    create_info.pApplicationInfo = &application;
    VkInstance instance = nullptr;
    if (!create || create(&create_info, nullptr, &instance) != 0 || !instance) {
      FreeLibrary(library);
      return result;
    }
    const auto destroy = reinterpret_cast<DestroyInstance>(get_proc(instance, "vkDestroyInstance"));
    const auto enumerate = reinterpret_cast<EnumeratePhysicalDevices>(get_proc(instance, "vkEnumeratePhysicalDevices"));
    const auto properties2 =
        reinterpret_cast<GetPhysicalDeviceProperties2>(get_proc(instance, "vkGetPhysicalDeviceProperties2"));
    uint32_t count = 0;
    std::vector<VkPhysicalDevice> physical;
    if (enumerate && enumerate(instance, &count, nullptr) == 0 && count) {
      physical.resize(count);
      if (enumerate(instance, &count, physical.data()) < 0) {
        physical.clear();
      }
      physical.resize(count);
    }
    result.loaded = true;
    for (VkPhysicalDevice device : physical) {
      std::vector<uint8_t> luid;
      if (properties2) {
        VkPhysicalDeviceIDProperties id = {};
        id.sType = 1000071004;
        auto buffer = std::make_unique<VkPhysicalDeviceProperties2Buffer>();
        buffer->pNext = &id;
        properties2(device, buffer.get());
        if (id.deviceLUIDValid) {
          luid.assign(id.deviceLUID, id.deviceLUID + 8);
        }
      }
      result.luids.push_back(std::move(luid));
    }
    if (destroy) {
      destroy(instance, nullptr);
    }
    FreeLibrary(library);
    return result;
  }();
  return devices;
}

}  // namespace

GraphicsApi ConfiguredGraphicsApi() {
  return REXCVAR_GET(gw2_graphics_api) == "d3d12" ? GraphicsApi::kD3D12 : GraphicsApi::kVulkan;
}

GraphicsApi ChosenGraphicsApi() {
  static const GraphicsApi api = [] {
    if (ConfiguredGraphicsApi() == GraphicsApi::kD3D12) {
      return GraphicsApi::kD3D12;
    }
    if (ListVulkanDevices().luids.empty()) {
      REXLOG_WARN("No usable Vulkan graphics card found, using Direct3D 12");
      return GraphicsApi::kD3D12;
    }
    return GraphicsApi::kVulkan;
  }();
  return api;
}

std::optional<int> VulkanDeviceForAdapter(int dxgi_adapter_index) {
  Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
  Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
  DXGI_ADAPTER_DESC1 desc;
  if (dxgi_adapter_index < 0 || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) ||
      factory->EnumAdapters1(UINT(dxgi_adapter_index), &adapter) != S_OK || FAILED(adapter->GetDesc1(&desc))) {
    return std::nullopt;
  }
  uint8_t luid[8];
  static_assert(sizeof(desc.AdapterLuid) == sizeof(luid));
  std::memcpy(luid, &desc.AdapterLuid, sizeof(luid));
  const std::vector<std::vector<uint8_t>>& luids = ListVulkanDevices().luids;
  for (size_t i = 0; i < luids.size(); ++i) {
    if (luids[i].size() == sizeof(luid) && std::memcmp(luids[i].data(), luid, sizeof(luid)) == 0) {
      return int(i);
    }
  }
  return std::nullopt;
}

}  // namespace gw2

#else

namespace gw2 {

GraphicsApi ConfiguredGraphicsApi() {
  return GraphicsApi::kVulkan;
}

GraphicsApi ChosenGraphicsApi() {
  return GraphicsApi::kVulkan;
}

std::optional<int> VulkanDeviceForAdapter(int) {
  return std::nullopt;
}

}  // namespace gw2

#endif

namespace gw2 {

std::string_view GraphicsApiBackend(GraphicsApi api) {
  return api == GraphicsApi::kD3D12 ? "d3d12" : "vulkan";
}

}  // namespace gw2
