// The game module's side of gw2_module_abi.h. Compiled together with the generated code.
#include "gw2_module.h"

const gw2::GameModuleHost* gw2_host = nullptr;

#if !defined(_WIN32)
extern "C" __attribute__((visibility("hidden"))) const uint8_t __start_rexguest[], __stop_rexguest[];
#endif

namespace {

enum Import {
#define GW2_IMPORT(name) kImport_##name,
#include "gw2_imports.inc"
#undef GW2_IMPORT
};

enum Hook {
#define GW2_HOOK(address) kHook_##address,
#define GW2_CALL(address)
#include "gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL
};

}  // namespace

#define GW2_IMPORT(name) \
  REX_EXTERN(__imp__##name) { [[clang::musttail]] return gw2_host->imports[kImport_##name](ctx, base); }
#include "gw2_imports.inc"
#undef GW2_IMPORT

// Stronger than the generated code's own weak name for the function, so the game's calls end up in the program.
#define GW2_HOOK(address)          \
  REX_EXTERN(__imp__sub_##address); \
  REX_EXTERN(sub_##address) { [[clang::musttail]] return gw2_host->hooks[kHook_##address](ctx, base); }
#define GW2_CALL(address) REX_EXTERN(sub_##address);
#include "gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL

extern "C" {
void* memcpy(void* dest, const void* source, size_t size) noexcept { return gw2_host->memcpy(dest, source, size); }
void* memmove(void* dest, const void* source, size_t size) noexcept { return gw2_host->memmove(dest, source, size); }
void* memset(void* dest, int value, size_t size) noexcept { return gw2_host->memset(dest, value, size); }
int memcmp(const void* a, const void* b, size_t size) noexcept { return gw2_host->memcmp(a, b, size); }
double fma(double a, double b, double c) noexcept { return gw2_host->fma(a, b, c); }
float log2f(float value) noexcept { return gw2_host->log2f(value); }
float exp2f(float value) noexcept { return gw2_host->exp2f(value); }
}

namespace {

PPCFunc* const kOriginals[] = {
#define GW2_HOOK(address) __imp__sub_##address,
#define GW2_CALL(address)
#include "gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL
};

PPCFunc* const kCalls[] = {
#define GW2_HOOK(address)
#define GW2_CALL(address) sub_##address,
#include "gw2_hooks.inc"
#undef GW2_HOOK
#undef GW2_CALL
};

#if defined(_WIN32)
constexpr const uint8_t *kCodeBegin = nullptr, *kCodeEnd = nullptr;
#else
#define kCodeBegin __start_rexguest
#define kCodeEnd __stop_rexguest
#endif

const gw2::GameModule kModule = {gw2::kGameModuleAbi, kPPCFuncMappings, kPPCCallUsage,
                                 kPPCImageConfig.section_digest.data(), kOriginals, kCalls, kCodeBegin, kCodeEnd};

}  // namespace

#if defined(_WIN32)
#define GW2_EXPORT __declspec(dllexport)
#else
#define GW2_EXPORT __attribute__((visibility("default")))
#endif

extern "C" GW2_EXPORT const gw2::GameModule* gw2_game_module(const gw2::GameModuleHost* host) {
  if (host == nullptr || host->abi != gw2::kGameModuleAbi) return nullptr;
  gw2_host = host;
  return &kModule;
}
