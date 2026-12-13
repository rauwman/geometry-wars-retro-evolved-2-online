// Native renderer (gw2_renderer=native, the default): hands the calls the game makes to its D3D library to the GPU
// plugin, which draws them itself instead of emulating the Xbox 360 GPU (patches/rexglue-sdk/0072). Without the native
// renderer the plugin ignores the calls. The original functions always run, so nothing changes for the game.
#include <cstdint>

#include <rex/hook.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

// As gw2::Call in the plugin's native_renderer.h.
enum class Call : uint32_t { kDraw, kDrawIndexed, kBegin, kBeginReturn, kClear, kResolve, kPresent };

using NativeCall = void (*)(uint32_t call, const uint8_t* memory, const uint32_t* registers);

// The plugin is loaded before the game makes its first call.
NativeCall Plugin() {
#if defined(_WIN32)
  // RelWithDebInfo and Debug builds name the plugin rexgpu-xenosrd.dll and rexgpu-xenosd.dll.
  static const NativeCall call = [] {
    for (const char* name : {"rexgpu-xenos.dll", "rexgpu-xenosrd.dll", "rexgpu-xenosd.dll"}) {
      if (const HMODULE plugin = GetModuleHandleA(name)) {
        return reinterpret_cast<NativeCall>(reinterpret_cast<void*>(GetProcAddress(plugin, "gw2_native_call")));
      }
    }
    return NativeCall(nullptr);
  }();
#else
  static void* const library = dlopen("librexgpu-xenos.so", RTLD_NOLOAD | RTLD_LAZY);
  static const NativeCall call = library ? reinterpret_cast<NativeCall>(dlsym(library, "gw2_native_call")) : nullptr;
#endif
  return call;
}

int g_depth = 0;  // D3D functions call each other; only the game's own calls count (one thread draws)

template <typename Context>
void Record(Call call, Context& ctx, const uint8_t* base) {
  if (g_depth) return;
  const NativeCall plugin = Plugin();
  if (!plugin) return;
  const uint32_t r[8] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32};
  plugin(uint32_t(call), base, r);
}

}  // namespace

#define NATIVE_HOOK(address, call)                                        \
  REX_EXTERN(__imp__sub_##address);                                       \
  REX_HOOK_RAW(sub_##address) {                                           \
    Record(call, ctx, base);                                              \
    ++g_depth;                                                            \
    __imp__sub_##address(ctx, base);                                      \
    --g_depth;                                                            \
    if (call == Call::kBegin) Record(Call::kBeginReturn, ctx, base);      \
  }

NATIVE_HOOK(820A08B8, Call::kDraw)         // DrawVertices(device, primitive, start, count)
NATIVE_HOOK(820A0CA0, Call::kDrawIndexed)  // DrawIndexedVertices(device, primitive, base vertex, start index, count)
NATIVE_HOOK(820A0408, Call::kBegin)        // BeginVertices(device, primitive, count, stride): the game writes the vertices
NATIVE_HOOK(820A3F40, Call::kClear)        // Clear(device, rectangles, .., flags, colour)
NATIVE_HOOK(820A76B0, Call::kResolve)      // Resolve(device, flags, source, texture, ..)
NATIVE_HOOK(820A2B78, Call::kPresent)      // Present
