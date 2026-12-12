// Diagnostic for the native renderer project (.dev\renderer\plan.md, step M0/M1).
// Records, at every call of the game's draw function, the call arguments and the raw bytes of the D3D device object,
// for a few frames. Off by default (gw2_d3d_trace_frames = 0): then the hook only calls the original.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

REXCVAR_DEFINE_INT32(gw2_d3d_trace_frames, 0, "Geometry Wars", "Record the D3D device state at every draw for this many frames (0 = off)");
REXCVAR_DEFINE_INT32(gw2_d3d_trace_start, 600, "Geometry Wars", "Swap index at which the D3D trace starts");
REXCVAR_DEFINE_STRING(gw2_d3d_trace_path, "d3d_trace.bin", "Geometry Wars", "File the D3D trace is written to");

namespace {

constexpr uint32_t kDeviceBytes = 0x4000;
constexpr uint32_t kObjectBytes = 0x200;
// Device offsets of the objects to follow (hypothesis from the changing words: pixel shader, vertex shader, surfaces).
constexpr uint32_t kObjectOffsets[4] = {12692, 12696, 12440, 12460};
std::atomic<uint32_t> g_swap{0};
std::atomic<uint32_t> g_draw{0};
std::FILE* g_file = nullptr;
bool g_failed = false;

bool Active() {
  const int frames = REXCVAR_GET(gw2_d3d_trace_frames);
  if (frames <= 0) return false;
  const uint32_t swap = g_swap.load(std::memory_order_relaxed);
  const uint32_t start = static_cast<uint32_t>(REXCVAR_GET(gw2_d3d_trace_start));
  return swap >= start && swap < start + static_cast<uint32_t>(frames);
}

std::FILE* File() {
  if (!g_file && !g_failed) {
    g_file = std::fopen(REXCVAR_GET(gw2_d3d_trace_path).c_str(), "wb");
    if (!g_file) {
      g_failed = true;
      REXLOG_INFO("D3D trace: cannot open the output file");
    }
  }
  return g_file;
}

struct Record {
  char magic[4];
  uint32_t swap;
  uint32_t draw;
  uint32_t device_bytes;
  uint32_t r[8];  // r3..r10 as seen by the call (guest, host byte order)
  double f1;
};

}  // namespace

REX_EXTERN(__imp__sub_820A76B0);
REX_HOOK_RAW(sub_820A76B0) {
  if (Active()) {
    if (std::FILE* f = File()) {
      Record rec{};
      std::memcpy(rec.magic, "DRAW", 4);
      rec.swap = g_swap.load();
      rec.draw = g_draw.fetch_add(1);
      rec.device_bytes = kDeviceBytes;
      rec.r[0] = ctx.r3.u32;
      rec.r[1] = ctx.r4.u32;
      rec.r[2] = ctx.r5.u32;
      rec.r[3] = ctx.r6.u32;
      rec.r[4] = ctx.r7.u32;
      rec.r[5] = ctx.r8.u32;
      rec.r[6] = ctx.r9.u32;
      rec.r[7] = ctx.r10.u32;
      rec.f1 = ctx.f1.f64;
      std::fwrite(&rec, sizeof rec, 1, f);
      std::fwrite(base + ctx.r3.u32, 1, kDeviceBytes, f);  // big-endian guest bytes as they are
      // The objects the device points to (pixel shader, vertex shader, two surfaces): pointer + first bytes.
      for (const uint32_t off : kObjectOffsets) {
        uint32_t raw = 0;
        std::memcpy(&raw, base + ctx.r3.u32 + off, 4);
        const uint32_t ptr = __builtin_bswap32(raw);
        uint8_t buf[kObjectBytes] = {};
        if (ptr >= 0x40000000u && ptr < 0x50000000u) std::memcpy(buf, base + ptr, kObjectBytes);
        std::fwrite(&ptr, 4, 1, f);
        std::fwrite(buf, 1, kObjectBytes, f);
      }
    }
  }
  __imp__sub_820A76B0(ctx, base);
}

REX_EXTERN(__imp__sub_820A25E0);
REX_HOOK_RAW(sub_820A25E0) {
  __imp__sub_820A25E0(ctx, base);
  const uint32_t swap = g_swap.fetch_add(1) + 1;
  const int frames = REXCVAR_GET(gw2_d3d_trace_frames);
  if (frames > 0 && g_file && swap == static_cast<uint32_t>(REXCVAR_GET(gw2_d3d_trace_start)) + frames) {
    std::fclose(g_file);
    g_file = nullptr;
    g_failed = true;
    REXLOG_INFO("D3D trace written: {} draws", g_draw.load());
  }
}
