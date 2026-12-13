#include "game_module.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string_view>
#include <unordered_map>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <rex/chrono/clock.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/mmio_handler.h>
#include <rex/thread/mutex.h>

#include "game-code/gw2_module_abi.h"

// The system functions the game calls. Some are this program's own replacements (aspect_render.cpp, window_host.cpp).
#define GW2_IMPORT(name) REX_EXTERN(__imp__##name);
#include "game-code/gw2_imports.inc"
#undef GW2_IMPORT

// Set by LoadGameModule. The hooks in this program call the original code through these names.
namespace {
#define GW2_HOOK(address) PPCFunc* g_original_##address;
#define GW2_CALL(address) PPCFunc* g_call_##address;
#include "game-code/gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL
}  // namespace

#define GW2_HOOK(address)   \
  REX_EXTERN(sub_##address); \
  REX_EXTERN(__imp__sub_##address) { [[clang::musttail]] return g_original_##address(ctx, base); }
#define GW2_CALL(address) \
  REX_EXTERN(sub_##address) { [[clang::musttail]] return g_call_##address(ctx, base); }
#include "game-code/gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL

namespace gw2 {
namespace {

PPCFunc* const kImports[] = {
#define GW2_IMPORT(name) __imp__##name,
#include "game-code/gw2_imports.inc"
#undef GW2_IMPORT
};

struct Hook {
  uint32_t address;
  PPCFunc** original;
};
constexpr Hook kHooks[] = {
#define GW2_HOOK(address) {0x##address, &g_original_##address},
#define GW2_CALL(address)
#include "game-code/gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL
};
PPCFunc* const kHookFunctions[] = {
#define GW2_HOOK(address) sub_##address,
#define GW2_CALL(address)
#include "game-code/gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL
};
PPCFunc** const kCalls[] = {
#define GW2_HOOK(address)
#define GW2_CALL(address) &g_call_##address,
#include "game-code/gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL
};

// Room for every function of the one supported game version, and the closing entry.
std::array<PPCFuncMapping, 8192> g_functions{};

void MmioStore(uint32_t address, uint32_t value) {
  rex::runtime::MMIOHandler::global_handler()->CheckStore(address, value);
}

uint32_t MmioLoad(uint32_t address) {
  uint32_t value = 0;
  rex::runtime::MMIOHandler::global_handler()->CheckLoad(address, &value);
  return value;
}

uint64_t Timebase() { return rex::chrono::Clock::QueryGuestTickCount(); }

std::atomic<int32_t> g_global_lock_count{0};

uint64_t CheckGlobalLock() {
  const auto lock = rex::thread::global_critical_region::AcquireDirect();
  return g_global_lock_count.load() ? 0 : 0x8000;
}

void EnterGlobalLock() {
  rex::thread::global_critical_region::mutex().lock();
  g_global_lock_count.fetch_add(1);
}

void LeaveGlobalLock() {
  g_global_lock_count.fetch_sub(1);
  rex::thread::global_critical_region::mutex().unlock();
}

void Trap(uint16_t type, uint8_t* base, uint32_t text, uint32_t length) {
  if (type == 20 || type == 26) {
    REXCPU_DEBUG("(service trap) {}", std::string_view(reinterpret_cast<const char*>(base) + text, length));
  } else if (type != 25) {
    REXCPU_WARN("tw/td trap hit (type {})", type);
  }
}

void Unimplemented(const char* opcode) {
  REXCPU_ERROR("Unimplemented PPC instruction: {}", opcode);
  rex::FlushLogging();
  std::abort();
}

void* JumpSlot(uint32_t guest_buffer) {
  struct alignas(16) Slot {
    std::byte bytes[kJumpSlotSize];
  };
  static thread_local std::unordered_map<uint32_t, Slot> slots;
  return slots[guest_buffer].bytes;
}

const GameModuleHost kHost = {
    .abi = kGameModuleAbi,
    .imports = kImports,
    .hooks = kHookFunctions,
    .resolve_indirect = rex::runtime::ResolveIndirectFunction,
    .mmio_store = MmioStore,
    .mmio_load = MmioLoad,
    .timebase = Timebase,
    .check_global_lock = CheckGlobalLock,
    .enter_global_lock = EnterGlobalLock,
    .leave_global_lock = LeaveGlobalLock,
    .trap = Trap,
    .unimplemented = Unimplemented,
    .jump_slot = JumpSlot,
    .fma = [](double a, double b, double c) { return std::fma(a, b, c); },
    .log2f = [](float value) { return std::log2(value); },
    .exp2f = [](float value) { return std::exp2(value); },
    .memcpy = std::memcpy,
    .memmove = std::memmove,
    .memset = std::memset,
    .memcmp = std::memcmp,
};

GameModuleEntry OpenModule(const std::filesystem::path& file, std::string* error) {
#if defined(_WIN32)
  // Without this Windows shows its own message box for a damaged file and waits for it.
  DWORD mode = 0;
  SetThreadErrorMode(SEM_FAILCRITICALERRORS, &mode);
  const HMODULE library = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  const DWORD code = GetLastError();
  SetThreadErrorMode(mode, nullptr);
  if (library == nullptr) {
    *error = "LoadLibrary error " + std::to_string(code);
    return nullptr;
  }
  const auto entry = reinterpret_cast<GameModuleEntry>(reinterpret_cast<void*>(GetProcAddress(library, kGameModuleEntry)));
#else
  void* library = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
  if (library == nullptr) {
    *error = dlerror();
    return nullptr;
  }
  const auto entry = reinterpret_cast<GameModuleEntry>(dlsym(library, kGameModuleEntry));
#endif
  if (entry == nullptr) *error = "not a game module";
  return entry;
}

}  // namespace

const rex::PPCImageInfo& GameImage() {
  static const rex::PPCImageInfo image = {
      .code_base = 0x82030000,
      .code_size = 0x14A1A4,
      .image_base = 0x82000000,
      .image_size = 0x220000,
      .func_mappings = g_functions.data(),
      .rexcrt_heap = false,
  };
  return image;
}

bool GameModuleLoaded() { return g_functions[0].guest != 0; }

bool LoadMadeGameCode(const GameCodePaths& paths) {
  const std::string key = GameCodeKey(paths);
  const std::filesystem::path file = GameCodeFile(paths, key);
  std::error_code ec;
  if (key.empty() || !std::filesystem::is_regular_file(file, ec)) return false;
  const std::string error = LoadGameModule(file);
  if (error.empty()) return true;
  REXLOG_WARN("Game code: {} cannot be used ({}), making it again", key, error);
  std::filesystem::remove(file, ec);
  return false;
}

std::string LoadGameModule(const std::filesystem::path& file) {
  if (GameModuleLoaded()) return {};
  std::string error;
  const GameModuleEntry entry = OpenModule(file, &error);
  if (entry == nullptr) return error;
  const GameModule* module = entry(&kHost);
  if (module == nullptr || module->abi != kGameModuleAbi) return "made for another version of this program";

  size_t count = 0;
  while (module->functions[count].guest != 0) ++count;
  if (count == 0 || count >= g_functions.size()) return "unexpected number of functions";
  for (size_t i = 0; i < std::size(kHooks); ++i) *kHooks[i].original = module->originals[i];
  for (size_t i = 0; i < std::size(kCalls); ++i) *kCalls[i] = module->calls[i];
  std::copy_n(module->functions, count, g_functions.begin());
  for (size_t i = 0; i < count; ++i) {
    const auto hook = std::ranges::find(kHooks, uint32_t(g_functions[i].guest), &Hook::address);
    if (hook != std::end(kHooks)) g_functions[i].host = kHookFunctions[hook - kHooks];
  }
  REXLOG_INFO("Game code: {} functions loaded", count);
  return {};
}

}  // namespace gw2
