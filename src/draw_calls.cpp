// Tells the graphics driver which drawing calls the game makes. Our renderer (gpu/vulkan_renderer.cpp, inside the Vulkan
// driver) draws the picture from them, and the game's own functions, which would write packets for the console's graphics
// chip, do not run. With another driver they do.
#include <atomic>
#include <cstdint>
#include <iterator>

#include <rex/ppc/hook.h>

#include "frame_limiter.h"
#include "guest_memory.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
#endif

REX_EXTERN(sub_820A4690);

namespace {
using gw2::GetU32, gw2::PutU32;

// The numbers of gw2::Call in gpu/frame_recorder.h.
constexpr uint32_t kDraw = 0, kDrawIndexed = 1, kBegin = 2, kBeginReturn = 3, kClear = 4, kResolve = 5, kPresent = 6;

using Receiver = bool (*)(uint32_t call, const uint8_t* memory, const uint32_t* arguments);

// Null with another driver. The driver is loaded before the game runs.
Receiver FindReceiver() {
#if defined(_WIN32)
  const HMODULE driver = GetModuleHandleW(L"rexgpu-xenos-vulkan.dll");
  return driver ? reinterpret_cast<Receiver>(reinterpret_cast<void*>(GetProcAddress(driver, "gw2_native_call"))) : nullptr;
#else
  void* const driver = dlopen("librexgpu-xenos-vulkan.so", RTLD_NOLOAD | RTLD_LAZY);
  return driver ? reinterpret_cast<Receiver>(dlsym(driver, "gw2_native_call")) : nullptr;
#endif
}

bool Tell(uint32_t call, const PPCContext& ctx, const uint8_t* base) {
  static const Receiver receiver = FindReceiver();
  if (!receiver) return false;
  const uint32_t arguments[] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32};
  return receiver(call, base, arguments);
}

// What is left of BeginVertices: a place for the vertices, and what EndVertices (0x820A08A8) looks for in the device.
void ReserveVertices(PPCContext& ctx, uint8_t* base) {
  constexpr uint32_t kPackets = 48, kPacketsAfter = 13444, kVertices = 13448, kBytes = 13456;  // in the device
  const uint32_t device = ctx.r3.u32, bytes = ctx.r5.u32 * ctx.r6.u32;
  ctx.r4.u64 = bytes / 4, ctx.r5.u64 = 16;
  sub_820A4690(ctx, base);  // (device, words, alignment): from the ring of the library, 0 when there is none
  if (!ctx.r3.u32) return;
  PutU32(base, device + kPacketsAfter, GetU32(base, device + kPackets));
  PutU32(base, device + kVertices, ctx.r3.u32);
  PutU32(base, device + kBytes, bytes);
}

// These functions also call each other. Only the outermost call is one the game made.
thread_local int t_nested = 0;

void Run(uint32_t call, PPCFunc* original, PPCContext& ctx, uint8_t* base) {
  const bool from_game = t_nested++ == 0;
  const bool drawn = from_game && Tell(call, ctx, base);
  if (!drawn || call == kPresent) {
    original(ctx, base);
  } else if (call == kBegin) {
    ReserveVertices(ctx, base);
  }
  if (from_game && call == kBegin) Tell(kBeginReturn, ctx, base);
  --t_nested;
}

}  // namespace

#define DRAW_CALL(address, call)     \
  REX_EXTERN(__imp__sub_##address);  \
  REX_HOOK_RAW(sub_##address) { Run(call, __imp__sub_##address, ctx, base); }

DRAW_CALL(820A08B8, kDraw)         // (device, primitive, first vertex, count)
DRAW_CALL(820A0CA0, kDrawIndexed)  // (device, primitive, base vertex, first index, count)
DRAW_CALL(820A0408, kBegin)        // (device, primitive, count, stride), returns where the game writes the vertices
DRAW_CALL(820A3F40, kClear)        // (device, .., flags, colour)
DRAW_CALL(820A76B0, kResolve)      // (device, flags, source, texture, ..)
DRAW_CALL(820A2B78, kPresent)

namespace {

using WaitForWrite = uint32_t (*)(uint32_t seen, uint32_t milliseconds);

// The driver in use is the one that has written to the game's memory.
WaitForWrite FindWaitForWrite() {
#if defined(_WIN32)
  for (const wchar_t* name : {L"rexgpu-xenos-vulkan.dll", L"rexgpu-xenos-d3d12.dll"}) {
    const HMODULE driver = GetModuleHandleW(name);
    const auto wait = driver ? reinterpret_cast<WaitForWrite>(reinterpret_cast<void*>(GetProcAddress(driver, "gw2_wait_for_write"))) : nullptr;
#else
  for (const char* name : {"librexgpu-xenos-vulkan.so"}) {
    void* const driver = dlopen(name, RTLD_NOLOAD | RTLD_LAZY);
    const auto wait = driver ? reinterpret_cast<WaitForWrite>(dlsym(driver, "gw2_wait_for_write")) : nullptr;
#endif
    if (wait && wait(0, 0)) return wait;
  }
  return nullptr;
}

}  // namespace

// Pictures per second the display takes, 0 when it does not tell (only gamescope does, with Vulkan).
double gw2::ShownRate() {
#if defined(_WIN32)
  return 0.0;
#else
  void* const driver = dlopen("librexgpu-xenos-vulkan.so", RTLD_NOLOAD | RTLD_LAZY);
  if (!driver) return 0.0;
  const auto rate = reinterpret_cast<double (*)()>(dlsym(driver, "gw2_shown_rate"));
  dlclose(driver);
  return rate ? rate() : 0.0;
#endif
}

// The game waits for the graphics chip by asking again and again without a pause, which costs a whole processor core. It
// calls this between two looks at the chip's progress; 1 means go on waiting. We sleep here until the driver writes the
// next progress. The number of writes is from the last call and so older than the game's last look: a write after that
// look has changed it, and we do not sleep. Waiting for something else goes on after 1 ms.
REX_EXTERN(__imp__sub_820A1B18);
REX_HOOK_RAW(sub_820A1B18) {
  thread_local uint32_t seen = 0;
  static std::atomic<WaitForWrite> found{nullptr};
  __imp__sub_820A1B18(ctx, base);
  if (ctx.r3.u32 != 1) return;
  WaitForWrite wait = found.load(std::memory_order_acquire);
  if (!wait) {
    wait = FindWaitForWrite();
    if (!wait) return;
    found.store(wait, std::memory_order_release);
  }
  seen = wait(seen, 1);
}
