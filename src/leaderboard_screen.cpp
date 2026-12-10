// The game's own leaderboard screen: what is known about it, and a diagnostic to learn more.
//
// The game reads a board through a small reader object whose methods start the stats enumerators: sub_8207F3D0 reads
// by rank, sub_8207FB50 around a player (found 09.12.2026 from the callers of the enumerator hooks in live_fix.cpp).
// Neither has a direct caller in the recompiled code, so the screen that owns the reader is reached through a virtual
// table. With GW2_LB_DIAG=1 every start of such a read logs the reader object and the chain of guest return addresses
// above it, which names the screen's functions without having to guess at the object layout.
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <span>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <rex/hook.h>
#include <rex/logging.h>

#include "guest_memory.h"
#include "leaderboard_screen.h"
#include "live_fix.h"
#include "profile_screen.h"
#include "replay_round.h"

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

// sub_820826D8(text id) marks one entry of the menu's text table (0x821D3D28 + 513 * id, flag byte at +512) as shown. Logged
// with GW2_LB_DIAG=1 (each id once per caller), to find which ids the board's bottom bar uses.
REX_EXTERN(__imp__sub_820826D8);
REX_HOOK_RAW(sub_820826D8) {
  if (DiagEnabled()) {
    static std::set<uint64_t> seen;
    const uint64_t key = (static_cast<uint64_t>(ctx.r3.u32) << 32) | static_cast<uint32_t>(ctx.lr);
    if (seen.size() < 400 && seen.insert(key).second) {
      const uint32_t entry = 0x821D3D28u + 513u * ctx.r3.u32;
      std::string text;
      for (uint32_t i = 0; i < 40 && base[entry + i]; ++i) text += (base[entry + i] >= 32 && base[entry + i] < 127) ? static_cast<char>(base[entry + i]) : '.';
      REXLOG_INFO("LBDIAG text id {} lr {:08X} entry {:08X} [{}]", ctx.r3.u32, static_cast<uint32_t>(ctx.lr), entry, text);
    }
  }
  __imp__sub_820826D8(ctx, base);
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

// A on a leaderboard row calls this wrapper around XamShowGamerCardUIForXUID(user r3, xuid r4): the xuid is the selected
// row's player, i.e. the game itself tells which row is chosen. Signed in, the F1 menu opens on that player's card instead
// (the runtime has no gamer card). Logged with GW2_LB_DIAG=1.
REX_EXTERN(__imp__sub_82094DF0);
REX_HOOK_RAW(sub_82094DF0) {
  if (DiagEnabled()) {
    REXLOG_INFO("LBDIAG gamer card: r3 {:X} r4 {:016X} r5 {:X} lr {:08X} chain{}", ctx.r3.u64, ctx.r4.u64, ctx.r5.u64,
                static_cast<uint32_t>(ctx.lr), ReturnChain(base, ctx.r1.u32, 6));
  }
  if (gw2::profile_screen::Open(ctx.r4.u64)) {
    ctx.r3.u64 = 0;
    return;
  }
  __imp__sub_82094DF0(ctx, base);
}

// ---- Y on a leaderboard row: watch the replay.
//
// What the game keeps about its leaderboard screen (found 09.12.2026 from the handlers sub_8208AAB8 (open) and
// sub_8208AB80 (the screen's update, run every frame while the board is open), and from A calling the gamer card with
// the selected row's player):
//   0x821EB5B4 view the board shows          0x821EB5C8 byte: the filter flag the open handler got as r5
//   0x821EB5C4 number of rows                0x821EB5C0 selected row
//   0x821EA128 rows, 40 bytes each, the player's 64-bit id first (the server's 16 hex digits as a number)
namespace {

constexpr uint32_t kBoardView = 0x821EB5B4;
constexpr uint32_t kBoardFilter = 0x821EB5C8;
constexpr uint32_t kRowCount = 0x821EB5C4;
constexpr uint32_t kSelectedRow = 0x821EB5C0;
constexpr uint32_t kRows = 0x821EA128;
constexpr uint32_t kRowSize = 40;
constexpr uint32_t kActivePad = 0x821993DC;
constexpr uint16_t kButtonY = 0x8000;
constexpr auto kOpenWindow = std::chrono::milliseconds(300);  // the update ran this recently: the board is open

std::atomic<int64_t> g_update_ms{0};  // time of the last run of the board's update, ms since the clock's start

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

enum class Stage { kIdle, kFetching, kReady, kPlaying, kReturnWait };

struct Fetch {
  std::mutex mutex;
  std::string file;
  bool done = false;
  bool ok = false;
};

Fetch g_fetch;
Stage g_stage = Stage::kIdle;  // guest input thread only
bool g_y_down = false;
uint32_t g_return_view = 0;
uint8_t g_return_filter = 0;
uint32_t g_return_pad = 0;  // the game's active pad (0x821993DC) when Y was pressed; -1 means "nobody signed in" to the game
uint32_t g_wait_reads = 0;

// The board screen counts its views in the order of the mode menu (Deadline, King, Evolved, Pacifism, Waves, Sequence); the
// stats views, the replay files and the server use the mode numbers (0 Deadline, 1 Evolved, 2 Sequence, 3 Waves, 4 Pacifism,
// 5 King). Hypothesis from one hand test (Pacifism board showed 3), to be confirmed with the "first view id" of the read.
constexpr uint32_t kModeOfBoardView[6] = {0, 5, 1, 4, 3, 2};

std::string HexId(uint64_t id) {
  char text[20];
  std::snprintf(text, sizeof(text), "%016llX", static_cast<unsigned long long>(id));
  return text;
}

// R3 reports a replay, but only one that was watched to its end, only once, and never one's own. Set when a playback ends
// without an abort; the bar then offers "R3 Report" on that player's row of that mode's board.
struct ReportTarget {
  uint64_t id = 0;  // the game's id of the player whose replay was watched
  uint32_t mode = 0;
  uint32_t score = 0;  // the score in the replay's header
  bool open = false;
};
std::mutex g_report_mutex;
ReportTarget g_report;
std::set<std::pair<uint64_t, uint32_t>> g_reported;  // this session: the replays already reported
uint64_t g_watch_id = 0;                            // the row of the last Y (guest input thread)
uint32_t g_watch_mode = 0;
bool g_r3_down = false;
constexpr uint16_t kButtonR3 = 0x0080;
// Test only (GW2_LB_TEST_REPORT=1): every row counts as one with a replay that is not one's own, so the report flow can be
// run offline with GW2_LB_FAKE_REPLAY.
bool TestReport() {
  static const bool on = [] { const char* v = std::getenv("GW2_LB_TEST_REPORT"); return v && *v == '1'; }();
  return on;
}

// The selected row of the board that is up: the player's game id and the mode number of the board.
bool SelectedRow(const uint8_t* base, uint64_t* id, uint32_t* mode) {
  const uint32_t rows = gw2::LoadBE32(base, kRowCount);
  const uint32_t selected = gw2::LoadBE32(base, kSelectedRow);
  const uint32_t view = gw2::LoadBE32(base, kBoardView);
  if (rows == 0 || rows > 100 || selected >= rows || view >= 6) return false;
  *id = gw2::LoadBE64(base, kRows + selected * kRowSize);
  *mode = kModeOfBoardView[view];
  return *id != 0;
}

bool ReportOffered(const uint8_t* base) {
  uint64_t id = 0;
  uint32_t mode = 0;
  if (!SelectedRow(base, &id, &mode)) return false;
  std::lock_guard lock(g_report_mutex);
  return g_report.open && g_report.id == id && g_report.mode == mode;
}

// Fetches the replay of `id` in `mode` and plays it; afterwards the board that is up now is opened again.
void BeginWatch(const uint8_t* base, uint64_t id, uint32_t mode) {
  g_return_view = gw2::LoadBE32(base, kBoardView);
  g_watch_id = id;
  g_watch_mode = mode;
  g_return_filter = base[kBoardFilter];
  g_return_pad = gw2::LoadBE32(base, kActivePad);
  {
    std::lock_guard lock(g_fetch.mutex);
    g_fetch.done = false;
    g_fetch.ok = false;
    g_fetch.file.clear();
  }
  g_stage = Stage::kFetching;
  REXLOG_INFO("Leaderboard: fetching the replay of player {} in mode {} (board view {})", HexId(id), mode, g_return_view);
  std::thread([id, mode] {
    std::string file, why;
    // GW2_LB_FAKE_REPLAY=<file.gw2r>: play this file for every row (test only, no server needed).
    const char* fake = std::getenv("GW2_LB_FAKE_REPLAY");
    bool ok = false;
    if (fake && *fake) {
      if (std::FILE* in = std::fopen(fake, "rb")) {
        char chunk[4096];
        size_t got;
        while ((got = std::fread(chunk, 1, sizeof(chunk), in)) > 0) file.append(chunk, got);
        std::fclose(in);
        ok = !file.empty();
      }
    } else {
      ok = gw2::live::FetchReplay(id, mode, &file, &why);
    }
    if (!ok) REXLOG_INFO("Leaderboard: no replay to play ({})", why);
    std::lock_guard lock(g_fetch.mutex);
    g_fetch.file = std::move(file);
    g_fetch.ok = ok;
    g_fetch.done = true;
  }).detach();
}

}  // namespace

// sub_82089BF0(list r3) fills the board's bottom bar: for each entry a piece with the button symbol (sub_82076E40(list, colour,
// symbol string)) and then the label by text id (sub_82076F40(list, colour, id)); the bar lays itself out. The symbol strings
// are tiny strings in the image: " X " 0x82005F04, " A " 0x82005D70, " Y " 0x82005D7C, " B " 0x820048E8. The colours are
// 4 floats at 0x821F4610 + 64 (symbol) and + 32 (label), as the entry "B Back" uses them. The list holds at most 24 pieces.
// After the original has run, one more pair is appended: "Y Watch Replay". Its text goes into an unused entry of the text
// table (0x821D3D28 + 513 * id, ids up to 176).
REX_EXTERN(sub_82076E40);
REX_EXTERN(sub_82076F40);
REX_EXTERN(__imp__sub_82089BF0);
REX_HOOK_RAW(sub_82089BF0) {
  const uint32_t list = ctx.r3.u32;
  __imp__sub_82089BF0(ctx, base);
  constexpr uint32_t kTextTable = 0x821D3D28;
  constexpr uint32_t kColours = 0x821F4610;
  constexpr uint32_t kSymbolY = 0x82005D7C;
  // Every id up to 176 is taken, and the memory behind id 176 belongs to other data. Id 148 is a trial-version advertisement
  // ("Unlock the full version ...") that this game never shows, so its entry carries the new label.
  static uint32_t id = 0;
  if (!id) {
    constexpr uint32_t kSpare = 148;
    const uint32_t entry = kTextTable + 513u * kSpare;
    if (std::memcmp(base + entry, "Unlock the full version", 23) == 0) {
      static const char kText[] = "Watch Replay";
      std::memset(base + entry, 0, 64);
      std::memcpy(base + entry, kText, sizeof(kText));
      id = kSpare;
      REXLOG_INFO("Leaderboard: text id {} now carries \"Watch Replay\" (entry {:08X})", id, entry);
    } else {
      REXLOG_WARN("Leaderboard: text id {} is not the expected spare text, no replay hint", kSpare);
      id = 0xFFFFFFFFu;
    }
  }
  // The label "Report" goes into id 149 ("Play 5 additional game modes ...", another trial-version text), the symbol string
  // " R3 " into the unused tail of the entry of id 148.
  static uint32_t report_id = 0;
  if (!report_id && id != 0 && id != 0xFFFFFFFFu) {
    constexpr uint32_t kSpare = 149;
    const uint32_t entry = kTextTable + 513u * kSpare;
    if (std::memcmp(base + entry, "Play 5 additional", 17) == 0) {
      static const char kReport[] = "Report";
      std::memset(base + entry, 0, 32);
      std::memcpy(base + entry, kReport, sizeof(kReport));
      static const char kSymbol[] = " R3 ";
      std::memcpy(base + kTextTable + 513u * 148u + 32u, kSymbol, sizeof(kSymbol));
      report_id = kSpare;
    } else {
      REXLOG_WARN("Leaderboard: text id {} is not the expected spare text, no report hint", kSpare);
      report_id = 0xFFFFFFFFu;
    }
  }
  if (id == 0 || id == 0xFFFFFFFFu || !list) return;
  // Only for a row the server has a replay for (BoardRow.replay): the bar is rebuilt every frame, so it follows the cursor.
  uint64_t row_id = 0;
  uint32_t row_mode = 0;
  if (!SelectedRow(base, &row_id, &row_mode)) return;
  if (!gw2::live::RowHasReplay(row_id, row_mode) && !TestReport()) return;
  const uint32_t count = gw2::LoadBE32(base, list + 1476);
  if (count + 4 > 24) return;
  PPCContext call = ctx;
  call.r3.u64 = list;
  call.r4.u64 = kColours + 64;
  call.r5.u64 = kSymbolY;
  sub_82076E40(call, base);
  call = ctx;
  call.r3.u64 = list;
  call.r4.u64 = kColours + 32;
  call.r5.u64 = id;
  sub_82076F40(call, base);
  static int logged = 0;
  if (logged++ < 3) REXLOG_INFO("Leaderboard: bar list {:08X} had {} pieces, \"Y Watch Replay\" added", list, count);
  // "R3 Report": after a replay was watched to its end, on that player's row, once.
  if (!ReportOffered(base) || report_id == 0xFFFFFFFFu) return;
  call = ctx;
  call.r3.u64 = list;
  call.r4.u64 = kColours + 64;
  call.r5.u64 = kTextTable + 513u * 148u + 32u;  // " R3 " inside the entry of id 148, written below
  sub_82076E40(call, base);
  call = ctx;
  call.r3.u64 = list;
  call.r4.u64 = kColours + 32;
  call.r5.u64 = report_id;
  sub_82076F40(call, base);
}

REX_EXTERN(__imp__sub_8208AB80);
REX_HOOK_RAW(sub_8208AB80) {
  g_update_ms.store(NowMs(), std::memory_order_relaxed);
  if (const char* find = std::getenv("GW2_LB_FIND"); find && *find) {
    // Test only: once, a few frames after the board opens, log where this text is in guest memory (ASCII and UTF-16BE).
    static int frames = 0;
    if (++frames == 20) {
      const size_t length = std::strlen(find);
      static const uint32_t kRanges[][2] = {{0x82000000u, 0x82210000u}};
      for (const auto& range : kRanges)
      for (uint32_t address = range[0]; address < range[1]; address += 1) {
        bool ascii = true, wide = true;
        for (size_t i = 0; i < length && (ascii || wide); ++i) {
          if (base[address + i] != static_cast<uint8_t>(find[i])) ascii = false;
          if (base[address + i * 2] != 0 || base[address + i * 2 + 1] != static_cast<uint8_t>(find[i])) wide = false;
        }
        if (ascii || wide) {
          std::string around;
          for (uint32_t i = address - 48; i < address + 64; ++i) around += (base[i] >= 32 && base[i] < 127) ? static_cast<char>(base[i]) : '.';
          REXLOG_INFO("LBFIND {:08X} {} [{}]", address, ascii ? "ascii" : "utf16be", around);
          std::string hex;
          char piece[8];
          for (uint32_t i = address - 96; i < address + 48; ++i) {
            std::snprintf(piece, sizeof(piece), "%02X ", base[i]);
            hex += piece;
          }
          REXLOG_INFO("LBFIND hex from {:08X}: {}", address - 96, hex);
        }
      }
      REXLOG_INFO("LBFIND scan done");
    }
  }
  __imp__sub_8208AB80(ctx, base);
}

namespace gw2::leaderboard {

void OnPad(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
  if (user != 0 || !state || ctx.r3.u32 != 0) return;
  // A replay chosen on the player card starts here, once the menu has closed.
  if (g_stage == Stage::kIdle && !replay::ViewerBusy()) {
    uint64_t card_id = 0;
    uint32_t card_mode = 0;
    if (profile_screen::TakeWatch(&card_id, &card_mode)) {
      BeginWatch(base, card_id, card_mode);
      return;
    }
  }
  const uint16_t buttons = gw2::LoadBE16(base, state + 4);
  const bool y_edge = (buttons & kButtonY) && !g_y_down;
  g_y_down = (buttons & kButtonY) != 0;
  // On the open board the game itself takes Y as "back to the mode selection" (the same button opens the board there), so it
  // never gets to see this Y: it is only ours.
  if ((buttons & kButtonY) && NowMs() - g_update_ms.load(std::memory_order_relaxed) <= kOpenWindow.count()) {
    gw2::StoreBE<uint16_t>(base, state + 4, static_cast<uint16_t>(buttons & ~kButtonY));
  }

  bool r3_edge = (buttons & kButtonR3) && !g_r3_down;
  if (TestReport() && NowMs() - g_update_ms.load(std::memory_order_relaxed) <= kOpenWindow.count() && ReportOffered(base)) {
    static int offered_reads = 0;  // test only: press R3 by itself about two seconds after the hint appears
    if (++offered_reads == 120) r3_edge = true;
  }
  g_r3_down = (buttons & kButtonR3) != 0;
  if (r3_edge && g_stage == Stage::kIdle && NowMs() - g_update_ms.load(std::memory_order_relaxed) <= kOpenWindow.count() &&
      ReportOffered(base)) {
    ReportTarget target;
    {
      std::lock_guard lock(g_report_mutex);
      target = g_report;
      g_report.open = false;  // one report per watched replay, whatever the server answers
      g_reported.insert({target.id, target.mode});
    }
    REXLOG_INFO("Leaderboard: R3, reporting the replay of player {} in mode {} (score {})", HexId(target.id), target.mode, target.score);
    std::thread([target] {
      std::string why;
      if (live::ReportReplay(target.id, target.mode, target.score, &why)) {
        REXLOG_INFO("Leaderboard: the report was noted by the server");
      } else {
        REXLOG_INFO("Leaderboard: the report was not sent ({})", why);
      }
    }).detach();
  }

  switch (g_stage) {
    case Stage::kIdle: {
      if (!y_edge || replay::ViewerBusy()) return;
      if (NowMs() - g_update_ms.load(std::memory_order_relaxed) > kOpenWindow.count()) return;
      const uint32_t rows = gw2::LoadBE32(base, kRowCount);
      const uint32_t selected = gw2::LoadBE32(base, kSelectedRow);
      if (rows == 0 || rows > 100 || selected >= rows) return;
      const uint64_t id = gw2::LoadBE64(base, kRows + selected * kRowSize);
      const uint32_t view = gw2::LoadBE32(base, kBoardView);
      if (id == 0 || view >= 6) return;
      BeginWatch(base, id, kModeOfBoardView[view]);
      return;
    }
    case Stage::kFetching: {
      std::string file;
      bool ok;
      {
        std::lock_guard lock(g_fetch.mutex);
        if (!g_fetch.done) return;
        ok = g_fetch.ok;
        file = std::move(g_fetch.file);
      }
      if (!ok) {
        g_stage = Stage::kIdle;
        return;
      }
      std::string why;
      const replay::ViewStart start = replay::StartPlayback(
          std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(file.data()), file.size()), &why);
      if (start != replay::ViewStart::kOk) {
        REXLOG_INFO("Leaderboard: the replay does not play ({})", why);
        g_stage = Stage::kIdle;
        return;
      }
      g_stage = Stage::kPlaying;
      return;
    }
    case Stage::kPlaying:
      if (replay::ViewerBusy()) return;
      {
        replay::ViewerResult result;
        if (replay::TakeViewerResult(&result)) {
          const bool whole = !result.aborted && result.reached_score >= 0 && result.mode == g_watch_mode;
          REXLOG_INFO("Leaderboard: playback over, watched to the end: {} (reached {}, header {})", whole, result.reached_score,
                      result.header_score);
          if (whole && (!live::IsOwnPlayer(g_watch_id) || TestReport())) {
            std::lock_guard lock(g_report_mutex);
            if (!g_reported.count({g_watch_id, g_watch_mode})) g_report = {g_watch_id, g_watch_mode, result.header_score, true};
          }
        }
      }
      g_stage = Stage::kReturnWait;
      g_wait_reads = 0;
      return;
    case Stage::kReturnWait: {
      // The round is over and the menu is back: open the board again, as the game's own handler does. The game resets its
      // active pad (0x821993DC) when the round ends; with -1 the open handler's sign-in check fails and the board shows
      // "please sign in to Xbox Live", so the pad is put back first (hand test 09.12.).
      if (++g_wait_reads < 30 || gw2::LoadBE32(base, 0x821993F0) != 0) return;
      g_stage = Stage::kIdle;
      const uint32_t pad_now = gw2::LoadBE32(base, kActivePad);
      REXLOG_INFO("Leaderboard: active pad before the replay {}, now {}", static_cast<int32_t>(g_return_pad),
                  static_cast<int32_t>(pad_now));
      if (pad_now != g_return_pad) gw2::StoreBE<uint32_t>(base, kActivePad, g_return_pad);
      PPCContext call = ctx;
      call.r3.u64 = g_return_view;
      call.r4.u64 = 0x8208D408;
      call.r5.u64 = g_return_filter;
      __imp__sub_8208AAB8(call, base);
      REXLOG_INFO("Leaderboard: back on the board of view {}", g_return_view);
      return;
    }
    case Stage::kReady:
      g_stage = Stage::kIdle;
      return;
  }
}

}  // namespace gw2::leaderboard
