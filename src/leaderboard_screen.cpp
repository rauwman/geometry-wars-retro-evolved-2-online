#include "leaderboard_screen.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <utility>

#include <rex/hid/pad.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "game_functions.h"
#include "game_menu.h"
#include "game_texts.h"
#include "guest_memory.h"
#include "live_answers.h"
#include "replay_round.h"

namespace gw2::leaderboard {
namespace {
// What the game keeps about the screen, from sub_8208AAB8 (opens it) and sub_8208AB80 (its update, every frame).
constexpr uint32_t kBoard = 0x821EB5B4, kFilter = 0x821EB5C8, kRowCount = 0x821EB5C4, kSelected = 0x821EB5C0;
constexpr uint32_t kRows = 0x821EA128, kRowSize = 40;  // each begins with the player's id
constexpr uint32_t kActivePad = 0x821993DC, kFlowState = 0x821993F0, kMenus = 0;
// The game numbers its boards like the modes of the scores, except that Pacifism and Waves are swapped.
constexpr uint32_t kModeOfBoard[] = {0, 1, 2, 4, 3, 5};

struct Row {
  uint64_t player = 0;
  uint32_t mode = 0;
  auto operator<=>(const Row&) const = default;
};

struct Download {
  std::atomic<bool> done{false};
  bool ok = false;
  std::string file;
};

// Only the game's thread uses these, except for the two atomics.
std::chrono::steady_clock::time_point g_last_update{};
enum class Stage { kIdle, kLoading, kPlaying, kReturning } g_stage = Stage::kIdle;
std::shared_ptr<Download> g_download;
Row g_watched, g_reportable;  // a player of 0: none
uint32_t g_reportable_score = 0;
std::set<Row> g_reported;
uint16_t g_held = 0;
int g_reads_in_menu = 0;
struct { uint32_t board = 0, pad = 0; uint8_t filter = 0; } g_return;
std::atomic<uint64_t> g_card_player{0};
std::atomic<int> g_card_mode{-1};

// Tests: GW2_LB_FAKE_REPLAY=<file.gw2r> is the replay of every row, and with GW2_LB_TEST_REPORT=1 none of them is one's own.
const char* FakeReplay() {
  static const char* const file = [] { const char* t = std::getenv("GW2_LB_FAKE_REPLAY"); return t && *t ? t : nullptr; }();
  return file;
}
bool TestReport() {
  static const bool on = [] { const char* t = std::getenv("GW2_LB_TEST_REPORT"); return t && *t == '1'; }();
  return on;
}

bool IsOpen() { return std::chrono::steady_clock::now() - g_last_update < std::chrono::milliseconds(300); }

Row Selected(const uint8_t* base) {
  const uint32_t rows = GetU32(base, kRowCount), at = GetU32(base, kSelected), board = GetU32(base, kBoard);
  if (at >= rows || rows > 100 || board >= std::size(kModeOfBoard)) return {};
  return {GetU64(base, kRows + at * kRowSize), kModeOfBoard[board]};
}
bool HasReplay(const Row& row) { return row.player && (FakeReplay() || live::RowHasReplay(row.player, row.mode)); }
bool MayReport(const Row& row) { return row.player && row == g_reportable; }

// Loads the replay on a thread of its own. The board that is open now opens again after the playback.
void Watch(const uint8_t* base, const Row& row) {
  g_watched = row;
  g_return = {GetU32(base, kBoard), GetU32(base, kActivePad), base[kFilter]};
  g_download = std::make_shared<Download>();
  g_stage = Stage::kLoading;
  REXLOG_INFO("Leaderboard: loading the replay of player {:016X} in mode {}", row.player, row.mode);
  std::thread([row, download = g_download] {
    std::string why = "no file";
    if (const char* fake = FakeReplay()) {
      std::ifstream in(fake, std::ios::binary);
      download->file.assign(std::istreambuf_iterator<char>(in), {});
      download->ok = !download->file.empty();
    } else {
      download->ok = live::FetchReplay(row.player, row.mode, download->file, why);
    }
    if (!download->ok) REXLOG_INFO("Leaderboard: no replay to play ({})", why);
    download->done = true;
  }).detach();
}

void Report() {
  const Row row = std::exchange(g_reportable, {});  // once for every replay, whatever the server says
  g_reported.insert(row);
  std::thread([row, score = g_reportable_score] {
    std::string why;
    const bool ok = live::ReportReplay(row.player, row.mode, score, why);
    REXLOG_INFO("Leaderboard: the replay of player {:016X} in mode {} was {}{}", row.player, row.mode, ok ? "reported" : "not reported: ", why);
  }).detach();
}

void Play() {
  const std::string file = std::move(g_download->file);
  const bool ok = g_download->ok;
  g_download.reset();
  g_stage = Stage::kIdle;
  if (!ok) return;
  std::string why;
  if (replay::StartPlayback({reinterpret_cast<const uint8_t*>(file.data()), file.size()}, &why) == replay::ViewStart::kOk) {
    g_stage = Stage::kPlaying;
  } else {
    REXLOG_WARN("Leaderboard: the replay cannot be played ({})", why);
  }
}

void Played() {
  g_stage = Stage::kReturning, g_reads_in_menu = 0;
  replay::ViewerResult result;
  if (!replay::TakeViewerResult(&result)) return;
  const bool whole = !result.aborted && result.reached_score >= 0 && result.mode == g_watched.mode;
  REXLOG_INFO("Leaderboard: the replay {}, score {} of {}", whole ? "ended" : "was ended early", result.reached_score, result.header_score);
  if (whole && !g_reported.contains(g_watched) && (TestReport() || !live::IsOwnPlayer(g_watched.player))) {
    g_reportable = g_watched, g_reportable_score = result.header_score;
  }
}

// Opens the board like the game's own menu does. The end of a round takes the active pad away, and without one the board
// says "please sign in to Xbox Live".
void Return(PPCContext& ctx, uint8_t* base) {
  if (++g_reads_in_menu < 3 || GetU32(base, kFlowState) != kMenus) return;
  constexpr uint32_t kWhenClosed = 0x8208D408;
  g_stage = Stage::kIdle;
  PutU32(base, kActivePad, g_return.pad);
  PPCContext call = ctx;
  call.r3.u64 = g_return.board, call.r4.u64 = kWhenClosed, call.r5.u64 = g_return.filter;
  sub_8208AAB8(call, base);
}

// -- The line at the bottom of the screen.
constexpr uint32_t kSticksAt = 32;

bool TakeTexts(uint8_t* base) {
  if (!ReplaceGameText(base, kWatchText, "Unlock the full version", "Watch Replay") || !ReplaceGameText(base, kReportText, "Play 5 additional", "Report")) {
    REXLOG_WARN("Leaderboard: the texts of the game are not the expected ones, no hint for the replays");
    return false;
  }
  std::memcpy(base + GameTextAt(kWatchText) + kSticksAt, " R3 ", 5);  // behind the text of that place
  return true;
}

void AddHint(PPCContext& ctx, uint8_t* base, uint32_t line, uint32_t button, uint32_t text) {
  constexpr uint32_t kColors = 0x821F4610, kButtonColor = kColors + 64, kTextColor = kColors + 32;
  constexpr uint32_t kPieces = 1476, kMostPieces = 24;
  if (GetU32(base, line + kPieces) + 2 > kMostPieces) return;
  PPCContext call = ctx;
  call.r3.u64 = line, call.r4.u64 = kButtonColor, call.r5.u64 = button;
  sub_82076E40(call, base);
  call = ctx;
  call.r3.u64 = line, call.r4.u64 = kTextColor, call.r5.u64 = text;
  sub_82076F40(call, base);
}
}  // namespace

void WatchFromCard(uint32_t mode) { g_card_mode = int(mode); }

void OnPad(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
  if (user != 0 || !state || ctx.r3.u32 != 0) return;
  const uint16_t buttons = GetU16(base, state + 4), pressed = buttons & ~std::exchange(g_held, buttons);
  const bool open = IsOpen();
  // The game takes Y as the way back to the choice of modes; here it is ours alone.
  if (open) PutU16(base, state + 4, uint16_t(buttons & ~rex::hid::kPadY));
  switch (g_stage) {
    case Stage::kIdle: {
      if (replay::ViewerBusy()) return;
      if (const int mode = g_card_mode.exchange(-1); mode >= 0) return Watch(base, {g_card_player, uint32_t(mode)});
      if (!open) return;
      const Row row = Selected(base);
      if ((pressed & rex::hid::kPadRightThumb) && MayReport(row)) Report();
      if ((pressed & rex::hid::kPadY) && HasReplay(row)) Watch(base, row);
      return;
    }
    case Stage::kLoading:
      if (g_download->done) Play();
      return;
    case Stage::kPlaying:
      if (!replay::ViewerBusy()) Played();
      return;
    case Stage::kReturning:
      return Return(ctx, base);
  }
}

}  // namespace gw2::leaderboard

using namespace gw2::leaderboard;

// The update of the leaderboard screen, every frame while it is open.
REX_EXTERN(__imp__sub_8208AB80);
REX_HOOK_RAW(sub_8208AB80) {
  g_last_update = std::chrono::steady_clock::now();
  __imp__sub_8208AB80(ctx, base);
}

// Fills the line at the bottom of the screen, every frame.
REX_EXTERN(__imp__sub_82089BF0);
REX_HOOK_RAW(sub_82089BF0) {
  constexpr uint32_t kButtonY = 0x82005D7C;  // the text " Y "
  const uint32_t line = ctx.r3.u32;
  __imp__sub_82089BF0(ctx, base);
  static const bool usable = TakeTexts(base);
  const Row row = Selected(base);
  if (!usable || !line || !HasReplay(row)) return;
  AddHint(ctx, base, line, kButtonY, gw2::kWatchText);
  if (MayReport(row)) AddHint(ctx, base, line, gw2::GameTextAt(gw2::kWatchText) + kSticksAt, gw2::kReportText);
}

// XShowGamerCardUI(user, player), from A on a row. The SDK has no gamer card, the menu shows ours.
REX_EXTERN(__imp__sub_82094DF0);
REX_HOOK_RAW(sub_82094DF0) {
  const std::string id = gw2::live::ServerId(ctx.r4.u64);
  if (id.empty()) return __imp__sub_82094DF0(ctx, base);
  g_card_player = ctx.r4.u64;
  gw2::menu::RequestOpen(gw2::menu::Icon::kPlayer, id);
  ctx.r3.u64 = 0;
}

// XShowAchievementsUI(user)
REX_EXTERN(__imp__sub_82094DF8);
REX_HOOK_RAW(sub_82094DF8) {
  gw2::menu::RequestOpen(gw2::menu::Icon::kAchievements);
  ctx.r3.u64 = 0;
}
