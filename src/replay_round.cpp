// Records one round, or plays it from a file: from the game's round setup (sub_82033148) to its XSessionEnd.
//
//   GW2_REPLAY_ROUND_RECORD=<file>  records user 0's pad state for every step from the round setup to XSessionEnd,
//                                   and the watched guest memory next to it.
//   GW2_REPLAY_ROUND_PLAY=<file>    answers those reads from the file instead of the pad and writes
//                                   <file>.trace-<unix time>.csv in the same format.
//   Lines "#voice <step>" in the file: in that step the Sequence mode's announcement was over.
//   GW2_REPLAY_TRACE=<addr:len>[,...]   guest memory to log per read (hex address; over 128 bytes: an FNV-1a hash).
//   GW2_REPLAY_JITTER=1              test only (with PLAY): the live pads are scrambled before the replay replaces them.
//   GW2_REPLAY_SYNTH=<1|2|3>          test only (with RECORD): invented pad input. 1: from the step number. 2: from the
//                                   real time like a player's, with two presses of Start (pause and resume). 3: like 2 but the pad is
//                                   unplugged (read result 1167) for steps 600-699, then Start to resume.
//
//   The file has one row per simulation step (not per pad read), so it does not depend on the drawn frame rate; the
//   round runs fixed steps of the game's own length.
//   GW2_REPLAY_SEED=<number>        the seed the random number generator gets at the round setup (default 12345 here).
//   GW2_REPLAY_ROUND_SKIP=<n>       let the first n rounds of the run pass untouched (default 0), so a later round can
//                                   be recorded; the replay of it can then start in a fresh run with skip 0.
//   GW2_REPLAY_PERTURB_RAND=<n>     test only: the C runtime rand() always returns n during the round.
//
//   GW2_REPLAY_EXIT=<end|n>         test only: end the process when the handled round ends, or after its first n reads.
//
// The game has a second random generator besides the Mersenne Twister: the C runtime rand() (sub_8212FBB8), which the
// spawn director in sub_8203ECC0 uses to pick one of four spawn points for enemy type 6. Its state lives in the
// thread data and is not reset between rounds. During a handled round rand() is answered from our own generator
// (the same linear congruential formula) that starts from the seed, so every round draws the same numbers.
//
// Only one round of a run is handled. The file format is the one tools/replay-compare.py reads.
#include "replay_round.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <span>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>

#include "frame_limiter.h"
#include "guest_memory.h"
#include "leaderboard_screen.h"
#include "replay_file.h"
#include "replay_parts.h"

// Ends the process at once. On Windows _Exit still runs the cleanup of the DLLs after it has ended all other threads,
// and there the graphics driver can wait for one of them forever.
void gw2::replay::EndProcess() {
  rex::log::Flush();
#if defined(_WIN32)
  TerminateProcess(GetCurrentProcess(), 0);
#endif
  std::_Exit(0);
}

namespace {
using gw2::replay::CheckReport, gw2::replay::EndProcess;

constexpr uint32_t kRandomState = 0x821A1E28;  // the Mersenne Twister the game seeds in sub_82037C20
constexpr uint32_t kStateButtons = 4;
constexpr uint32_t kButtonBack = 0x0020;
constexpr uint32_t kNotConnected = 1167;  // ERROR_DEVICE_NOT_CONNECTED
constexpr uint32_t kStateLeftTrigger = 6;
constexpr uint32_t kStateRightTrigger = 7;
constexpr uint32_t kStateThumbLX = 8;
constexpr uint32_t kStateThumbLY = 10;
constexpr uint32_t kStateThumbRX = 12;
constexpr uint32_t kStateThumbRY = 14;

struct Row {
  uint32_t result = 0;
  uint32_t packet = 0;
  uint32_t buttons = 0;
  int lt = 0, rt = 0, lx = 0, ly = 0, rx = 0, ry = 0;
};

struct Window {
  uint32_t address = 0;
  uint32_t length = 0;
};

class RoundRecorder {
 public:
  RoundRecorder() {
    const char* record = std::getenv("GW2_REPLAY_ROUND_RECORD");
    const char* play = std::getenv("GW2_REPLAY_ROUND_PLAY");
    const char* trace = std::getenv("GW2_REPLAY_TRACE");
    const char* seed = std::getenv("GW2_REPLAY_SEED");
    if (seed && *seed) seed_ = static_cast<uint32_t>(std::strtoull(seed, nullptr, 0));
    const char* exit_after = std::getenv("GW2_REPLAY_EXIT");
    if (exit_after && *exit_after) {
      exit_ = true;
      exit_reads_ = std::string(exit_after) == "end" ? 0 : std::strtoull(exit_after, nullptr, 0);
    }
    if (const char* jitter = std::getenv("GW2_REPLAY_JITTER"); jitter && *jitter >= '1') { jitter_ = true; jitter_control_ = *jitter == '2'; }
    if (const char* synth = std::getenv("GW2_REPLAY_SYNTH"); synth && *synth) synth_ = std::atoi(synth);
    if (const char* extra = std::getenv("GW2_REPLAY_EXTRA_PAD"); extra && *extra >= '1') extra_pad_ = *extra - '0';
    const char* skip = std::getenv("GW2_REPLAY_ROUND_SKIP");
    if (skip && *skip) skip_ = static_cast<uint32_t>(std::strtoul(skip, nullptr, 0));
    const char* perturb = std::getenv("GW2_REPLAY_PERTURB_RAND");
    if (perturb && *perturb) {
      perturb_value_ = static_cast<uint32_t>(std::strtoul(perturb, nullptr, 0)) & 0x7FFF;
      perturb_ = true;
    }
    if (trace && *trace) ParseWindows(trace);
    if (record && *record && play && *play) {
      REXLOG_ERROR("Round replay: GW2_REPLAY_ROUND_RECORD and GW2_REPLAY_ROUND_PLAY are both set, using neither.");
      return;
    }
    if (record && *record) {
      path_ = record;
      mode_ = Mode::kRecord;
    } else if (play && *play) {
      path_ = play;
      if (!Load(play)) return;
      mode_ = Mode::kPlay;
    }
  }

  bool enabled() const { return mode_ != Mode::kOff; }

  // The folder the replays of the signed-in account go to; from here on rounds are recorded.
  void ConfigureSave(const std::filesystem::path& dir) {
    std::lock_guard lock(mutex_);
    if (dir.empty()) {  // signed out since the last call: stop recording (a test run is left as it is)
      if (prod_ && mode_ == Mode::kRecord) mode_ = Mode::kOff;
      prod_ = false;
      return;
    }
    save_dir_ = dir;
    prod_ = true;
    if (mode_ == Mode::kOff) mode_ = Mode::kRecord;  // from now on every read before a round is remembered too
    REXLOG_INFO("Replay: rounds are recorded, a new record is saved to {}", dir.string());
  }

  // The game wrote a new best score for a mode: the replay of that round, if it has one, is saved.
  void NewBest(uint32_t view, uint32_t score) {
    std::lock_guard lock(mutex_);
    if (!prod_) return;
    new_best_ = std::make_pair(view, score);
    TrySave();
  }

  // The host's options menu would pause the running round at a step the file does not know.
  bool OptionsMenuAllowed() {
    std::lock_guard lock(mutex_);
    if (!active_ || !base_) return true;
    return gw2::GetU32(base_, kFlowStateAddress) != 2;
  }
  bool Playing() const { return mode_ == Mode::kPlay; }

  // The viewer hands over a replay: the next round setup plays it. Called on the guest thread, not under the lock of
  // anything the guest code could take.
  void BeginViewer(const gw2::replay_file::Replay& r) {
    std::lock_guard lock(mutex_);
    Adopt(r);
    last_ = Row{};
    ended_ = false;
    next_ = 0;
    latched_step_ = UINT64_MAX;
    frame_step_ = 0;
    countdown_step_ = 0;
    started_ = false;
    active_ = false;
    skip_ = 0;
    seen_ = 0;
    path_.clear();
    abort_requested_ = false;
    viewer_ = true;
    viewer_round_ended_ = false;
    mode_ = Mode::kPlay;
  }
  // The viewer round is over and the game is back in its menu: recording (or nothing) goes on, the writes open again.
  void EndViewer() {
    std::lock_guard lock(mutex_);
    viewer_ = false;
    viewer_round_ended_ = false;
    started_ = false;
    mode_ = prod_ ? Mode::kRecord : Mode::kOff;
    block_writes_ = false;
  }
  bool ViewerRoundEnded() const { return viewer_round_ended_.load(std::memory_order_relaxed); }
  bool Viewing() {
    std::lock_guard lock(mutex_);
    return viewer_;
  }
  bool AbortRequested() const { return abort_requested_.load(std::memory_order_relaxed); }
  void RequestAbort() { abort_requested_ = true; }  // test only (GW2_REPLAY_VIEWTEST_ABORT); the pad's Back does the same
  // Once a round is played back, the process writes nothing of the player's: no score, no progress, no upload. The
  // block stays until the process ends (the viewer that starts playbacks clears it when it returns to the menu).
  bool WritesBlocked() const { return block_writes_.load(std::memory_order_relaxed); }

  // The game's rand(): during a handled round it is answered here. Returns false when the original should run.
  bool RoundRand(PPCContext& ctx) {
    if (!own_rand_.load(std::memory_order_relaxed)) return false;
    uint32_t old = rand_state_.load(std::memory_order_relaxed);
    uint32_t next;
    do {
      next = old * 214013u + 2531011u;  // the formula of the C runtime
    } while (!rand_state_.compare_exchange_weak(old, next, std::memory_order_relaxed));
    ctx.r3.u64 = perturb_ ? perturb_value_ : ((next >> 16) & 0x7FFF);
    rand_calls_.fetch_add(1, std::memory_order_relaxed);
    return true;
  }

  // The round setup (sub_82033148) is about to run: the anchor of a round. It runs inside one frame of the main loop,
  // before that frame's simulation step, at every frame rate. XSessionStart comes some frames later, which is a
  // different number of steps at every rate, and the spawn director has drawn from the generator by then.
  void Start(PPCContext& ctx, uint8_t* base, void (*reseed)(PPCContext&, uint8_t*)) {
    std::lock_guard lock(mutex_);
    if (mode_ == Mode::kOff || started_) return;
    if (seen_ < skip_) {
      seen_++;
      REXLOG_INFO("Round replay: round {} passes untouched", seen_);
      return;
    }
    if (mode_ == Mode::kRecord && prod_) {
      const int rate = gw2::RunningFrameRate();
      if (rate == gw2::kFrameRateUnlimited || rate == 30) {
        if (!rate_logged_) REXLOG_INFO("Replay: this frame rate ({}) is not recorded", rate);
        rate_logged_ = true;
        return;
      }
      if (path_.empty()) seed_ = std::random_device{}();
      finished_.reset();
      new_best_.reset();
      mem_rows_.clear();
      voice_rec_.clear();
      tainted_ = false;
      start_utc_ = static_cast<int64_t>(std::time(nullptr));
    }
    started_ = true;
    base_ = base;
    if (mode_ == Mode::kPlay) block_writes_ = true;  // from here on nothing of the player's is written (see WritesBlocked)
    std::string name = path_;
    if (mode_ == Mode::kPlay) name += ".trace-" + std::to_string(static_cast<long long>(std::time(nullptr))) + ".csv";
    if (!path_.empty()) {
      out_ = std::fopen(name.c_str(), "wb");
      if (!out_) {
        REXLOG_ERROR("Round replay: cannot write {}", name);
        mode_ = Mode::kOff;
        started_ = false;
        return;
      }
    }
    PPCContext local = ctx;
    local.r3.u64 = kRandomState;
    local.r4.u64 = seed_;
    reseed(local, base);
    if (out_) Header();
    active_ = true;
    gw2::SetReplayRoundActive(true);
    rand_calls_ = 0;
    rand_state_ = seed_;
    own_rand_ = true;
    buffer_calls_ = 0;
    buffer_full_live_ = 0;
    buffer_full_rec_.clear();
    checksums_rec_.clear();
    diverged_step_ = -1;
    if (perturb_) REXLOG_INFO("Round replay: rand() answers {} for this round (GW2_REPLAY_PERTURB_RAND)", perturb_value_);
    next_ = 0;
    if (mode_ == Mode::kPlay && pad_state_) {
      // The first simulation step follows in this frame and sees the pad read made before the round started (the
      // game keeps it in its pad object): replace it with row 0 of the file.
      const Row first = PlayRow(0);
      if (jitter_) { PPCContext scratch = ctx; Scramble(scratch, base, pad_state_, 0); }
      ApplyToPadObject(base, pad_state_, first);
    }
    round_start_ = std::chrono::steady_clock::now();
    start_ticks_ = gw2::SimulationTicks();
    REXLOG_INFO("Round replay: round setup at simulation tick {}", start_ticks_);
    REXLOG_INFO("Round replay: {} started, random generator reseeded with {}",
                mode_ == Mode::kRecord ? "recording" : "playback", seed_);
  }

  // XSessionEnd: the round is over.
  void End() {
    std::lock_guard lock(mutex_);
    if (!active_) return;
    active_ = false;
    gw2::SetReplayRoundActive(false);
    if (own_rand_.exchange(false)) {
      REXLOG_INFO("Round replay: the C runtime rand() was called {} times in this round", rand_calls_.load());
    }
    if (out_) {
      std::fclose(out_);
      out_ = nullptr;
    }
    REXLOG_INFO("Round replay: round ended after {} simulation steps", next_);
    if (mode_ == Mode::kPlay && play_has_checks_) {
      REXLOG_INFO("Round replay: draw buffer full {} times by the file ({} checks)", buffer_full_play_.size(), buffer_calls_);
    } else if (mode_ == Mode::kPlay) {
      REXLOG_INFO("Round replay: draw buffer full {} times live ({} checks); the file does not say", buffer_full_live_,
                  buffer_calls_);
    } else {
      REXLOG_INFO("Round replay: draw buffer full {} times ({} checks)", buffer_full_rec_.size(), buffer_calls_);
    }
    if (viewer_) {
      viewer_round_ended_ = true;  // the viewer takes it from here (mode stays "play" until EndViewer)
      return;
    }
    if (prod_ && mode_ == Mode::kRecord) {
      FinishRound();
      if (path_.empty()) started_ = false;  // the next round is recorded too
    }
    if (!(prod_ && path_.empty())) mode_ = Mode::kOff;  // a test run handles one round
    if (exit_) QuitForTest("the round ended");
  }

  // One row per simulation step. Reads happen once per drawn frame, before the step; the step sees the last read.
  // Record: that read is remembered (also before the round starts, because the first step can follow a read made
  // before the round setup). Play: every read of the round is answered with the row of the next step.
  void Input(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
    std::lock_guard lock(mutex_);
    if (!state) return;
    if (mode_ == Mode::kPlay) {
      // Playback owns the pads: whatever the player does is dropped, except the abort buttons (Back and B), which is only
      // noted here for whoever runs the playback to act on.
      if (ctx.r3.u32 == 0 && (gw2::GetU16(base, state + kStateButtons) & (kButtonBack | 0x2000)) && !abort_requested_.exchange(true)) {
        REXLOG_INFO("Round replay: abort requested (Back or B pressed on pad {})", user);
      }
      if (jitter_ && active_) Scramble(ctx, base, state, user);
      if (active_ && user != 0) {
        Apply(ctx, base, state, Row{kNotConnected});  // pads 2-4 do not exist during a replayed round
        return;
      }
    }
    if (user != 0) {
      if (extra_pad_ && user == 1 && mode_ == Mode::kRecord) {
        if (extra_pad_ == 1) Apply(ctx, base, state, Row{});  // test: an idle second pad
        else Scramble(ctx, base, state, user);                // test: a second pad that presses everything
      }
      return;
    }
    pad_state_ = state;
    if (mode_ == Mode::kRecord) {
      if (!active_) {
        pending_ = Capture(ctx, base, state);
        return;
      }
      // One sample per simulation step: every read until that step runs gets the same answer, so the game's per-frame
      // logic (button edges, pause) sees in the recording exactly what it will see in the playback.
      if (latched_step_ != next_) {
        latched_step_ = next_;
        pending_ = synth_ == 1 ? SynthRow(next_) : synth_ >= 2 ? LiveSynthRow() : Capture(ctx, base, state);
      }
      Apply(ctx, base, state, pending_);
      return;
    }
    if (!active_ || mode_ != Mode::kPlay) return;
    if (jitter_control_) return;
    Apply(ctx, base, state, PlayRow(next_));
  }

  // XSessionStart, for the log only: how many steps after the anchor it came.
  void SessionStarted() {
    std::lock_guard lock(mutex_);
    if (active_) REXLOG_INFO("Round replay: XSessionStart after {} simulation steps of the round", next_);
  }

  // The running round's own per-frame function counts the end-of-round countdown down by one time step per drawn
  // frame. Returns whether this frame may count: only the first one after a simulation step.
  bool CountdownMayRun() {
    std::lock_guard lock(mutex_);
    if (!active_) return true;
    if (next_ == countdown_step_) return false;
    countdown_step_ = next_;
    return true;
  }

  // The flow state machine's per-frame function counts two button locks (0x821993E0, 0x821993E4) down by one per drawn
  // frame. Returns whether this frame may count them: during a round only the first one after a simulation step.
  bool FrameMayCount() {
    std::lock_guard lock(mutex_);
    if (!active_) return true;
    if (next_ == frame_step_) return false;
    frame_step_ = next_;
    return true;
  }

  // The progress of the announcement the Sequence mode waits for; the game goes on once it is over one half. The
  // recording notes the step in which that happened, the playback answers from that note instead of the audio engine.
  double VoiceProgress(double live) {
    std::lock_guard lock(mutex_);
    if (!active_ || !next_) return live;
    const uint64_t step = next_ - 1;
    if (mode_ == Mode::kPlay) return voice_steps_.count(step) ? 1.0 : 0.0;
    if (live > 0.5) {
      if (out_) std::fprintf(out_, "#voice %llu\n", static_cast<unsigned long long>(step));
      voice_rec_.insert(step);
    }
    return live;
  }

  // The effect spawners (sub_82030C58, sub_820310C8, sub_820314C8) ask sub_82062FC8 whether the draw buffer is full and
  // then add no particles and draw no random numbers. The render thread empties that buffer, so the answer depends on
  // its timing: the recording notes every "full" by the number of the check, the playback answers from that note.
  // Adding to a full buffer is safe (sub_82063100 drops the entry), so a "not full" from the file can never overflow it.
  // Returns 0 or 1 when the file answers, -1 when the game's own check is to run (and BufferChecked to follow).
  int BufferFullFromFile() {
    std::lock_guard lock(mutex_);
    if (!active_ || mode_ != Mode::kPlay || !play_has_checks_) return -1;
    const bool full = std::binary_search(buffer_full_play_.begin(), buffer_full_play_.end(), buffer_calls_);
    ++buffer_calls_;
    return full ? 1 : 0;
  }
  void BufferChecked(bool full) {
    std::lock_guard lock(mutex_);
    if (!active_) return;
    if (full) buffer_full_rec_.push_back(buffer_calls_);  // a playback keeps them too (GW2_REPLAY_RESAVE)
    if (full && mode_ == Mode::kPlay) ++buffer_full_live_;
    ++buffer_calls_;
  }

  // What the check of the last played round found (read by the viewer once the round is over).
  CheckReport LastCheck() {
    std::lock_guard lock(mutex_);
    return CheckReport{play_has_checks_, diverged_step_, buffer_full_live_};
  }
  // Test only (GW2_REPLAY_RESAVE): the buffer answers and checksums the last round produced.
  uint64_t LastLists(std::vector<uint32_t>* buffer_full, std::vector<uint32_t>* checksums) {
    std::lock_guard lock(mutex_);
    *buffer_full = buffer_full_rec_;
    *checksums = checksums_rec_;
    return next_;  // the steps the round ran
  }

  // The checksum of the game state: the Mersenne Twister the whole simulation draws from (FNV-1a over its 2500 bytes).
  // A playback that goes another way draws other numbers within a few steps.
  static uint32_t StateChecksum(const uint8_t* base) {
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < kRandomStateSize; ++i) hash = (hash ^ base[kRandomState + i]) * 16777619u;
    return hash;
  }

  // The simulation is about to run one step.
  void Tick(uint8_t* base) {
    std::lock_guard lock(mutex_);
    if (!active_) return;
    if (next_ % gw2::replay_file::kChecksumSteps == 0) {
      const uint32_t sum = StateChecksum(base);
      checksums_rec_.push_back(sum);
      const uint64_t at = next_ / gw2::replay_file::kChecksumSteps;
      if (mode_ == Mode::kPlay && play_has_checks_ && diverged_step_ < 0 && at < checksums_play_.size() &&
          checksums_play_[at] != sum) {
        diverged_step_ = static_cast<int64_t>(next_);
        REXLOG_WARN("Round replay: the game state differs from the recording at step {} (checksum {:08X}, file {:08X})",
                    next_, sum, checksums_play_[at]);
      }
    }
    const Row row = mode_ == Mode::kPlay ? PlayRow(next_) : pending_;
    if (next_ < 8) {
      REXLOG_INFO("Round replay: simulation step {} of the round (total ticks {}, players {})", next_,
                  gw2::SimulationTicks() - start_ticks_, gw2::GetU32(base, 0x8219D064));
    }
    if (out_) Write(base, row);
    if (prod_ && mode_ == Mode::kRecord && !tainted_ && gw2::GetU32(base, 0x8219D064) > 1) {
      tainted_ = true;  // several players: the extra pads are not recorded, so the round is not replayable
      REXLOG_INFO("Replay: {} players in this round, it gets no replay", gw2::GetU32(base, 0x8219D064));
    }
    if (prod_ && mode_ == Mode::kRecord && !tainted_) {
      if (mem_rows_.size() >= gw2::replay_file::kMaxSteps) {
        tainted_ = true;  // longer than the format allows
      } else {
        mem_rows_.push_back(ToPadRow(row));
      }
    }
    next_++;
    if (exit_ && exit_reads_ && next_ >= exit_reads_) {
      if (out_) std::fclose(out_);
      out_ = nullptr;
      QuitForTest("GW2_REPLAY_EXIT steps reached");
    }
  }

 private:
  enum class Mode { kOff, kRecord, kPlay };

  static constexpr uint32_t kFlowStateAddress = 0x821993F0;

  static gw2::replay_file::PadRow ToPadRow(const Row& row) {
    gw2::replay_file::PadRow out;
    out.result = row.result;
    if (row.result == 0) {
      out.buttons = static_cast<uint16_t>(row.buttons);
      out.lt = static_cast<uint8_t>(row.lt);
      out.rt = static_cast<uint8_t>(row.rt);
      out.lx = static_cast<int16_t>(row.lx);
      out.ly = static_cast<int16_t>(row.ly);
      out.rx = static_cast<int16_t>(row.rx);
      out.ry = static_cast<int16_t>(row.ry);
    }
    return out;
  }

  // The round just ended (XSessionEnd): keep it as a replay candidate until the game reports its score.
  void FinishRound() {
    if (tainted_ || mem_rows_.empty() || !base_) {
      REXLOG_INFO("Replay: this round is not kept{}", tainted_ ? " (not replayable)" : "");
      finished_.reset();
      return;
    }
    gw2::replay_file::Replay r;
    r.game_build = gw2::replay::kEngineRevision;
    r.mode = static_cast<uint8_t>(gw2::GetU32(base_, kModeAddress));
    r.seed = seed_;
    r.start_utc = start_utc_;
    r.end_utc = static_cast<int64_t>(std::time(nullptr));
    const auto real = std::chrono::steady_clock::now() - round_start_;
    r.real_ms = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(real).count());
    {
      const time_t start = static_cast<time_t>(start_utc_);
      std::tm local{};
#if defined(_WIN32)
      localtime_s(&local, &start);
      long zone = 0, dst_bias = 0;
      _get_timezone(&zone);  // seconds west of UTC
      _get_dstbias(&dst_bias);
      r.utc_offset_minutes = static_cast<int16_t>((-zone - (local.tm_isdst > 0 ? dst_bias : 0)) / 60);
#else
      localtime_r(&start, &local);
      r.utc_offset_minutes = static_cast<int16_t>(local.tm_gmtoff / 60);
#endif
    }
#ifdef GW2_PORT_VERSION
    r.client_version = GW2_PORT_VERSION;
#else
    r.client_version = "dev";
#endif
    if (r.real_ms > 2ull * mem_rows_.size() * 1000 / 60) r.flags |= gw2::replay_file::kFlagSlow;
    r.pads.push_back(mem_rows_);
    r.voice_steps.assign(voice_rec_.begin(), voice_rec_.end());
    r.buffer_full = buffer_full_rec_;
    r.checksums = checksums_rec_;
    if (r.checksums.size() != gw2::replay_file::Replay::ChecksumCount(r.steps())) {
      REXLOG_WARN("Replay: {} checksums for {} steps, the round is not kept", r.checksums.size(), r.steps());
      finished_.reset();
      return;
    }
    finished_ = std::move(r);
    TrySave();
  }

  // A finished round and a new best for its mode are both known: write the file (the old replay of the mode goes).
  void TrySave() {
    if (!finished_ || !new_best_ || finished_->mode != new_best_->first) return;
    finished_->score = new_best_->second;
    std::vector<uint8_t> bytes;
    std::string why;
    if (!gw2::replay_file::Encode(*finished_, &bytes, &why)) {
      REXLOG_WARN("Replay: the round of mode {} was not saved: {}", finished_->mode, why);
    } else {
      std::error_code ec;
      std::filesystem::create_directories(save_dir_, ec);
      const auto target = save_dir_ / (std::to_string(finished_->mode) + ".gw2r");
      const auto temp = save_dir_ / (std::to_string(finished_->mode) + ".gw2r.tmp");
      bool ok = false;
      {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        ok = out.good();
      }
      if (ok) {
        std::filesystem::rename(temp, target, ec);
        ok = !ec;
      }
      if (ok) {
        REXLOG_INFO("Replay: saved {} ({} steps, {} bytes, score {})", target.string(), finished_->steps(), bytes.size(),
                    finished_->score);
      } else {
        REXLOG_WARN("Replay: could not write {}", target.string());
        std::filesystem::remove(temp, ec);
      }
    }
    finished_.reset();
    new_best_.reset();
  }

  static constexpr uint32_t kModeAddress = 0x8219D254;

  static Row Capture(PPCContext& ctx, uint8_t* base, uint32_t state) {
    Row row;
    row.result = ctx.r3.u32;
    if (row.result == 0) {
      row.packet = gw2::GetU32(base, state);
      row.buttons = gw2::GetU16(base, state + kStateButtons);
      row.lt = base[state + kStateLeftTrigger];
      row.rt = base[state + kStateRightTrigger];
      row.lx = static_cast<int16_t>(gw2::GetU16(base, state + kStateThumbLX));
      row.ly = static_cast<int16_t>(gw2::GetU16(base, state + kStateThumbLY));
      row.rx = static_cast<int16_t>(gw2::GetU16(base, state + kStateThumbRX));
      row.ry = static_cast<int16_t>(gw2::GetU16(base, state + kStateThumbRY));
    }
    return row;
  }

  static void Apply(PPCContext& ctx, uint8_t* base, uint32_t state, const Row& row) {
    if (row.result == 0) {
      gw2::PutU32(base, state, row.packet);
      gw2::PutU16(base, state + kStateButtons, static_cast<uint16_t>(row.buttons));
      base[state + kStateLeftTrigger] = static_cast<uint8_t>(row.lt);
      base[state + kStateRightTrigger] = static_cast<uint8_t>(row.rt);
      gw2::PutU16(base, state + kStateThumbLX, static_cast<uint16_t>(row.lx));
      gw2::PutU16(base, state + kStateThumbLY, static_cast<uint16_t>(row.ly));
      gw2::PutU16(base, state + kStateThumbRX, static_cast<uint16_t>(row.rx));
      gw2::PutU16(base, state + kStateThumbRY, static_cast<uint16_t>(row.ry));
    }
    ctx.r3.u64 = row.result;
  }

  // Test only (GW2_REPLAY_JITTER=1, playback): a player who wiggles every stick and button, never Back.
  void Scramble(PPCContext& ctx, uint8_t* base, uint32_t state, uint32_t user) {
    ctx.r3.u64 = 0;
    jitter_state_ = jitter_state_ * 1664525u + 1013904223u + user;
    const uint32_t r = jitter_state_;
    gw2::PutU32(base, state, r);
    gw2::PutU16(base, state + kStateButtons, static_cast<uint16_t>((r >> 3) & 0xF3DF));
    base[state + kStateLeftTrigger] = static_cast<uint8_t>(r >> 5);
    base[state + kStateRightTrigger] = static_cast<uint8_t>(r >> 9);
    gw2::PutU16(base, state + kStateThumbLX, static_cast<uint16_t>(r >> 1));
    gw2::PutU16(base, state + kStateThumbLY, static_cast<uint16_t>(r >> 7));
    gw2::PutU16(base, state + kStateThumbRX, static_cast<uint16_t>(r >> 11));
    gw2::PutU16(base, state + kStateThumbRY, static_cast<uint16_t>(r >> 13));
    base[state - 4] = 1;
  }

  // Writes a row into the game's pad object (state at +8, "connected" byte at +4) outside of a read.
  static void ApplyToPadObject(uint8_t* base, uint32_t state, const Row& row) {
    PPCContext unused{};
    unused.r3.u64 = row.result;
    base[state - 4] = row.result == 0 ? 1 : 0;
    Apply(unused, base, state, row);
    if (row.result != 0) std::memset(base + state, 0, 16);
  }

  // Test only (GW2_REPLAY_SYNTH=1 with RECORD): invented pad input from the step number, so a test needs no player.
  static Row SynthRow(uint64_t k) {
    Row row;
    row.packet = static_cast<uint32_t>(k + 1);
    row.buttons = ((k / 200) % 4 == 1 ? 0x0200 : 0) | ((k / 500) % 3 == 2 ? 0x0100 : 0);
    row.lt = k % 700 >= 690 ? 255 : 0;  // a short pull now and then (bomb)
    row.rt = k % 1100 >= 1090 ? 255 : 0;
    row.lx = static_cast<int>(20000.0 * std::sin(k * 0.05));
    row.ly = static_cast<int>(20000.0 * std::cos(k * 0.037));
    row.rx = static_cast<int>(25000.0 * std::sin(k * 0.11));
    row.ry = static_cast<int>(25000.0 * std::cos(k * 0.13));
    return row;
  }

  // Test only (GW2_REPLAY_SYNTH=2): input that follows the real time and changes between any two frames.
  Row LiveSynthRow() {
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - round_start_).count();
    const uint64_t k = static_cast<uint64_t>(seconds * 60.0);
    Row row = SynthRow(k);
    row.packet = ++live_packet_;
    if (synth_ == 3) {  // pad unplugged for steps 600-699, then Start to resume
      if (k >= 600 && k < 700) row.result = 1167;  // ERROR_DEVICE_NOT_CONNECTED
      if (k >= 900 && k < 910) row.buttons |= 0x0010;
    } else if ((k >= 600 && k < 610) || (k >= 900 && k < 910)) {
      row.buttons |= 0x0010;  // Start
    }
    return row;
  }

  Row PlayRow(uint64_t k) {
    if (k < rows_.size()) {
      last_ = rows_[k];
      return last_;
    }
    Row row = last_;
    row.buttons = 0;
    row.lt = row.rt = row.lx = row.ly = row.rx = row.ry = 0;
    row.result = 0;
    if (!ended_) {
      ended_ = true;
      REXLOG_INFO("Round replay: the recording ended after {} steps, answering with a neutral pad.", rows_.size());
    }
    return row;
  }

  // Test only (GW2_REPLAY_EXIT): a hard exit like closing the window, after the trace file is closed.
  [[noreturn]] void QuitForTest(const char* why) {
    REXLOG_INFO("Round replay: exiting after {} reads ({})", next_, why);
    EndProcess();
  }

  void ParseWindows(const std::string& text) {
    std::stringstream list(text);
    std::string item;
    while (std::getline(list, item, ',')) {
      const auto colon = item.find(':');
      if (colon == std::string::npos) continue;
      Window w;
      w.address = static_cast<uint32_t>(std::strtoul(item.substr(0, colon).c_str(), nullptr, 16));
      w.length = static_cast<uint32_t>(std::strtoul(item.substr(colon + 1).c_str(), nullptr, 10));
      if (w.address && w.length && w.length <= (1u << 20)) windows_.push_back(w);
    }
  }

  void Header() {
    std::fprintf(out_, "# gw2-replay-diag v1\n# n,result,packet,buttons,lt,rt,lx,ly,rx,ry,tick");
    for (const Window& w : windows_) std::fprintf(out_, ",%08X:%u", w.address, w.length);
    std::fprintf(out_, "\n");
    std::fflush(out_);
  }

  // The rows, the voice steps and the seed of a replay become what the playback answers from.
  void Adopt(const gw2::replay_file::Replay& r) {
    rows_.clear();
    voice_steps_.clear();
    seed_ = r.seed;
    uint32_t packet = 0;
    for (const gw2::replay_file::PadRow& p : r.pads[0]) {
      Row row;
      row.result = p.result;
      row.packet = ++packet;  // the file has no packet counter
      row.buttons = p.buttons;
      row.lt = p.lt; row.rt = p.rt; row.lx = p.lx; row.ly = p.ly; row.rx = p.rx; row.ry = p.ry;
      rows_.push_back(row);
    }
    voice_steps_.insert(r.voice_steps.begin(), r.voice_steps.end());
    play_has_checks_ = r.game_build >= gw2::replay_file::kFirstBuildWithChecks;
    buffer_full_play_ = r.buffer_full;
    checksums_play_ = r.checksums;
  }

  bool LoadFile(const char* path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    gw2::replay_file::Replay r;
    std::string why;
    if (!gw2::replay_file::Decode(bytes, &r, &why)) {
      REXLOG_ERROR("Round replay: {} is not a usable replay: {}", path, why);
      return false;
    }
    Adopt(r);
    REXLOG_INFO("Round replay: {} steps read from {} (mode {}, build {}, client {}, score {}, seed {})", rows_.size(), path,
                r.mode, r.game_build, r.client_version, r.score, r.seed);
    return true;
  }

  bool Load(const char* path) {
    const std::string name(path);
    if (name.size() > 5 && name.compare(name.size() - 5, 5, ".gw2r") == 0) return LoadFile(path);
    play_has_checks_ = false;  // the diagnostic CSV has no buffer answers: the playback checks the buffer live
    buffer_full_play_.clear();
    checksums_play_.clear();
    std::ifstream in(path);
    if (!in) {
      REXLOG_ERROR("Round replay: cannot read {}", path);
      return false;
    }
    std::string line;
    while (std::getline(in, line)) {
      if (unsigned long long step = 0; std::sscanf(line.c_str(), "#voice %llu", &step) == 1) voice_steps_.insert(step);
      if (line.empty() || line[0] == '#') continue;
      unsigned long long n = 0, tick = 0;
      unsigned result = 0, packet = 0, buttons = 0;
      int lt = 0, rt = 0, lx = 0, ly = 0, rx = 0, ry = 0;
      if (std::sscanf(line.c_str(), "%llu,%u,%u,%u,%d,%d,%d,%d,%d,%d,%llu", &n, &result, &packet, &buttons, &lt, &rt, &lx,
                      &ly, &rx, &ry, &tick) < 10) {
        REXLOG_ERROR("Round replay: unreadable row {} in {}", rows_.size() + 1, path);
        return false;
      }
      Row row;
      row.result = result; row.packet = packet; row.buttons = buttons;
      row.lt = lt; row.rt = rt; row.lx = lx; row.ly = ly; row.rx = rx; row.ry = ry;
      rows_.push_back(row);
    }
    if (rows_.empty()) {
      REXLOG_ERROR("Round replay: {} has no rows", path);
      return false;
    }
    REXLOG_INFO("Round replay: {} rows read from {}", rows_.size(), path);
    return true;
  }

  void Write(const uint8_t* base, const Row& row) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    const unsigned long long tick = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    std::fprintf(out_, "%llu,%u,%u,%u,%d,%d,%d,%d,%d,%d,%llu", static_cast<unsigned long long>(next_), row.result,
                 row.packet, row.buttons, row.lt, row.rt, row.lx, row.ly, row.rx, row.ry, tick);
    for (const Window& w : windows_) {
      std::fputc(',', out_);
      if (w.length <= 128) {
        for (uint32_t i = 0; i < w.length; i++) std::fprintf(out_, "%02X", base[w.address + i]);
      } else {
        uint64_t hash = 1469598103934665603ull;
        for (uint32_t i = 0; i < w.length; i++) hash = (hash ^ base[w.address + i]) * 1099511628211ull;
        std::fprintf(out_, "h:%016llX", static_cast<unsigned long long>(hash));
      }
    }
    std::fputc('\n', out_);
    if (next_ % 30 == 0) std::fflush(out_);
  }

  static constexpr uint32_t kRandomStateSize = 2500;  // 624 words and the index (sub_82030010)

  Mode mode_ = Mode::kOff;
  std::mutex mutex_;
  // The draw buffer checks and checksums (see BufferFullFromFile, StateChecksum).
  bool play_has_checks_ = false;
  std::vector<uint32_t> buffer_full_play_, checksums_play_;
  std::vector<uint32_t> buffer_full_rec_, checksums_rec_;
  uint32_t buffer_calls_ = 0;
  uint32_t buffer_full_live_ = 0;
  int64_t diverged_step_ = -1;
  std::FILE* out_ = nullptr;
  std::string path_;
  std::vector<Window> windows_;
  std::vector<Row> rows_;
  std::set<uint64_t> voice_steps_;
  Row last_;
  Row pending_;
  int synth_ = 0;
  uint64_t latched_step_ = UINT64_MAX;
  uint64_t frame_step_ = 0;
  uint32_t live_packet_ = 0;
  std::chrono::steady_clock::time_point round_start_;
  uint32_t seed_ = 12345;
  uint32_t skip_ = 0;
  uint32_t seen_ = 0;
  uint64_t next_ = 0;
  uint64_t countdown_step_ = 0;
  uint64_t start_ticks_ = 0;
  bool exit_ = false;
  uint64_t exit_reads_ = 0;
  bool started_ = false;
  bool active_ = false;
  bool jitter_ = false;
  bool jitter_control_ = false;  // GW2_REPLAY_JITTER=2: negative control, the replay does not replace the pad
  uint32_t jitter_state_ = 1;
  // The saved replay of a new record (with a signed-in account, see ConfigureSave): the round is kept
  // in memory and written when the game reports a new best for its mode.
  bool prod_ = false;
  std::atomic<bool> block_writes_{false};
  int extra_pad_ = 0;  // test only (GW2_REPLAY_EXTRA_PAD): 1 = pad 2 connected and idle, 2 = connected, presses everything
  bool tainted_ = false;  // the round cannot be replayed (a second pad, ...): no file
  bool rate_logged_ = false;
  const uint8_t* base_ = nullptr;
  std::filesystem::path save_dir_;
  std::vector<gw2::replay_file::PadRow> mem_rows_;
  std::set<uint64_t> voice_rec_;
  int64_t start_utc_ = 0;
  std::optional<gw2::replay_file::Replay> finished_;
  std::optional<std::pair<uint32_t, uint32_t>> new_best_;  // view, score
  uint32_t pad_state_ = 0;  // the game's pad object state buffer of user 0 (last read)
  std::atomic<bool> abort_requested_{false};
  bool viewer_ = false;  // a replay started from the menu is the round (see Viewer)
  std::atomic<bool> viewer_round_ended_{false};
  bool ended_ = false;
  bool perturb_ = false;
  uint32_t perturb_value_ = 0;
  std::atomic<bool> own_rand_{false};
  std::atomic<uint32_t> rand_state_{1};
  std::atomic<uint64_t> rand_calls_{0};
};

}  // namespace

namespace {
RoundRecorder& Round() {
  static RoundRecorder round;
  return round;
}

}  // namespace

REX_EXTERN(sub_82030010);
REX_EXTERN(__imp__sub_820E87B0);
REX_EXTERN(__imp__sub_820E8848);
REX_EXTERN(__imp__sub_8212FBB8);

namespace {
void Reseed(PPCContext& ctx, uint8_t* base) { sub_82030010(ctx, base); }
}  // namespace

// The round setup of the flow state machine (state 1): sets up the mode and the spawn director, then state 2.
REX_EXTERN(__imp__sub_82033148);
REX_HOOK_RAW(sub_82033148) {
  Round().Start(ctx, base, &Reseed);
  __imp__sub_82033148(ctx, base);
}

// XSessionStart(session, ...)
REX_HOOK_RAW(sub_820E87B0) {
  __imp__sub_820E87B0(ctx, base);
  Round().SessionStarted();
}

// The flow state machine, once per frame. See FrameMayCount.
REX_EXTERN(__imp__sub_82033E18);
REX_HOOK_RAW(sub_82033E18) {
  if (Round().FrameMayCount()) {
    __imp__sub_82033E18(ctx, base);
    return;
  }
  constexpr uint32_t kLocks[] = {0x821993E0, 0x821993E4};
  int32_t before[2];
  for (int i = 0; i < 2; i++) before[i] = static_cast<int32_t>(gw2::GetU32(base, kLocks[i]));
  __imp__sub_82033E18(ctx, base);
  // A frame without a step leaves both locks as they were: counting them is undone, and so is setting them. The
  // first frame after a step already did both for this step; at 60 Hz there is no second frame that could arm a
  // lock one step early (the locks are exclusive: one armed while the other has run out).
  for (int i = 0; i < 2; i++) gw2::PutU32(base, kLocks[i], static_cast<uint32_t>(before[i]));
}

// The per-frame function of a running round (state 2). Its only use of the time step (0x8219D280) is the countdown
// that ends the round; frames without a new simulation step get a step of zero.
REX_EXTERN(__imp__sub_820336D8);
REX_HOOK_RAW(sub_820336D8) {
  constexpr uint32_t kTimeStep = 0x8219D280;
  if (Round().CountdownMayRun()) {
    __imp__sub_820336D8(ctx, base);
    return;
  }
  const uint32_t step = gw2::GetU32(base, kTimeStep);
  gw2::PutU32(base, kTimeStep, 0);
  __imp__sub_820336D8(ctx, base);
  gw2::PutU32(base, kTimeStep, step);
}

// XSessionEnd(session, ...): the round is over.
REX_HOOK_RAW(sub_820E8848) {
  __imp__sub_820E8848(ctx, base);
  Round().End();
}

// The effect spawners' "draw buffer full" check: recorded, and answered from the file in a playback. See
// BufferFullFromFile.
REX_EXTERN(__imp__sub_82062FC8);
REX_HOOK_RAW(sub_82062FC8) {
  if (const int answer = Round().BufferFullFromFile(); answer >= 0) {
    ctx.r3.u64 = static_cast<uint64_t>(answer);
    return;
  }
  __imp__sub_82062FC8(ctx, base);
  Round().BufferChecked((ctx.r3.u32 & 0xFF) != 0);
}

// rand() of the C runtime: answered from the round's own generator while a round is handled.
REX_HOOK_RAW(sub_8212FBB8) {
  if (Round().RoundRand(ctx)) return;
  __imp__sub_8212FBB8(ctx, base);
}

// The Sequence mode (sub_8203A4F0) waits for its voice announcement: this asks the audio engine, whose thread runs
// on real time. See VoiceProgress.
REX_EXTERN(__imp__sub_82078520);
REX_HOOK_RAW(sub_82078520) {
  __imp__sub_82078520(ctx, base);
  if (Round().enabled()) ctx.f1.f64 = Round().VoiceProgress(ctx.f1.f64);
}

// A watched replay ends without the Game Over screen. sub_820338D8 ends every round: it reports the score and then
// picks the next screen by the end reason at 0x821993D8 (2 = Game Over, 0 = back to the menu). Its last call before
// that choice is sub_8207E1D0, so the reason is changed there, after the score has been seen.
thread_local bool g_ending_viewed_round = false;

REX_EXTERN(__imp__sub_820338D8);
REX_HOOK_RAW(sub_820338D8) {
  g_ending_viewed_round = Round().Viewing();
  __imp__sub_820338D8(ctx, base);
  g_ending_viewed_round = false;
}

REX_EXTERN(__imp__sub_8207E1D0);
REX_HOOK_RAW(sub_8207E1D0) {
  __imp__sub_8207E1D0(ctx, base);
  if (g_ending_viewed_round) {
    REXLOG_INFO("Viewer: round over (end reason {}), going to the menu without the Game Over screen",
                gw2::GetU32(base, 0x821993D8));
    gw2::PutU32(base, 0x821993D8, 0);
  }
}

namespace gw2::replay {

void ObserveGuestInput(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
  PollAutostart(ctx, base, user, state);
  PollViewer(ctx, base, user, state);
  gw2::leaderboard::OnPad(ctx, base, user, state);
  if (Round().enabled()) Round().Input(ctx, base, user, state);
}

bool PlaybackActive() { return Round().Playing(); }

void ConfigureSave(const std::filesystem::path& dir) { Round().ConfigureSave(dir); }

void OnNewBest(uint32_t view, uint32_t score) { Round().NewBest(view, score); }

bool OptionsMenuAllowed() { return Round().OptionsMenuAllowed(); }

bool WritesBlocked() { return Round().WritesBlocked(); }

void BeginViewer(const replay_file::Replay& replay) { Round().BeginViewer(replay); }
void EndViewer() { Round().EndViewer(); }
bool ViewerRoundEnded() { return Round().ViewerRoundEnded(); }
bool AbortRequested() { return Round().AbortRequested(); }
void RequestAbort() { Round().RequestAbort(); }
CheckReport LastCheck() { return Round().LastCheck(); }
uint64_t LastLists(std::vector<uint32_t>* buffer_full, std::vector<uint32_t>* checksums) { return Round().LastLists(buffer_full, checksums); }

void OnSimulationTick(uint8_t* base) {
  if (Round().enabled()) Round().Tick(base);
}

}  // namespace gw2::replay
