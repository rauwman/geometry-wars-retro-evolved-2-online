// Plays a replay from the game's menu, and the check that plays one as fast as it can and writes down the result.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <span>
#include <string_view>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>

#include "guest_memory.h"
#include "replay_file.h"
#include "replay_parts.h"
#include "replay_round.h"

REX_EXTERN(sub_8208FFF0);
REX_EXTERN(sub_82032F90);
REX_EXTERN(sub_820334F8);
REX_EXTERN(sub_820335B0);  // ends a running round; the pause menu's "quit" is li r3,1 and a jump to it

namespace gw2::replay {

// What sub_8208D410 does once a single player mode is chosen: close the menu screens (sub_8208FFF0 with the handler's
// arguments), set the mode's setup callback (sub_82032F90 writes 0x821993CC) and request the start for the pad
// (sub_820334F8 sets flow state 1 and 0x821993EC).
void StartRound(PPCContext& ctx, uint8_t* base, uint32_t setup, uint32_t pad) {
  PPCContext local = ctx;
  local.r3.u64 = 0;
  local.r4.u64 = 0;
  local.r5.u64 = 0x8207CA48;
  local.r6.u64 = 0;
  local.r7.u64 = 0;
  local.r8.u64 = 0;
  sub_8208FFF0(local, base);
  local = ctx;
  local.r3.u64 = setup;
  sub_82032F90(local, base);
  local = ctx;
  local.r3.u64 = pad;
  sub_820334F8(local, base);
}

namespace {

// The setup callback of each mode, indexed by view id (0 Deadline, 1 Evolved, 2 Sequence, 3 Waves, 4 Pacifism, 5 King):
// the callbacks of sub_8208D410's jump table in ascending address order. Hypothesis until a playback of each mode has
// shown 0x8219D254 equal to the file's mode (the viewer logs it).
constexpr uint32_t kModeSetups[6] = {0x82034EA0, 0x82034F38, 0x82034FA8, 0x82035030, 0x820350B0, 0x82035130};

// Replay check (GW2_REPLAY_VERIFY=<result file>, with GW2_REPLAY_VIEWTEST=<replay>): the replay is played as fast as
// the host can (frame_limiter.cpp), then this writes what the game reached as one JSON object and ends the process.
// Playback writes nothing of the player's, so nothing is lost by the hard exit. status: match (the game reached the
// header's score), mismatch, aborted, or refused (the file could not be played: reason).
const char* VerifyResultPath() {
  static const char* path = [] {
    const char* text = std::getenv("GW2_REPLAY_VERIFY");
    return text && *text ? text : nullptr;
  }();
  return path;
}

std::string JsonText(std::string_view text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') out += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    out += c;
  }
  return out + '"';
}

[[noreturn]] void FinishVerify(std::string_view status, const std::string& fields) {
  const std::string json = "{\"status\": " + JsonText(status) + fields + ", \"checker\": " + JsonText(GW2_PORT_VERSION) + "}\n";
  if (std::FILE* file = std::fopen(VerifyResultPath(), "wb")) {
    std::fwrite(json.data(), 1, json.size(), file);
    std::fclose(file);
  }
  REXLOG_INFO("Replay check: {}", json.substr(0, json.size() - 1));
  EndProcess();
}

// Plays a downloaded replay from the game's menu. The viewing player's own state must not change: replay_round.cpp blocks
// the writes (WritesBlocked) from the round setup on; this class starts the round, watches it end and gets the game back to
// its menu, where the writes open again. All of Poll() runs on the guest thread that reads the pad.
class Viewer {
 public:
  ViewStart Request(std::span<const uint8_t> file, std::string* why) {
    replay_file::Replay replay;
    std::string error;
    if (!replay_file::Decode(file, &replay, &error)) {
      if (why) *why = error;
      return ViewStart::kBadFile;
    }
    if (replay.pads.size() != 1) {
      if (why) *why = "the replay has more than one pad";
      return ViewStart::kBadFile;
    }
    if (replay.game_build < kOldestPlayableRevision || replay.game_build > kEngineRevision) {
      if (why) *why = "the replay was recorded by another game build";
      return ViewStart::kWrongBuild;
    }
    std::lock_guard lock(mutex_);
    if (phase_ != Phase::kIdle && phase_ != Phase::kSettling) return ViewStart::kBusy;
    replay_ = std::move(replay);
    result_ = {};
    result_.mode = replay_.mode;
    result_.header_score = replay_.score;
    have_result_ = false;
    reads_ = 0;
    phase_ = Phase::kQueued;
    REXLOG_INFO("Viewer: playback of a mode {} replay queued ({} steps, score {})", replay_.mode, replay_.steps(),
                replay_.score);
    return ViewStart::kOk;
  }

  // Not busy while settling: the menu is back and the next screen can open, only the writes stay blocked a moment longer.
  bool Busy() {
    std::lock_guard lock(mutex_);
    return phase_ != Phase::kIdle && phase_ != Phase::kSettling;
  }

  bool TakeResult(ViewerResult* out) {
    std::lock_guard lock(mutex_);
    if (!have_result_) return false;
    have_result_ = false;
    if (out) *out = result_;
    return true;
  }

  void OnScore(uint32_t view, int64_t score) {
    std::lock_guard lock(mutex_);
    if (phase_ == Phase::kIdle) return;
    if (view == result_.mode) result_.reached_score = score;
  }

  // Called for every pad read of user 0, before the game gets the answer.
  void Poll(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
    if (user != 0 || !state) return;
    std::lock_guard lock(mutex_);
    if (phase_ == Phase::kIdle) return;
    const uint32_t flow = GetU32(base, kFlowState);
    const int32_t active = static_cast<int32_t>(GetU32(base, kActivePad));
    if (flow != last_flow_) {
      REXLOG_INFO("Viewer: flow state {} -> {} (phase {}, {} reads)", last_flow_, flow, static_cast<int>(phase_), reads_);
      last_flow_ = flow;
    }
    ++reads_;
    switch (phase_) {
      case Phase::kQueued:
        // The menu must be up with a pad active; a few reads of calm let the menu finish its own input handling.
        if (flow != 0 || active < 0 || active > 3) {
          calm_ = 0;
          return;
        }
        if (++calm_ < kCalmReads) return;
        BeginViewer(replay_);
        StartRound(ctx, base, kModeSetups[replay_.mode], static_cast<uint32_t>(active));
        REXLOG_INFO("Viewer: round requested (mode {}, pad {}), flow state now {}", replay_.mode, active,
                    GetU32(base, kFlowState));
        phase_ = Phase::kRound;
        reads_ = 0;
        mode_checked_ = false;
        abort_sent_ = false;
        return;
      case Phase::kRound:
        if (!mode_checked_ && flow == 2) {
          mode_checked_ = true;
          const uint32_t mode = GetU32(base, kModeVariable);
          REXLOG_INFO("Viewer: the game runs mode {} for a replay of mode {}", mode, replay_.mode);
        }
        if (test_abort_reads_ && reads_ >= test_abort_reads_) RequestAbort();
        if (AbortRequested() && !abort_sent_ && (flow == 2 || flow == 3)) {
          // Back: end the round the way the pause menu's "quit" does (reason 1). The game goes on to its end-of-round
          // path as usual; the score it writes there is blocked like any playback's.
          abort_sent_ = true;
          result_.aborted = true;
          PPCContext local = ctx;
          local.r3.u64 = 1;
          sub_820335B0(local, base);
          REXLOG_INFO("Viewer: playback aborted after {} reads, flow state now {}", reads_, GetU32(base, kFlowState));
        }
        if (ViewerRoundEnded()) {
          phase_ = Phase::kLeaving;
          reads_ = 0;
        }
        return;
      case Phase::kLeaving:
        // TBD by measurement: what the end-of-round screens need to get back to the menu.
        if (flow == 0 && reads_ > 5) {
          phase_ = Phase::kSettling;
          reads_ = 0;
          have_result_ = true;
          REXLOG_INFO("Viewer: playback over (reached score {}, header score {})", result_.reached_score,
                      result_.header_score);
          Resave();  // before the check's result, which ends the process
          if (VerifyResultPath()) {
            const auto check = LastCheck();
            const bool match = !result_.aborted && result_.reached_score == int64_t(result_.header_score) &&
                               check.diverged_step < 0;
            // An old file (game_build 1) does not say when the draw buffer was full: once it filled up in the playback,
            // a different score proves nothing either way.
            const char* status = result_.aborted                                     ? "aborted"
                                 : match                                             ? "match"
                                 : (!check.from_file && check.buffer_full_live > 0) ? "unverifiable"
                                                                                     : "mismatch";
            const std::string checks =
                check.from_file ? ", \"diverged_step\": " + std::to_string(check.diverged_step)
                                : ", \"buffer_full_live\": " + std::to_string(check.buffer_full_live);
            FinishVerify(status,
                         ", \"mode\": " + std::to_string(replay_.mode) + ", \"steps\": " + std::to_string(replay_.steps()) +
                             ", \"real_ms\": " + std::to_string(replay_.real_ms) +
                             ", \"header_score\": " + std::to_string(result_.header_score) +
                             ", \"reached_score\": " + std::to_string(result_.reached_score) +
                             ", \"game_build\": " + std::to_string(replay_.game_build) + checks +
                             ", \"client_version\": " + JsonText(replay_.client_version));
          }
        }
        return;
      case Phase::kSettling:
        // Writes of the round's end may still be on their way: keep them blocked for a moment.
        if (reads_ < kSettleReads) return;
        EndViewer();
        phase_ = Phase::kIdle;
        REXLOG_INFO("Viewer: the writes are open again");
        return;
      case Phase::kIdle:
        return;
    }
  }

 private:
  // Test only (GW2_REPLAY_RESAVE=<file>): the playback just over is written as a replay of this engine revision, with
  // the buffer answers it saw live, its checksums and the score it reached. That file has to play the same every time.
  void Resave() {
    const char* path = std::getenv("GW2_REPLAY_RESAVE");
    if (!path || !*path || result_.aborted || result_.reached_score < 0) return;
    replay_file::Replay r = replay_;
    r.game_build = kEngineRevision;
    r.score = static_cast<uint32_t>(result_.reached_score);
    const uint64_t played = LastLists(&r.buffer_full, &r.checksums);
    if (played == 0 || played > replay_file::kMaxSteps) return;
    // The steps the round ran: fewer than the file, or more, answered with a neutral pad (see PlayRow).
    r.pads[0].resize(played);
    std::vector<uint8_t> bytes;
    std::string why;
    if (!replay_file::Encode(r, &bytes, &why)) {
      REXLOG_ERROR("Viewtest: resave failed: {}", why);
      return;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    REXLOG_INFO("Viewtest: resaved as {} ({} buffer answers, {} checksums, score {})", path, r.buffer_full.size(),
                r.checksums.size(), r.score);
  }

  enum class Phase { kIdle, kQueued, kRound, kLeaving, kSettling };
  static constexpr uint32_t kFlowState = 0x821993F0;
  static constexpr uint32_t kActivePad = 0x821993DC;
  static constexpr uint32_t kModeVariable = 0x8219D254;
  static constexpr uint32_t kCalmReads = 30;
  static constexpr uint32_t kSettleReads = 120;

  std::mutex mutex_;
  Phase phase_ = Phase::kIdle;
  replay_file::Replay replay_;
  ViewerResult result_;
  bool have_result_ = false;
  uint64_t reads_ = 0;
  uint32_t calm_ = 0;
  uint32_t last_flow_ = 0;
  bool mode_checked_ = false;
  bool abort_sent_ = false;
  uint64_t test_abort_reads_ = [] {
    const char* text = std::getenv("GW2_REPLAY_VIEWTEST_ABORT");
    return text && *text ? std::strtoull(text, nullptr, 0) : 0ull;
  }();
};

Viewer& TheViewer() {
  static Viewer viewer;
  return viewer;
}

}  // namespace

void PlayTestFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  std::string why;
  const auto result = TheViewer().Request(bytes, &why);
  if (result != ViewStart::kOk) {
    REXLOG_ERROR("Viewtest: {} refused: {}", path, why);
    if (VerifyResultPath()) FinishVerify("refused", ", \"reason\": " + JsonText(why));
  }
}

void PollViewer(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) { TheViewer().Poll(ctx, base, user, state); }
ViewStart StartPlayback(std::span<const uint8_t> file, std::string* why) { return TheViewer().Request(file, why); }
bool ViewerBusy() { return TheViewer().Busy(); }
bool TakeViewerResult(ViewerResult* out) { return TheViewer().TakeResult(out); }
void OnPlaybackScore(uint32_t view, int64_t score) { TheViewer().OnScore(view, score); }

}  // namespace gw2::replay
