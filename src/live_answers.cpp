// The SDK reports success for the game's score reads and never writes the results, and it knows no leaderboards. The
// hooks here answer from Boards. The layouts are those of the console's XUSER_STATS_* structures, as the game's
// own readers use them (sub_8208B010, sub_8208B178, sub_8208B3D0, sub_8208C040).
#include "live_answers.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "game_functions.h"
#include "guest_memory.h"
#include "online_board.h"
#include "online_client.h"
#include "replay_round.h"
#include "replay_upload.h"
#include "score_boards.h"

namespace gw2::live {
namespace {

// The sizes of the structures: what is asked, a leaderboard in the answer, a line of it, a friend.
constexpr uint32_t kSpecSize = 136, kViewSize = 16, kRowSize = 48, kFriendSize = 196;
constexpr size_t kLongestName = 15;
constexpr uint32_t kIoPending = 997, kInvalidParameter = 87, kNoMoreFiles = 18, kInsufficientBuffer = 122;
constexpr uint32_t kFirstHandle = 0x0E500001;  // not a handle the SDK gives out

struct State {
  State(const std::filesystem::path& file, Player player) : me(std::move(player)), scores(file) {}
  Player me;
  ScoreFile scores;
  BoardsHere here{scores, me};
  // The records of this run, played while signed in. Only these go to the server: nothing from before the account, from
  // offline play or from an edited file.
  ScoreFile clean;
  online::ClientConfig config;  // the server and the account; empty: offline. Set before the game starts
  std::unique_ptr<online::BoardCache> cache;
  std::unique_ptr<online::BoardsOnline> online;
  std::unique_ptr<online::OnlineClient> client;

  const Boards& boards() const { return online ? static_cast<const Boards&>(*online) : here; }
};
State* g_state = nullptr;  // stays until the process is gone, as the game's threads may still ask

// What the game asked for and fetches with a handle afterwards: friends, or a question about some boards.
struct Request {
  bool friends = false;
  Question question;
  std::vector<uint32_t> boards;
};
std::mutex g_requests_mutex;
std::map<uint32_t, Request> g_requests;
uint32_t g_next_handle = kFirstHandle;

uint32_t AnswerSize(size_t boards, size_t lines) { return uint32_t(8 + boards * kViewSize + lines * kRowSize); }

void PutName(uint8_t* base, uint32_t at, const std::string& name) { std::memcpy(base + at, name.data(), std::min(name.size(), kLongestName)); }

// XUSER_STATS_READ_RESULTS: how many leaderboards and where. Each of these says its number, the players on it, the lines
// here and where they are. A line is the player, the place, the score at 16 and the name at 24.
bool WritePages(uint8_t* base, uint32_t at, uint32_t room, const std::vector<Page>& pages) {
  size_t lines = 0;
  for (const Page& page : pages) lines += page.lines.size();
  const uint32_t size = AnswerSize(pages.size(), lines);
  if (size > room) return false;
  std::memset(base + at, 0, size);
  const uint32_t first_page = at + 8;
  PutU32(base, at, uint32_t(pages.size())), PutU32(base, at + 4, first_page);
  uint32_t row = first_page + kViewSize * uint32_t(pages.size());
  for (uint32_t i = 0; i < pages.size(); ++i) {
    const uint32_t numbers[] = {pages[i].board, pages[i].players, uint32_t(pages[i].lines.size()), row};
    for (uint32_t n = 0; n < 4; ++n) PutU32(base, first_page + i * kViewSize + 4 * n, numbers[n]);
    for (const Line& line : pages[i].lines) {
      PutU64(base, row, line.player.id), PutU32(base, row + 8, line.place), PutU64(base, row + 16, uint64_t(line.score));
      PutName(base, row + 24, line.player.name);
      row += kRowSize;
    }
  }
  return true;
}

// Until the game fetches the answer. Writes the handle for that to `at`.
void Remember(uint8_t* base, uint32_t at, Request request) {
  std::lock_guard lock(g_requests_mutex);
  PutU32(base, at, g_next_handle);
  g_requests.emplace(g_next_handle++, std::move(request));
}

// The two calls that ask for lines differ only in r4: a place, or a player to have in the middle.
uint32_t AskForLines(PPCContext& ctx, uint8_t* base, Question::Kind kind) {
  const uint32_t boards = ctx.r6.u32, specs = ctx.r7.u32, size_at = ctx.r8.u32, handle_at = ctx.r9.u32;
  if (!specs || !size_at || !handle_at || boards == 0 || boards > kBoards) return kInvalidParameter;
  Request request;
  request.question.kind = kind;
  request.question.most = std::min(ctx.r5.u32, kMostLines);
  if (kind == Question::Kind::kFromPlace) request.question.place = ctx.r4.u32; else request.question.players = {ctx.r4.u64};
  for (uint32_t i = 0; i < boards; ++i) request.boards.push_back(GetU32(base, specs + i * kSpecSize));
  PutU32(base, size_at, AnswerSize(boards, size_t(boards) * request.question.most));
  Remember(base, handle_at, std::move(request));
  if (g_state && g_state->cache) g_state->cache->Refresh();  // for the next look; this one shows what is here
  return 0;
}

// Writes the answer to the game's buffer and returns how many entries it has, or nothing when they do not fit.
std::optional<uint32_t> Answer(uint8_t* base, uint32_t buffer, uint32_t room, const Request& request) {
  if (!buffer) return std::nullopt;
  if (!request.friends) {
    std::vector<Page> pages;
    for (const uint32_t board : request.boards) {
      if (g_state) pages.push_back(g_state->boards().Ask(board, request.question));
    }
    return WritePages(base, buffer, room, pages) ? std::optional(1u) : std::nullopt;
  }
  std::vector<Player> friends;
  if (g_state) friends = g_state->boards().Friends();
  friends.resize(std::min<size_t>({friends.size(), request.question.most, room / kFriendSize}));
  for (uint32_t at = buffer; const Player& person : friends) {  // XONLINE_FRIEND: the player, the name at 8, a state
    std::memset(base + at, 0, kFriendSize);
    PutU64(base, at, person.id), PutName(base, at + 8, person.name);
    at += kFriendSize;
  }
  REXLOG_INFO("Friends for the game: {}", friends.size());
  return uint32_t(friends.size());
}

// Whether the replay of a finished round is kept: it has to beat the server's score for the mode, or the best one on
// this PC while the server has not answered yet.
bool KeepReplay(uint32_t view, int64_t score, bool beats_local, bool beats_run) {
  const auto boards = g_state->cache->Snapshot();
  if (!boards) return beats_local;
  if (!beats_run) return false;
  const auto board = boards->views.find(view);
  return board == boards->views.end() || !board->second.mine || score > board->second.mine->score;
}

std::optional<Request> TakeRequest(uint32_t handle) {
  std::lock_guard lock(g_requests_mutex);
  auto node = g_requests.extract(handle);
  return node ? std::optional(std::move(node.mapped())) : std::nullopt;
}

// Sends the account's progress when it differs from what was sent last, so a pass without news costs no request.
online::ExtraUpload ProgressUpload(const OnlineParams& params, online::OnlineClient::Log log) {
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

}  // namespace

void Install(const std::filesystem::path& scores_file, uint64_t xuid, std::string name) {
  g_state = new State(scores_file, {xuid, std::move(name)});
  if (!g_state->scores.Read()) REXLOG_WARN("The scores file was damaged and is kept as .damaged");
}

void ConfigureOnline(const OnlineParams& params) {
  State* const state = g_state;
  if (!state || params.token.empty()) return;
  const std::string url = online::NormalizeBaseUrl(params.url);
  if (url.empty()) {
    REXLOG_WARN("Online: no usable server address, scores stay on this PC");
    return;
  }
  const online::ClientConfig config{url, params.token};
  state->config = config;
  if (!params.name.empty()) state->me.name = params.name;
  const auto log = [](const std::string& line) { REXLOG_INFO("Online: {}", line); };
  state->cache = std::make_unique<online::BoardCache>(config, online::MakeSystemTransport(), log);
  state->online = std::make_unique<online::BoardsOnline>(
      state->here, state->me, *state->cache, [state](uint32_t view) { return state->clean.Best(state->me.id, view); });

  replay::ConfigureSave(params.replay_dir);
  online::ReplayHooks replays;
  const auto dir = params.replay_dir;
  replays.pending = [dir] { return replay_upload::ListPending(dir, replay::kEngineRevision); };
  replays.sent = [dir](uint32_t view, int64_t score) { replay_upload::MarkSent(dir, view, score); };
  replays.refused = [dir, tell = params.refused](const online::PendingReplay& replay, online::ReplayRefusal reason) {
    if (replay.older_game && reason == online::ReplayRefusal::kOutdated) return;  // from before an update, nothing helps it
    if (!replay_upload::MarkRefused(dir, replay.view, replay.score)) return;
    REXLOG_WARN("Online: the server did not accept the score {} in view {}", replay.score, replay.view);
    if (tell) tell(reason);
  };
  state->client = std::make_unique<online::OnlineClient>(
      config, online::MakeSystemTransport(), [state] { return state->clean.AllOf(state->me.id); }, log,
      online::ClientTiming{}, [state] { state->cache->Refresh(); }, std::move(replays),
      ProgressUpload(params, log));
  REXLOG_INFO("Online: signed in as \"{}\"", params.name);
}

void OnScore(uint64_t xuid, uint32_t view, int64_t score) {
  State* const state = g_state;
  if (!state || xuid != state->me.id) return;
  const bool beats_local = state->scores.Offer(xuid, view, score);
  if (beats_local) REXLOG_INFO("Score saved: view {} = {}", view, score);
  if (!state->client || score <= 0 || score > UINT32_MAX) return;
  const bool beats_run = state->clean.Offer(xuid, view, score);
  if (KeepReplay(view, score, beats_local, beats_run)) replay::OnNewBest(view, uint32_t(score));
  if (beats_run) state->client->ScoresChanged();
}

bool IsOwnPlayer(uint64_t player) { return g_state && player == g_state->me.id; }

std::string ServerId(uint64_t player) {
  if (!g_state || !g_state->cache || !player) return {};
  if (!IsOwnPlayer(player)) return std::format("{:016X}", player);
  const auto boards = g_state->cache->Snapshot();  // the own row has the id of the profile on this PC
  return boards ? boards->me : std::string();
}

bool RowHasReplay(uint64_t player, uint32_t view) {
  const std::string id = ServerId(player);
  const auto boards = id.empty() ? nullptr : g_state->cache->Snapshot();
  if (!boards) return false;
  const auto board = boards->views.find(view);
  if (board == boards->views.end()) return false;
  const uint64_t number = online::XuidFromHex(id);
  for (const auto* rows : {&board->second.rows, &board->second.around, &board->second.friends}) {
    for (const auto& row : *rows) {
      if (row.replay && online::XuidFromHex(row.xuid) == number) return true;
    }
  }
  return false;
}

bool FetchReplay(uint64_t player, uint32_t view, std::string& file, std::string& why) {
  const std::string id = ServerId(player);
  if (id.empty()) return why = "offline", false;
  auto fetched = online::GetReplay(*online::MakeSystemTransport(), g_state->config.url, g_state->config.token, id, view);
  if (fetched.result == online::ReplayFetch::kOk) return file = std::move(fetched.file), true;
  why = fetched.result == online::ReplayFetch::kMissing ? "no replay" : fetched.message;
  return false;
}

bool ReportReplay(uint64_t player, uint32_t view, int64_t score, std::string& why) {
  const std::string id = ServerId(player);
  if (id.empty() || IsOwnPlayer(player)) return why = "not possible for this player", false;
  switch (online::ReportReplay(*online::MakeSystemTransport(), g_state->config.url, g_state->config.token, id, view, score)) {
    case online::ReportResult::kOk: return true;
    case online::ReportResult::kStale: why = "the replay was replaced or removed"; break;
    case online::ReportResult::kRetry: why = "no connection, or the server is busy"; break;
    case online::ReportResult::kRejected: why = "the server refuses this account"; break;
  }
  return false;
}

void ProgressChanged() {
  if (g_state && g_state->client) g_state->client->ExtraChanged();
}

}  // namespace gw2::live

using namespace gw2::live;

// XUserReadStats(title, xuid count, xuids, spec count, specs, size*, results*, overlapped). The first call only asks for
// the size. The game does not clear the buffer, so it must never be left as it is.
REX_EXTERN(__imp__sub_820955D0);
REX_HOOK_RAW(sub_820955D0) {
  const uint32_t players = ctx.r4.u32, ids = ctx.r5.u32, boards = ctx.r6.u32, specs = ctx.r7.u32, results = ctx.r9.u32;
  const uint32_t room = results && ctx.r8.u32 ? gw2::GetU32(base, ctx.r8.u32) : 0;
  if (room >= AnswerSize(0, 0)) {
    std::vector<Page> pages;
    if (g_state && ids && specs && players <= 1000 && boards <= gw2::kBoards) {
      Question question{.kind = Question::Kind::kThesePlayers};
      for (uint32_t i = 0; i < players; ++i) question.players.push_back(gw2::GetU64(base, ids + 8 * i));
      for (uint32_t i = 0; i < boards; ++i) pages.push_back(g_state->boards().Ask(gw2::GetU32(base, specs + i * kSpecSize), question));
    }
    if (!WritePages(base, results, room, pages)) WritePages(base, results, room, {});
  }
  __imp__sub_820955D0(ctx, base);  // checks the size and completes the overlapped
}

// XUserCreateStatsEnumeratorByRank(title, first rank, rows, spec count, specs, size*, handle*)
REX_HOOK_RAW(sub_820956B8) { ctx.r3.u64 = AskForLines(ctx, base, Question::Kind::kFromPlace); }

// XUserCreateStatsEnumeratorByXuid(title, xuid, rows, spec count, specs, size*, handle*)
REX_HOOK_RAW(sub_82095718) { ctx.r3.u64 = AskForLines(ctx, base, Question::Kind::kAroundPlayer); }

// XFriendsCreateEnumerator(user, first, count, size*, handle*)
REX_HOOK_RAW(sub_820E8A98) {
  const uint32_t size = ctx.r6.u32, handle = ctx.r7.u32;
  if (!size || !handle) {
    ctx.r3.u64 = kInvalidParameter;
    return;
  }
  const uint32_t count = std::clamp<uint32_t>(ctx.r5.u32, 1, kMostLines);
  gw2::PutU32(base, size, count * kFriendSize);
  Remember(base, handle, {.friends = true, .question = {.most = count}});
  ctx.r3.u64 = 0;
}

// XEnumerate(handle, buffer, size, count*, overlapped): ours for the three above, otherwise the SDK's.
REX_EXTERN(__imp__sub_820958D0);
REX_HOOK_RAW(sub_820958D0) {
  const auto request = TakeRequest(ctx.r3.u32);
  if (!request) {
    __imp__sub_820958D0(ctx, base);
    return;
  }
  const uint32_t buffer = ctx.r4.u32, size = ctx.r5.u32, count = ctx.r6.u32, overlapped = ctx.r7.u32;
  const auto entries = Answer(base, buffer, size, *request);
  const uint32_t result = !entries ? kInsufficientBuffer : *entries ? 0 : kNoMoreFiles;
  if (count) gw2::PutU32(base, count, entries.value_or(0));
  if (overlapped) {  // XOVERLAPPED: result, length; the game polls the result
    gw2::PutU32(base, overlapped + 4, entries.value_or(0));
    gw2::PutU32(base, overlapped + 24, 0);
    gw2::PutU32(base, overlapped, result);
  }
  ctx.r3.u64 = overlapped ? kIoPending : result;
}
