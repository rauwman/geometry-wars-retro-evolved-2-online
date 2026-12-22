#include "live_fix.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <iterator>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include "guest_memory.h"
#include "online_board.h"
#include "online_client.h"
#include "replay_round.h"
#include "replay_upload.h"
#include "options_menu_rules.h"
#include "score_notice.h"

REXCVAR_DEFINE_BOOL(gw2_local_live, true, "Geometry Wars",
                    "Serve the game's Xbox Live scores and leaderboards from a local file; nothing goes online")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace gw2::live {
namespace {

constexpr uint32_t kSignedInLocally = 1;
constexpr uint32_t kSignedInToLive = 2;
constexpr uint32_t kInputStateGamepadOffset = 4;

struct Services {
  Services(std::filesystem::path file, LocalUser user) : stats(std::move(file)), board(stats, std::move(user)) {}

  LocalStats stats;
  // The scores the server may see: only games finished in this run while signed in. It
  // lives in memory and starts empty, so nothing from before the account, from offline play or from an edited save
  // reaches the server.
  LocalStats clean;
  std::atomic<online::OnlineClient*> client{nullptr};  // set once by ConfigureOnline, never freed
  std::atomic<online::BoardCache*> cache{nullptr};      // the friends' boards, likewise
  std::atomic<const BoardSource*> source{nullptr};      // what answers the game's leaderboard queries
  LocalLeaderboard board;
  EnumeratorRegistry enumerators;
};

// Never freed: hooks may still run while the process exits.
std::atomic<Services*> g_services{nullptr};
AppBridge g_bridge;

Services* Active() { return g_services.load(std::memory_order_acquire); }

bool Succeeded(PPCContext& ctx, uint8_t* base, uint32_t overlapped) {
  uint32_t status = ctx.r3.u32;
  if (status == kErrorIoPending && overlapped) status = LoadBE32(base, overlapped);
  return status == kErrorSuccess;
}

// Opening a leaderboard asks the server for fresh boards (the answer is usually "unchanged"). The screen is served from
// what the cache holds right now, so it never waits; a burst of queries asks once.
void RefreshBoardsSoon(Services* services) {
  online::BoardCache* cache = services->cache.load(std::memory_order_acquire);
  if (!cache) return;
  static std::atomic<int64_t> last_ms{0};
  const int64_t now =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  int64_t before = last_ms.load(std::memory_order_relaxed);
  if (now - before < 3000 || !last_ms.compare_exchange_strong(before, now)) return;
  cache->Refresh();
}

// The first few leaderboard queries are logged, to see what each filter of the game's leaderboard screen asks for.
bool LogQuery() {
  static std::atomic<int> logged{0};
  return logged.fetch_add(1) < 60;
}

bool CreateStatsEnumerator(PPCContext& ctx, uint8_t* base, StatsQuery::Kind kind) {
  Services* services = Active();
  if (!services || ctx.r3.u32 != 0) return false;
  if (LogQuery()) {
    REXLOG_INFO("Leaderboard query: {} pivot {} rows {} views {} (first view id {})",
                kind == StatsQuery::Kind::kRanked ? "by rank" : "around xuid",
                kind == StatsQuery::Kind::kRanked ? ctx.r4.u32 : ctx.r4.u64, ctx.r5.u32, ctx.r6.u32,
                ctx.r6.u32 && ctx.r7.u32 ? LoadBE32(base, ctx.r7.u32) : 0xFFFFFFFFu);
  }

  const bool ranked = kind == StatsQuery::Kind::kRanked;
  const uint64_t pivot = ranked ? ctx.r4.u32 : ctx.r4.u64;
  uint32_t handle = 0;
  ctx.r3.u64 = CreateEnumerator(base, services->enumerators, kind, pivot, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32,
                                ctx.r8.u32, ctx.r9.u32, &handle);
  RefreshBoardsSoon(services);
  return true;
}

// Whether the replay of a finished round is kept. Signed in with the server's boards known: the round has to beat the
// server's score for the mode (not the old best on this PC) and the best of this run, so a worse round never replaces
// a replay. Signed in without boards (server not reached yet): the best on this PC decides. Offline never gets here.
bool BeatsReplayBar(Services* services, uint32_t view, int64_t score, bool beats_local, bool beats_run) {
  online::BoardCache* cache = services->cache.load(std::memory_order_acquire);
  const auto boards = cache ? cache->Snapshot() : nullptr;
  if (!boards) return beats_local;
  if (!beats_run) return false;
  const auto board = boards->views.find(view);
  if (board == boards->views.end() || !board->second.mine) return true;
  return score > board->second.mine->score;
}

// One detector per controller the game reads.
OptionsComboDetector g_options_combo[4];

void FilterGuestInput(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
  if (!state || ctx.r3.u32 != 0) return;
  uint16_t buttons = LoadBE16(base, state + kInputStateGamepadOffset);
  if (user < std::size(g_options_combo)) {
    if (g_options_combo[user].Poll(buttons) && g_bridge.toggle_options) g_bridge.toggle_options();
    if (g_options_combo[user].held()) {
      // The game never sees the pair that opens or closes the menu.
      buttons &= uint16_t(~kOptionsMenuButtons);
      StoreBE<uint16_t>(base, state + kInputStateGamepadOffset, buttons);
    }
  }
}

}  // namespace

void Install(InstallParams params) {
  g_bridge = std::move(params.bridge);
  if (!REXCVAR_GET(gw2_local_live)) {
    REXLOG_INFO("Local Live services are disabled (gw2_local_live=false)");
    return;
  }
  auto* services = new Services(std::move(params.stats_file), std::move(params.user));
  const LoadResult loaded = services->stats.Load();
  REXLOG_INFO("Local Live services ready, stats file {}",
              loaded == LoadResult::kLoaded    ? "loaded"
              : loaded == LoadResult::kMissing ? "not created yet"
                                               : "was corrupt");
  services->source.store(&services->board, std::memory_order_release);
  g_services.store(services, std::memory_order_release);
}

std::string g_replay_url;    // set once by ConfigureOnline before the game starts
std::string g_replay_token;

bool ProfileAvailable() {
  Services* services = Active();
  return services && services->cache.load(std::memory_order_acquire) && !g_replay_url.empty();
}

std::optional<online::PlayerProfile> FetchPlayerProfile(uint64_t game_id) {
  Services* services = Active();
  online::BoardCache* cache = services ? services->cache.load(std::memory_order_acquire) : nullptr;
  if (!cache || g_replay_url.empty()) return std::nullopt;
  std::string xuid;
  if (game_id == services->board.user().xuid) {
    // The signed-in player's own row carries the game's local id; the server knows the player by its own.
    cache->WaitForFirstAnswer(3000);
    const auto boards = cache->Snapshot();
    if (!boards) return std::nullopt;
    xuid = boards->me;
  } else {
    char text[20];
    std::snprintf(text, sizeof(text), "%016llX", static_cast<unsigned long long>(game_id));
    xuid = text;
  }
  const auto transport = online::MakeSystemTransport();
  return online::FetchProfile(*transport, g_replay_url, g_replay_token, xuid);
}

std::string AddFriend(const std::string& name) {
  const auto transport = online::MakeSystemTransport();
  const auto result = online::SendFriendRequest(*transport, g_replay_url, g_replay_token, name);
  if (!result.ok()) return result.message.empty() ? online::DescribeError(result.error) : result.message;
  if (Services* services = Active()) {
    if (online::BoardCache* cache = services->cache.load(std::memory_order_acquire)) cache->Refresh();
  }
  return {};
}

std::string RemoveFriend(const std::string& xuid) {
  const auto transport = online::MakeSystemTransport();
  const auto result = online::AnswerFriend(*transport, g_replay_url, g_replay_token, online::FriendAction::kRemove, xuid);
  if (!result.ok()) return result.message.empty() ? online::DescribeError(result.error) : result.message;
  if (Services* services = Active()) {
    if (online::BoardCache* cache = services->cache.load(std::memory_order_acquire)) cache->Refresh();
  }
  return {};
}

void ReloadStats(const std::filesystem::path& file) {
  Services* services = Active();
  if (services && services->stats.Reopen(file) == LoadResult::kCorrupt) {
    REXLOG_WARN("Local Live: the stats file could not be read after a restore");
  }
}

void ProgressChanged() {
  Services* services = Active();
  if (online::OnlineClient* client = services ? services->client.load(std::memory_order_acquire) : nullptr) {
    client->ExtraChanged();
  }
}

// Sends the account's progress when it differs from what was sent last, so a pass without news costs no request.
static online::ExtraUpload ProgressUpload(const OnlineParams& params, online::OnlineClient::Log log) {
  if (!params.progress) return {};
  return [read = params.progress, merged = params.progress_merged, log = std::move(log),
          sent = std::optional<AccountProgress>()](online::HttpTransport& transport, const online::ClientConfig& config,
                                                   std::string* why) mutable {
    const AccountProgress mine = read();
    if (sent && *sent == mine) return online::UploadResult::kOk;
    const online::ProgressResult result = online::SyncProgress(transport, config.url, config.token, mine);
    if (why) *why = result.message;
    switch (result.error) {
      case online::AccountError::kNone:
        log("Progress and " + std::to_string(mine.achievements.size()) + " achievement(s) are on the server");
        if (merged) merged(result.progress);
        break;
      case online::AccountError::kUnreachable:
      case online::AccountError::kRateLimited:
      case online::AccountError::kServer:
        return online::UploadResult::kRetry;
      case online::AccountError::kBadToken:
        return online::UploadResult::kRejected;
      default:
        log("The server did not take the progress (" + result.message + ")");
        break;
    }
    sent = mine;
    return online::UploadResult::kOk;
  };
}

void ConfigureOnline(const OnlineParams& params) {
  Services* services = Active();
  if (!services) return;
  if (!params.name.empty()) services->board.SetUserName(params.name);
  if (params.token.empty()) return;
  const std::string url = online::NormalizeBaseUrl(params.url);
  if (url.empty()) {
    REXLOG_WARN("Online: the server address is not usable, scores stay on this PC");
    return;
  }
  g_replay_url = url;
  g_replay_token = params.token;
  const uint64_t xuid = services->board.user().xuid;
  const auto log = [](const std::string& line) { REXLOG_INFO("Online: {}", line); };
  auto* cache = new online::BoardCache({url, params.token}, online::MakeSystemTransport(), log);
  auto* remote = new online::RemoteLeaderboard(
      services->board, *cache, params.name, [services, xuid](uint32_t view) { return services->clean.Best(xuid, view); });
  online::ReplayHooks replay_hooks;
  if (!params.replay_dir.empty()) {
    const std::filesystem::path dir = params.replay_dir;
    replay_hooks.pending = [dir] { return gw2::replay_upload::ListPending(dir, gw2::replay::kEngineRevision); };
    replay_hooks.sent = [dir](uint32_t view, int64_t score) { gw2::replay_upload::MarkSent(dir, view, score); };
    replay_hooks.refused = [dir](const online::PendingReplay& replay, online::ReplayRefusal reason) {
      // Told once per score. A replay left over from before an update is not worth a notice: updating cannot help it.
      if (replay.older_game && reason == online::ReplayRefusal::kOutdated) return;
      if (gw2::replay_upload::MarkRefused(dir, replay.view, replay.score)) gw2::ShowScoreNotice(reason);
    };
  }
  auto* client = new online::OnlineClient(
      {url, params.token}, online::MakeSystemTransport(), [services, xuid] { return services->clean.BestAll(xuid); }, log,
      {}, [cache] { cache->Refresh(); }, std::move(replay_hooks), ProgressUpload(params, log));
  services->cache.store(cache, std::memory_order_release);
  services->source.store(remote, std::memory_order_release);
  services->client.store(client, std::memory_order_release);
  REXLOG_INFO("Online: signed in as \"{}\"", params.name);
}

bool FetchReplay(uint64_t game_xuid, uint32_t view, std::string* file, std::string* why) {
  Services* services = Active();
  online::BoardCache* cache = services ? services->cache.load(std::memory_order_acquire) : nullptr;
  if (!services || !cache || g_replay_url.empty()) {
    *why = "offline";
    return false;
  }
  std::string xuid;
  if (game_xuid == services->board.user().xuid) {
    // The signed-in player's own row carries the game's local id; the server knows the player by its own.
    const auto boards = cache->Snapshot();
    if (!boards || boards->me.empty()) {
      *why = "the server has not named this player yet";
      return false;
    }
    xuid = boards->me;
  } else {
    char text[20];
    std::snprintf(text, sizeof(text), "%016llX", static_cast<unsigned long long>(game_xuid));
    xuid = text;
  }
  const auto transport = online::MakeSystemTransport();
  online::FetchedReplay fetched = online::GetReplay(*transport, g_replay_url, g_replay_token, xuid, view);
  if (fetched.result != online::ReplayFetch::kOk) {
    *why = fetched.result == online::ReplayFetch::kMissing ? "no replay" : fetched.message;
    return false;
  }
  *file = std::move(fetched.file);
  return true;
}

bool RowHasReplay(uint64_t game_xuid, uint32_t view) {
  Services* services = Active();
  online::BoardCache* cache = services ? services->cache.load(std::memory_order_acquire) : nullptr;
  if (!services || !cache) return false;
  const auto boards = cache->Snapshot();
  if (!boards) return false;
  const auto board = boards->views.find(view);
  if (board == boards->views.end()) return false;
  std::string xuid;
  if (game_xuid == services->board.user().xuid) {
    xuid = boards->me;
  } else {
    char text[20];
    std::snprintf(text, sizeof(text), "%016llX", static_cast<unsigned long long>(game_xuid));
    xuid = text;
  }
  if (xuid.empty()) return false;
  const auto same = [&xuid](const std::string& other) {
    if (other.size() != xuid.size()) return false;
    for (size_t i = 0; i < other.size(); ++i) {
      if (std::toupper(static_cast<unsigned char>(other[i])) != std::toupper(static_cast<unsigned char>(xuid[i]))) return false;
    }
    return true;
  };
  for (const auto* list : {&board->second.rows, &board->second.around, &board->second.friends}) {
    for (const auto& row : *list) {
      if (row.replay && same(row.xuid)) return true;
    }
  }
  return false;
}

bool IsOwnPlayer(uint64_t game_xuid) {
  Services* services = Active();
  return services && game_xuid == services->board.user().xuid;
}

bool ReportReplay(uint64_t game_xuid, uint32_t view, int64_t score, std::string* why) {
  Services* services = Active();
  online::BoardCache* cache = services ? services->cache.load(std::memory_order_acquire) : nullptr;
  if (!services || !cache || g_replay_url.empty()) {
    *why = "offline";
    return false;
  }
  std::string xuid;
  if (game_xuid == services->board.user().xuid) {
    *why = "own replay";
    return false;
  }
  char text[20];
  std::snprintf(text, sizeof(text), "%016llX", static_cast<unsigned long long>(game_xuid));
  xuid = text;
  const auto transport = online::MakeSystemTransport();
  switch (online::ReportReplay(*transport, g_replay_url, g_replay_token, xuid, view, score)) {
    case online::ReportResult::kOk: return true;
    case online::ReportResult::kStale: *why = "the replay was replaced or removed"; return false;
    case online::ReportResult::kRetry: *why = "no connection or the server is busy"; return false;
    case online::ReportResult::kRejected: *why = "the server refuses this account"; return false;
  }
  return false;
}

}  // namespace gw2::live

using namespace gw2;
using namespace gw2::live;

// XUserGetSigninState: the game only treats a player as eligible for scores and leaderboards when it
// reports signed in to Live. ReXGlue's local profile reports signed in locally.
REX_EXTERN(__imp__sub_820955C8);
REX_HOOK_RAW(sub_820955C8) {
  const uint32_t user = ctx.r3.u32;
  __imp__sub_820955C8(ctx, base);
  if (user != 0 || ctx.r3.u32 != kSignedInLocally || !Active()) return;
  ctx.r3.u64 = kSignedInToLive;
}

// XSessionWriteStats(session, xuid, view count, views, overlapped): the score of a finished game.
REX_EXTERN(__imp__sub_820E88F8);
REX_HOOK_RAW(sub_820E88F8) {
  const uint64_t xuid = ctx.r4.u64;
  const uint32_t view_count = ctx.r5.u32;
  const uint32_t views = ctx.r6.u32;
  const uint32_t overlapped = ctx.r7.u32;
  __imp__sub_820E88F8(ctx, base);
  Services* services = Active();
  if (!services || !Succeeded(ctx, base, overlapped)) return;
  if (xuid != services->board.user().xuid) return;
  if (gw2::replay::WritesBlocked()) {
    for (const ScoreWrite& write : ParseScoreWrites(base, views, view_count)) {
      REXLOG_INFO("Replay: playback ended with score {} in view {}; nothing is saved", write.score, write.view);
      gw2::replay::OnPlaybackScore(write.view, write.score);
    }
    return;
  }

  online::OnlineClient* client = services->client.load(std::memory_order_acquire);
  bool clean_changed = false;
  for (const ScoreWrite& write : ParseScoreWrites(base, views, view_count)) {
    const RecordResult recorded = services->stats.Record(xuid, write.view, write.score);
    if (recorded == RecordResult::kNotSaved) {
      REXLOG_WARN("New best score in view {} kept in memory: the stats file could not be written", write.view);
    }
    const bool clean_better =
        client && services->clean.Record(xuid, write.view, write.score) != RecordResult::kUnchanged;
    if (clean_better) clean_changed = true;
    if (client && write.score > 0 && write.score <= UINT32_MAX &&
        BeatsReplayBar(services, write.view, write.score, recorded != RecordResult::kUnchanged, clean_better)) {
      gw2::replay::OnNewBest(write.view, static_cast<uint32_t>(write.score));
    }
  }
  if (clean_changed) client->ScoresChanged();
}

// XUserWriteProfileSettings(user, count, settings, overlapped): the game's progress (unlocked modes, per-mode progress).
// After a playback the call goes through with no settings, so the game gets its answer and nothing is written.
REX_EXTERN(__imp__sub_820E8A20);
REX_HOOK_RAW(sub_820E8A20) {
  if (gw2::replay::WritesBlocked()) {
    REXLOG_INFO("Replay: {} profile setting(s) not written after a playback", ctx.r4.u32);
    ctx.r4.u64 = 0;
  }
  __imp__sub_820E8A20(ctx, base);
  if (!gw2::replay::WritesBlocked()) gw2::live::ProgressChanged();
}

// XUserWriteAchievements(count, achievements, overlapped). A playback must not unlock anything: the run may be somebody
// else's.
REX_EXTERN(__imp__sub_820954A0);
REX_HOOK_RAW(sub_820954A0) {
  if (gw2::replay::WritesBlocked()) {
    REXLOG_INFO("Replay: {} achievement(s) not unlocked by a playback", ctx.r3.u32);
    ctx.r3.u64 = 0;
  }
  __imp__sub_820954A0(ctx, base);
}

// XUserCreateStatsEnumeratorByRank / ByXuid: ReXGlue only stubs the underlying call.
REX_EXTERN(__imp__sub_820956B8);
REX_HOOK_RAW(sub_820956B8) {
  if (!CreateStatsEnumerator(ctx, base, StatsQuery::Kind::kRanked)) __imp__sub_820956B8(ctx, base);
}

REX_EXTERN(__imp__sub_82095718);
REX_HOOK_RAW(sub_82095718) {
  if (!CreateStatsEnumerator(ctx, base, StatsQuery::Kind::kAround)) __imp__sub_82095718(ctx, base);
}

// XFriendsCreateEnumerator(user, first, max, size ptr, handle ptr): the game's friend list is empty (ReXGlue fails the
// call). With a board, the server's players are the friends, so the game asks for their scores itself.
REX_EXTERN(__imp__sub_820E8A98);
REX_HOOK_RAW(sub_820E8A98) {
  if (Services* services = Active()) {
    const BoardSource& source = *services->source.load(std::memory_order_acquire);
    uint32_t handle = 0;
    if (CreateFriendsEnumerator(base, services->enumerators, source, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, &handle)) {
      REXLOG_INFO("Leaderboard: friend list with {} player(s) handed to the game", LoadBE32(base, ctx.r6.u32) / kFriendSize);
      ctx.r3.u64 = kErrorSuccess;
      return;
    }
    REXLOG_INFO("Leaderboard: friend list asked for, no players to give ({} max, size ptr {:08X}, handle ptr {:08X})",
                ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  }
  __imp__sub_820E8A98(ctx, base);
}

// XEnumerate(handle, buffer, size, items, overlapped). Other handles (friends, achievements) are
// ReXGlue's.
REX_EXTERN(__imp__sub_820958D0);
REX_HOOK_RAW(sub_820958D0) {
  if (Services* services = Active()) {
    const uint32_t handle = ctx.r3.u32;
    if (const auto query = services->enumerators.Take(handle)) {
      ctx.r3.u64 = ServeEnumeration(base, *services->source.load(std::memory_order_acquire), *query, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
      return;
    }
  }
  __imp__sub_820958D0(ctx, base);
}

// XUserReadStats(title, xuid count, xuids, spec count, specs, size ptr, results, overlapped): the
// game's own scores and its friends'. ReXGlue accepts the request and leaves the results empty.
REX_EXTERN(__imp__sub_820955D0);
REX_HOOK_RAW(sub_820955D0) {
  const uint32_t xuid_count = ctx.r4.u32;
  const uint32_t xuids = ctx.r5.u32;
  const uint32_t spec_count = ctx.r6.u32;
  const uint32_t specs = ctx.r7.u32;
  const uint32_t size_ptr = ctx.r8.u32;
  const uint32_t results = ctx.r9.u32;
  const uint32_t overlapped = ctx.r10.u32;
  __imp__sub_820955D0(ctx, base);
  Services* services = Active();
  if (services && LogQuery()) {
    REXLOG_INFO("Leaderboard read: {} xuid(s), {} view(s), buffer {} bytes, results {}, first view id {}", xuid_count,
                spec_count, size_ptr ? LoadBE32(base, size_ptr) : 0, results ? "given" : "none",
                spec_count && specs ? LoadBE32(base, specs) : 0xFFFFFFFFu);
  }
  if (services && !results && size_ptr && xuid_count > 1 && spec_count && spec_count <= kMaxSpecs &&
      Succeeded(ctx, base, overlapped)) {
    // Every player may have a row in each view; make sure the game's buffer has room for them.
    const uint32_t wanted = ReadStatsSize(spec_count, xuid_count);
    if (wanted > LoadBE32(base, size_ptr)) StoreBE32(base, size_ptr, wanted);
  }
  if (!services || !results || !size_ptr || !Succeeded(ctx, base, overlapped)) return;

  ServeReadStats(base, *services->source.load(std::memory_order_acquire), xuid_count, xuids, spec_count, specs, LoadBE32(base, size_ptr), results);
}

// XamShowAchievementsUI(user): opens the menu's Achievements page instead of ReXGlue's stub.
REX_EXTERN(__imp__sub_82094DF8);
REX_HOOK_RAW(sub_82094DF8) {
  if (!g_bridge.open_achievements) {
    __imp__sub_82094DF8(ctx, base);
    return;
  }
  g_bridge.open_achievements();
  ctx.r3.u64 = kErrorSuccess;
}

// XInputGetState(user, state): the game never sees the L3 + R3 that opens and closes the options menu.
REX_EXTERN(__imp__sub_82094B60);
REX_HOOK_RAW(sub_82094B60) {
  const uint32_t user = ctx.r3.u32;
  const uint32_t state = ctx.r4.u32;
  __imp__sub_82094B60(ctx, base);
  // The game's input is what it sees after the filter, so the replay samples after it and, during a playback,
  // replaces it without the filter getting a say (no options menu from the player's pad).
  if (!gw2::replay::PlaybackActive()) FilterGuestInput(ctx, base, user, state);
  gw2::replay::ObserveGuestInput(ctx, base, user, state);
}
