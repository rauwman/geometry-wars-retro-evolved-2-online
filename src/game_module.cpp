#include "game_module.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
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

#include <rex/chrono.h>
#include <rex/kernel/xboxkrnl.h>
#include <rex/logging/log_category.h>
#include <rex/platform/dynlib.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/image.h>
#include <rex/ppc/mmio.h>

#include "game-code/gw2_module_abi.h"
#include "guest_memory.h"

// The system functions the game calls.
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

// The game draws 1920x1080 on a screen that is HD. Our resolution setting multiplies 1280x720, so the answer is never HD.
REX_EXTERN(VideoMode) {
  const uint32_t mode = ctx.r3.u32;
  __imp__XGetVideoMode(ctx, base);
  PutU32(base, mode + offsetof(rex::kernel::X_VIDEO_MODE, is_hi_def), 0);
}

PPCFunc* Import(std::string_view name, PPCFunc* function) { return name == "XGetVideoMode" ? VideoMode : function; }

PPCFunc* const kImports[] = {
#define GW2_IMPORT(name) Import(#name, __imp__##name),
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

// The addresses are those of the one supported game version.
rex::ppc::PPCImage g_image = {
    .code_base = 0x82030000,
    .code_size = 0x14A1A4,
    .image_base = 0x82000000,
    .image_size = 0x220000,
    .function_table_base = 0x82220000,
    .func_mappings = g_functions.data(),
};
std::span<const uint8_t> g_code;  // the module's translated code

class GameCodeModule final : public rex::kernel::RecompiledModule {
 public:
  GameCodeModule() : RecompiledModule("vector_evolved", g_image) {}
  const rex::ppc::PPCImage& GetImage() const override { return g_image; }  // the base class keeps an early copy
};

void Unimplemented(const char* opcode) { rex::ppc::UnimplementedInstruction(opcode); }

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
    .resolve_indirect = rex::ppc::ResolveFunction,
    .mmio_store = rex::ppc::MMIOStore32,
    .mmio_load = rex::ppc::MMIOLoad32,
    .timebase = rex::Clock::QueryGuestTickCount,
    .trap = rex::ppc::Trap,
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

GameModuleEntry OpenModule(const std::filesystem::path& file, void** image, std::string* error) {
#if defined(_WIN32)
  // Without this Windows shows its own message box for a damaged file and waits for it.
  DWORD mode = 0;
  SetThreadErrorMode(SEM_FAILCRITICALERRORS, &mode);
  const HMODULE library = LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  const DWORD code = GetLastError();
  SetThreadErrorMode(mode, nullptr);
  *image = library;
  if (library == nullptr) {
    *error = "LoadLibrary error " + std::to_string(code);
    return nullptr;
  }
  const auto entry = reinterpret_cast<GameModuleEntry>(reinterpret_cast<void*>(GetProcAddress(library, kGameModuleEntry)));
#else
  void* library = *image = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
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

rex::kernel::RecompiledModule& GameCode() {
  static GameCodeModule module;
  return module;
}

bool GameModuleLoaded() { return g_image.recompiled_code != nullptr; }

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
  void* image = nullptr;
  const GameModuleEntry entry = OpenModule(file, &image, &error);
  if (entry == nullptr) return error;
  const GameModule* module = entry(&kHost);
  if (module == nullptr || module->abi != kGameModuleAbi) return "made for another version of this program";

  size_t count = 0;
  while (module->functions[count].address != 0) ++count;
  if (count == 0 || count >= g_functions.size()) return "unexpected number of functions";
  for (size_t i = 0; i < std::size(kHooks); ++i) *kHooks[i].original = module->originals[i];
  for (size_t i = 0; i < std::size(kCalls); ++i) *kCalls[i] = module->calls[i];
  std::copy_n(module->functions, count, g_functions.begin());
  for (size_t i = 0; i < count; ++i) {
    const auto hook = std::ranges::find(kHooks, uint32_t(g_functions[i].address), &Hook::address);
    if (hook != std::end(kHooks)) g_functions[i].host = kHookFunctions[hook - kHooks];
  }
#if defined(_WIN32)
  g_code = rex::platform::FindImageSection(image, "rexguest");
#else
  g_code = {module->code_begin, module->code_end};
#endif
  if (g_code.empty()) return "no code section";
  std::memcpy(g_image.section_digest.data(), module->section_digest, g_image.section_digest.size());
  g_image.call_usage = module->call_usage;
  g_image.recompiled_code = [] { return g_code; };
  REXLOG_INFO("Game code: {} functions loaded", count);
  return {};
}

}  // namespace gw2
