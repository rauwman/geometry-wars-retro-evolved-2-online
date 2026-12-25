#include "graphics_cards.h"

#include <array>
#include <cstddef>
#include <cstdint>

#ifdef _WIN32
#include <windows.h>
#include <dxgi.h>
#else
#include <dlfcn.h>
#endif

namespace gw2 {
namespace {
#ifndef _WIN32
#define VKAPI_PTR
#else
#define VKAPI_PTR __stdcall
#endif

// The few parts of Vulkan this needs. The program itself does not link to it.
struct InstanceInfo {
  uint32_t type = 1;  // VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO
  const void* next = nullptr;
  uint32_t flags = 0;
  const void* application = nullptr;
  uint32_t layer_count = 0;
  const char* const* layers = nullptr;
  uint32_t extension_count = 0;
  const char* const* extensions = nullptr;
};
using Create = int32_t(VKAPI_PTR*)(const InstanceInfo*, const void*, void**);
using Destroy = void(VKAPI_PTR*)(void*, const void*);
using Enumerate = int32_t(VKAPI_PTR*)(void*, uint32_t*, void**);
using Describe = void(VKAPI_PTR*)(void*, void*);
constexpr size_t kNameAt = 20, kNameSize = 256, kPropertiesSize = 824;  // of VkPhysicalDeviceProperties

std::vector<std::string> ListVulkan() {
  std::vector<std::string> names;
#ifdef _WIN32
  const HMODULE library = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  const auto find = [&](const char* name) { return reinterpret_cast<void*>(GetProcAddress(library, name)); };
#else
  void* const library = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
  const auto find = [&](const char* name) { return dlsym(library, name); };
#endif
  if (!library) return names;  // stays loaded: the game may use it already
  const auto create = reinterpret_cast<Create>(find("vkCreateInstance"));
  const auto destroy = reinterpret_cast<Destroy>(find("vkDestroyInstance"));
  const auto enumerate = reinterpret_cast<Enumerate>(find("vkEnumeratePhysicalDevices"));
  const auto describe = reinterpret_cast<Describe>(find("vkGetPhysicalDeviceProperties"));
  void* instance = nullptr;
  const InstanceInfo info;
  if (!create || !destroy || !enumerate || !describe || create(&info, nullptr, &instance) != 0) return names;
  std::array<void*, 16> cards{};
  uint32_t count = uint32_t(cards.size());
  if (enumerate(instance, &count, cards.data()) >= 0) {
    for (uint32_t i = 0; i < count; ++i) {
      alignas(16) std::array<char, 2 * kPropertiesSize> properties{};
      describe(cards[i], properties.data());
      properties[kNameAt + kNameSize - 1] = 0;
      names.emplace_back(properties.data() + kNameAt);
    }
  }
  destroy(instance, nullptr);
  return names;
}

#ifdef _WIN32
std::vector<std::string> ListDirect3D() {
  std::vector<std::string> names;
  const HMODULE library = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  const auto create = library ? reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(GetProcAddress(library, "CreateDXGIFactory1")) : nullptr;
  IDXGIFactory1* factory = nullptr;
  if (!create || FAILED(create(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return names;
  IDXGIAdapter1* card = nullptr;
  for (UINT i = 0; factory->EnumAdapters1(i, &card) == S_OK; ++i) {
    DXGI_ADAPTER_DESC1 about{};
    card->GetDesc1(&about);
    card->Release();
    if (about.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) break;  // Windows lists its own renderer last
    std::array<char, 400> name{};
    WideCharToMultiByte(CP_UTF8, 0, about.Description, -1, name.data(), int(name.size()) - 1, nullptr, nullptr);
    names.emplace_back(name.data());
  }
  factory->Release();
  return names;
}
#endif
}  // namespace

std::vector<std::string> ListGraphicsCards([[maybe_unused]] bool direct3d) {
#ifdef _WIN32
  if (direct3d) return ListDirect3D();
#endif
  return ListVulkan();
}
}  // namespace gw2
