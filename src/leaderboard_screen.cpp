// The game's own leaderboard screen: what is known about it, and a diagnostic to learn more.
//
// The game reads a board through a small reader object whose methods start the stats enumerators: sub_8207F3D0 reads
// by rank, sub_8207FB50 around a player (found 09.12.2026 from the callers of the enumerator hooks in live_fix.cpp).
// Neither has a direct caller in the recompiled code, so the screen that owns the reader is reached through a virtual
// table. With GW2_LB_DIAG=1 every start of such a read logs the reader object and the chain of guest return addresses
// above it, which names the screen's functions without having to guess at the object layout.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <rex/hook.h>
#include <rex/logging.h>

#include "guest_memory.h"

namespace {

bool DiagEnabled() {
  static const bool enabled = [] {
    const char* text = std::getenv("GW2_LB_DIAG");
    return text && *text && *text != '0';
  }();
  return enabled;
}

bool GuestRange(uint32_t addr, uint32_t bytes) { return addr >= 0x10000 && addr < 0xA0000000u && addr + bytes > addr; }

// Walks the guest's stack frames: word 0 of a frame is the caller's frame, the caller's return address is saved 8 bytes
// below the caller's frame top.
std::string ReturnChain(const uint8_t* base, uint32_t sp, int depth) {
  std::string out;
  for (int i = 0; i < depth; ++i) {
    if (!GuestRange(sp, 4)) break;
    const uint32_t prev = gw2::LoadBE32(base, sp);
    if (prev <= sp || !GuestRange(prev, 8)) break;
    const uint32_t ret = gw2::LoadBE32(base, prev - 8);
    char piece[24];
    std::snprintf(piece, sizeof(piece), " %08X", ret);
    out += piece;
    if (ret < 0x82000000u || ret >= 0x82200000u) break;  // not game code: the root of the stack, stop before reading further
    sp = prev;
  }
  return out;
}

void LogRead(const char* what, PPCContext& ctx, uint8_t* base) {
  if (!DiagEnabled()) return;
  static int logged = 0;
  if (logged++ >= 80) return;
  const uint32_t object = ctx.r3.u32;
  REXLOG_INFO("LBDIAG {}: reader {:08X} lr {:08X} chain{}", what, object, static_cast<uint32_t>(ctx.lr),
              ReturnChain(base, ctx.r1.u32, 12));
  if (!GuestRange(object, 0x60)) return;
  std::string words;
  for (uint32_t offset = 0; offset < 0x60; offset += 4) {
    char piece[24];
    std::snprintf(piece, sizeof(piece), " %08X", gw2::LoadBE32(base, object + offset));
    words += piece;
  }
  REXLOG_INFO("LBDIAG {}: reader words{}", what, words);
}

}  // namespace

// Reader method: start reading rows by rank. this = r3.
REX_EXTERN(__imp__sub_8207F3D0);
REX_HOOK_RAW(sub_8207F3D0) {
  LogRead("by rank", ctx, base);
  __imp__sub_8207F3D0(ctx, base);
}

// Reader method: start reading the rows around a player. this = r3.
REX_EXTERN(__imp__sub_8207FB50);
REX_HOOK_RAW(sub_8207FB50) {
  LogRead("around", ctx, base);
  __imp__sub_8207FB50(ctx, base);
}

// The menu's screen change (sub_8208FFF0(screen id, ...)): stores the id of the screen to show (0x821EBA80 by the
// lis/stw pair: -32225 << 16 = 0x821F0000, offset -17792) and clears the queue of transition events. Every menu screen
// is reached through it, so the id tells which screen is up. Logged with GW2_LB_DIAG=1.
REX_EXTERN(__imp__sub_8208FFF0);
REX_HOOK_RAW(sub_8208FFF0) {
  if (DiagEnabled()) {
    static int logged = 0;
    if (logged++ < 200) {
      REXLOG_INFO("LBDIAG screen change: id {} args {:08X} {:08X} {:08X} {:08X} {:08X} lr {:08X} chain{}", ctx.r3.u32,
                  ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, static_cast<uint32_t>(ctx.lr),
                  ReturnChain(base, ctx.r1.u32, 6));
    }
  }
  __imp__sub_8208FFF0(ctx, base);
}

// Not hooked here: sub_820900A8 builds a menu item (text id r3, action r4, ...); main_menu_exit_game.cpp already hooks it.

// With GW2_LB_WATCH=<hex address>:<length>, the per-frame function of the leaderboard scene (sub_820812E8, called by the
// main loop every frame) logs every change of that guest memory: which words move when a button is pressed shows the
// scene's state (open or not, the cursor, the filter). The two static objects it updates are at 0x821D3C3C and 0x821D3C70.
REX_EXTERN(__imp__sub_820812E8);
REX_HOOK_RAW(sub_820812E8) {
  static const struct Watch {
    uint32_t address = 0;
    uint32_t length = 0;
    Watch() {
      const char* text = std::getenv("GW2_LB_WATCH");
      if (!text || !*text) return;
      address = static_cast<uint32_t>(std::strtoul(text, nullptr, 16));
      if (const char* colon = std::strchr(text, ':')) length = static_cast<uint32_t>(std::strtoul(colon + 1, nullptr, 16));
      if (length > 0x2000) length = 0x2000;
      length &= ~3u;
    }
  } watch;
  if (watch.length) {
    static std::vector<uint32_t> last;
    static int lines = 0;
    static uint32_t frame = 0;
    ++frame;
    const bool first = last.empty();
    last.resize(watch.length / 4);
    for (uint32_t i = 0; i < watch.length / 4; ++i) {
      const uint32_t value = gw2::LoadBE32(base, watch.address + i * 4);
      if (!first && value != last[i] && lines < 600) {
        ++lines;
        REXLOG_INFO("LBWATCH frame {} {:08X}: {:08X} -> {:08X}", frame, watch.address + i * 4, last[i], value);
      }
      last[i] = value;
    }
  }
  __imp__sub_820812E8(ctx, base);
}

// The handler that opens a leaderboard from the single player menu (the Y button there): it closes the menu screens through
// sub_8208FFF0(0, ...) and the leaderboard scene takes over, driven by the main loop (sub_820812E8). Found 09.12.2026 from the
// screen change it makes (lr 0x8208AAF4 is inside it). Logged with GW2_LB_DIAG=1.
REX_EXTERN(__imp__sub_8208AAB8);
REX_HOOK_RAW(sub_8208AAB8) {
  if (DiagEnabled()) {
    REXLOG_INFO("LBDIAG open handler sub_8208AAB8: r3 {:08X} r4 {:08X} lr {:08X} chain{}", ctx.r3.u32, ctx.r4.u32,
                static_cast<uint32_t>(ctx.lr), ReturnChain(base, ctx.r1.u32, 6));
  }
  __imp__sub_8208AAB8(ctx, base);
}
