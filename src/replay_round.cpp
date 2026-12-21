// Replay diagnostics for one round: from the game's round setup (sub_82033148) to its XSessionEnd.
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
//   GW2_REPLAY_DIRECTSTART=<mode>  test only (spike): like AUTOSTART through intro and title, then start the mode
//                                   with the calls the single player menu handler sub_8208D410 makes, without the
//                                   menu: deadline, evolved, king, mode2, mode3, mode4 (value of 0x8219D254).
//
//   GW2_REPLAY_EXIT=<end|n>         test only: end the process when the handled round ends, or after its first n reads.
//
//   GW2_REPLAY_AUTOSTART=<mode>     test only: press through intro and title, then pick the mode in the single player
//                                   menu (deadline, king, evolved, pacifism, waves, sequence) with the D-pad and A,
//                                   so a round starts without touching the pad.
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

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "frame_limiter.h"
#include "guest_memory.h"
#include "leaderboard_screen.h"
#include "replay_file.h"

namespace {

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

class RoundDiag {
 public:
  RoundDiag() {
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
    return gw2::LoadBE32(base_, kFlowStateAddress) != 2;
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
      if (ctx.r3.u32 == 0 && (gw2::LoadBE16(base, state + kStateButtons) & (kButtonBack | 0x2000)) && !abort_requested_.exchange(true)) {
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
  struct CheckReport {
    bool from_file = false;      // the file had the buffer answers and checksums (game_build 2 on)
    int64_t diverged_step = -1;  // the first step whose checksum differed, -1 for none
    uint32_t buffer_full_live = 0;  // without answers in the file: how often the buffer was full in the playback
  };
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
                  gw2::SimulationTicks() - start_ticks_, gw2::LoadBE32(base, 0x8219D064));
    }
    if (out_) Write(base, row);
    if (prod_ && mode_ == Mode::kRecord && !tainted_ && gw2::LoadBE32(base, 0x8219D064) > 1) {
      tainted_ = true;  // several players: the extra pads are not recorded, so the round is not replayable
      REXLOG_INFO("Replay: {} players in this round, it gets no replay", gw2::LoadBE32(base, 0x8219D064));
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

 public:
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
    r.mode = static_cast<uint8_t>(gw2::LoadBE32(base_, kModeAddress));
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
      row.packet = gw2::LoadBE32(base, state);
      row.buttons = gw2::LoadBE16(base, state + kStateButtons);
      row.lt = base[state + kStateLeftTrigger];
      row.rt = base[state + kStateRightTrigger];
      row.lx = static_cast<int16_t>(gw2::LoadBE16(base, state + kStateThumbLX));
      row.ly = static_cast<int16_t>(gw2::LoadBE16(base, state + kStateThumbLY));
      row.rx = static_cast<int16_t>(gw2::LoadBE16(base, state + kStateThumbRX));
      row.ry = static_cast<int16_t>(gw2::LoadBE16(base, state + kStateThumbRY));
    }
    return row;
  }

  static void Apply(PPCContext& ctx, uint8_t* base, uint32_t state, const Row& row) {
    if (row.result == 0) {
      gw2::StoreBE32(base, state, row.packet);
      gw2::StoreBE<uint16_t>(base, state + kStateButtons, static_cast<uint16_t>(row.buttons));
      base[state + kStateLeftTrigger] = static_cast<uint8_t>(row.lt);
      base[state + kStateRightTrigger] = static_cast<uint8_t>(row.rt);
      gw2::StoreBE<uint16_t>(base, state + kStateThumbLX, static_cast<uint16_t>(row.lx));
      gw2::StoreBE<uint16_t>(base, state + kStateThumbLY, static_cast<uint16_t>(row.ly));
      gw2::StoreBE<uint16_t>(base, state + kStateThumbRX, static_cast<uint16_t>(row.rx));
      gw2::StoreBE<uint16_t>(base, state + kStateThumbRY, static_cast<uint16_t>(row.ry));
    }
    ctx.r3.u64 = row.result;
  }

  // Test only (GW2_REPLAY_JITTER=1, playback): a player who wiggles every stick and button, never Back.
  void Scramble(PPCContext& ctx, uint8_t* base, uint32_t state, uint32_t user) {
    ctx.r3.u64 = 0;
    jitter_state_ = jitter_state_ * 1664525u + 1013904223u + user;
    const uint32_t r = jitter_state_;
    gw2::StoreBE32(base, state, r);
    gw2::StoreBE<uint16_t>(base, state + kStateButtons, static_cast<uint16_t>((r >> 3) & 0xF3DF));
    base[state + kStateLeftTrigger] = static_cast<uint8_t>(r >> 5);
    base[state + kStateRightTrigger] = static_cast<uint8_t>(r >> 9);
    gw2::StoreBE<uint16_t>(base, state + kStateThumbLX, static_cast<uint16_t>(r >> 1));
    gw2::StoreBE<uint16_t>(base, state + kStateThumbLY, static_cast<uint16_t>(r >> 7));
    gw2::StoreBE<uint16_t>(base, state + kStateThumbRX, static_cast<uint16_t>(r >> 11));
    gw2::StoreBE<uint16_t>(base, state + kStateThumbRY, static_cast<uint16_t>(r >> 13));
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
    rex::FlushLogging();
    std::_Exit(0);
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

REX_EXTERN(sub_8208FFF0);
REX_EXTERN(sub_82032F90);
REX_EXTERN(sub_820334F8);
REX_EXTERN(sub_820335B0);  // ends a running round; the pause menu's "quit" is li r3,1 and a jump to it

namespace {

// The setup callback of each mode, indexed by view id (0 Deadline, 1 Evolved, 2 Sequence, 3 Waves, 4 Pacifism, 5 King):
// the callbacks of sub_8208D410's jump table in ascending address order. Hypothesis until a playback of each mode has
// shown 0x8219D254 equal to the file's mode (the viewer logs it).
constexpr uint32_t kModeSetups[6] = {0x82034EA0, 0x82034F38, 0x82034FA8, 0x82035030, 0x820350B0, 0x82035130};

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

// A test run started from a file (GW2_REPLAY_VIEWTEST): handed to the viewer, defined below.
void RequestViewTest(const std::string& path);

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
  rex::FlushLogging();
  std::_Exit(0);
}

// Starts a round without touching the pad (test only): drives pad 0 through the game's own menus. While no pad is the
// active player (0x821993DC is -1: intro and title screen) it taps A about once a second, which skips the intro and
// answers "Press Start". Once a pad is active it waits, walks the 2x3 single player menu (left column Deadline, King,
// Evolved; right column Pacifism, Waves, Sequence; the cursor starts on Deadline) and taps A. It stops as soon
// as the flow state (0x821993F0) leaves 0, so the round itself only sees the real pad or the replay.
class Autostart {
 public:
  Autostart() {
    if (const char* skip = std::getenv("GW2_REPLAY_ROUND_SKIP"); skip && *skip) {
      rounds_to_pass_ = static_cast<uint32_t>(std::strtoul(skip, nullptr, 0));
    }
    if (const char* direct = std::getenv("GW2_REPLAY_DIRECTSTART"); direct && *direct) {
      std::string mode(direct);
      for (char& c : mode) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      // Setup callbacks of sub_8208D410's jump table; each writes the mode value to 0x8219D254.
      static const struct {
        const char* name;
        uint32_t setup;
      } kSetups[] = {{"deadline", 0x82034EA0}, {"evolved", 0x82034F38}, {"king", 0x82035130},
                     {"mode2", 0x82034FA8},    {"mode3", 0x82035030},   {"mode4", 0x820350B0}};
      for (const auto& m : kSetups) {
        if (mode != m.name) continue;
        direct_setup_ = m.setup;
        armed_ = true;
        REXLOG_INFO("Directstart: {} (setup 0x{:08X})", m.name, m.setup);
        return;
      }
      REXLOG_ERROR("Directstart: unknown mode '{}' (deadline, evolved, king, mode2, mode3, mode4)", direct);
      return;
    }
    if (const char* view = std::getenv("GW2_REPLAY_VIEWTEST"); view && *view) {
      view_file_ = view;
      armed_ = true;
      REXLOG_INFO("Viewtest: the replay {} is played from the main menu", view_file_);
      return;
    }
    const char* text = std::getenv("GW2_REPLAY_AUTOSTART");
    if (!text || !*text) return;
    std::string mode(text);
    for (char& c : mode) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (mode.rfind("keys:", 0) == 0) {
      // GW2_REPLAY_AUTOSTART=keys:down,down,a : taps these buttons in the main menu, one after the other (test only,
      // to reach a screen without a hand on the pad: up down left right a b x y start back lb rb l3 r3; "wait" taps nothing for one step).
      static const struct {
        const char* name;
        uint16_t mask;
      } kKeys[] = {{"up", 0x0001}, {"down", 0x0002}, {"left", 0x0004}, {"right", 0x0008}, {"start", 0x0010}, {"back", 0x0020},
                   {"l3", 0x0040}, {"r3", 0x0080},   {"lb", 0x0100},   {"rb", 0x0200},    {"a", 0x1000},     {"b", 0x2000},
                   {"x", 0x4000},  {"y", 0x8000},     {"wait", 0}};
      std::stringstream list(mode.substr(5));
      std::string item;
      while (std::getline(list, item, ',')) {
        bool found = false;
        for (const auto& k : kKeys) {
          if (item == k.name) {
            moves_.push_back(k.mask);
            found = true;
          }
        }
        if (!found) REXLOG_ERROR("Autostart: unknown key '{}' in GW2_REPLAY_AUTOSTART", item);
      }
      armed_ = true;
      keys_only_ = true;
      REXLOG_INFO("Autostart: {} key(s) to tap in the main menu", moves_.size());
      return;
    }
    static const struct {
      const char* name;
      uint32_t right;
      uint32_t down;
    } kModes[] = {{"deadline", 0, 0}, {"king", 0, 1},  {"evolved", 0, 2},
                  {"pacifism", 1, 0}, {"waves", 1, 1}, {"sequence", 1, 2}};
    for (const auto& m : kModes) {
      if (mode != m.name) continue;
      for (uint32_t i = 0; i < m.right; i++) moves_.push_back(kButtonRight);
      for (uint32_t i = 0; i < m.down; i++) moves_.push_back(kButtonDown);
      moves_.push_back(kButtonA);
      armed_ = true;
      REXLOG_INFO("Autostart: {} ({} right, {} down, then A)", m.name, m.right, m.down);
      return;
    }
    REXLOG_ERROR("Autostart: unknown mode '{}' (deadline, king, evolved, pacifism, waves, sequence)", text);
  }

  void Poll(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
    if (!armed_ || user != 0 || !state) return;
    const uint32_t flow = gw2::LoadBE32(base, kFlowState);
    if (flow != 0 && rounds_to_pass_ > 0) {
      // A round that is only passed: a connected pad that does nothing, so it ends by itself.
      in_passed_round_ = true;
      ctx.r3.u64 = 0;
      gw2::StoreBE32(base, state, ++packet_);
      for (uint32_t i = 4; i < 16; i++) base[state + i] = 0;
      return;
    }
    if (in_passed_round_) {
      in_passed_round_ = false;
      rounds_to_pass_--;
      after_round_ = true;
      REXLOG_INFO("Autostart: a passed round is over, {} more to pass", rounds_to_pass_);
    }
    if (flow != 0) {
      armed_ = false;
      REXLOG_INFO("Autostart: flow state {} after {} reads, pad handed back; mode variable 0x8219D254 = {}", flow,
                  reads_, gw2::LoadBE32(base, kModeVariable));
      return;
    }
    reads_++;
    const int32_t active = static_cast<int32_t>(gw2::LoadBE32(base, kActivePad));
    uint16_t buttons = 0;
    if (after_round_) {
      // The screens after a round: tap A about once a second until the next round starts.
      if (reads_ % 90 < kHold) buttons = kButtonA;
    } else if (active < 0 || active > 3) {
      menu_reads_ = 0;
      if (reads_ % 60 < kHold) buttons = kButtonA;  // intro and title screen
    } else {
      if (menu_reads_ == 0) REXLOG_INFO("Autostart: pad {} is active after {} reads", active, reads_);
      menu_reads_++;
      if (!view_file_.empty()) {
        if (menu_reads_ == kMenuWait + 1) {
          RequestViewTest(view_file_);
          armed_ = false;  // the viewer drives the pad from here
          return;
        }
      } else if (direct_setup_ && menu_reads_ == kMenuWait + 1) {
        DirectStart(ctx, base, static_cast<uint32_t>(active));
      } else if (direct_setup_) {
        if (menu_reads_ > kMenuWait + 600) {
          REXLOG_ERROR("Directstart: no round after 600 reads, giving up");
          armed_ = false;
        }
      } else if (menu_reads_ > kMenuWait) {
        const uint32_t step = (menu_reads_ - kMenuWait) / (2 * kHold);
        const bool pressed = (menu_reads_ - kMenuWait) % (2 * kHold) < kHold;
        if (step < moves_.size()) {
          if (pressed) buttons = moves_[step];
        } else if (step > moves_.size() + 30) {
          if (!keys_only_) REXLOG_ERROR("Autostart: no round started after pressing A, giving up");
          armed_ = false;
        }
      }
    }
    if (keys_only_ && buttons != last_ && buttons) REXLOG_INFO("Autostart: tap {:04X} at read {}", buttons, reads_);
    // Answer as a connected pad with only these buttons; a new packet number whenever the state changes.
    if (buttons != last_) packet_++;
    last_ = buttons;
    ctx.r3.u64 = 0;
    gw2::StoreBE32(base, state, packet_);
    gw2::StoreBE<uint16_t>(base, state + 4, buttons);
    for (uint32_t i = 6; i < 16; i++) base[state + i] = 0;
  }

 private:
  // What sub_8208D410 does once a single player mode is chosen: close the menu screens (sub_8208FFF0 with the
  // handler's arguments), set the mode's setup callback (sub_82032F90 writes 0x821993CC) and request the start for
  // the pad (sub_820334F8 sets flow state 1 and 0x821993EC).
  void DirectStart(PPCContext& ctx, uint8_t* base, uint32_t pad) {
    REXLOG_INFO("Directstart: calling the menu handler's start sequence for pad {}", pad);
    StartRound(ctx, base, direct_setup_, pad);
    REXLOG_INFO("Directstart: flow state now {}, start callback 0x{:08X}", gw2::LoadBE32(base, kFlowState),
                gw2::LoadBE32(base, 0x821993CC));
  }

  static constexpr uint32_t kFlowState = 0x821993F0;
  static constexpr uint32_t kActivePad = 0x821993DC;
  static constexpr uint32_t kModeVariable = 0x8219D254;
  static constexpr uint16_t kButtonDown = 0x0002;
  static constexpr uint16_t kButtonRight = 0x0008;
  static constexpr uint16_t kButtonA = 0x1000;
  static constexpr uint32_t kHold = 8;        // reads a tap is held and then released
  static constexpr uint32_t kMenuWait = 90;   // reads in the main menu before the first tap

  bool armed_ = false;
  bool keys_only_ = false;  // GW2_REPLAY_AUTOSTART=keys:...: only the taps, no round is expected
  std::string view_file_;
  uint32_t direct_setup_ = 0;
  uint32_t rounds_to_pass_ = 0;
  bool in_passed_round_ = false;
  bool after_round_ = false;
  std::vector<uint16_t> moves_;
  uint64_t reads_ = 0;
  uint32_t menu_reads_ = 0;
  uint32_t packet_ = 0x10000;
  uint16_t last_ = 0;
};

Autostart& AutoStart() {
  static Autostart autostart;
  return autostart;
}

RoundDiag& Diag() {
  static RoundDiag diag;
  return diag;
}

// Plays a downloaded replay from the game's menu. The viewing player's own state must not change: RoundDiag blocks the
// writes (WritesBlocked) from the round setup on; this class starts the round, watches it end and gets the game back to
// its menu, where the writes open again. All of Poll() runs on the guest thread that reads the pad.
class Viewer {
 public:
  gw2::replay::ViewStart Request(std::span<const uint8_t> file, std::string* why) {
    gw2::replay_file::Replay replay;
    std::string error;
    if (!gw2::replay_file::Decode(file, &replay, &error)) {
      if (why) *why = error;
      return gw2::replay::ViewStart::kBadFile;
    }
    if (replay.pads.size() != 1) {
      if (why) *why = "the replay has more than one pad";
      return gw2::replay::ViewStart::kBadFile;
    }
    if (replay.game_build < gw2::replay::kOldestPlayableRevision || replay.game_build > gw2::replay::kEngineRevision) {
      if (why) *why = "the replay was recorded by another game build";
      return gw2::replay::ViewStart::kWrongBuild;
    }
    std::lock_guard lock(mutex_);
    if (phase_ != Phase::kIdle && phase_ != Phase::kSettling) return gw2::replay::ViewStart::kBusy;
    replay_ = std::move(replay);
    result_ = {};
    result_.mode = replay_.mode;
    result_.header_score = replay_.score;
    have_result_ = false;
    reads_ = 0;
    phase_ = Phase::kQueued;
    REXLOG_INFO("Viewer: playback of a mode {} replay queued ({} steps, score {})", replay_.mode, replay_.steps(),
                replay_.score);
    return gw2::replay::ViewStart::kOk;
  }

  // Not busy while settling: the menu is back and the next screen can open, only the writes stay blocked a moment longer.
  bool Busy() {
    std::lock_guard lock(mutex_);
    return phase_ != Phase::kIdle && phase_ != Phase::kSettling;
  }

  bool TakeResult(gw2::replay::ViewerResult* out) {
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
    const uint32_t flow = gw2::LoadBE32(base, kFlowState);
    const int32_t active = static_cast<int32_t>(gw2::LoadBE32(base, kActivePad));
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
        Diag().BeginViewer(replay_);
        StartRound(ctx, base, kModeSetups[replay_.mode], static_cast<uint32_t>(active));
        REXLOG_INFO("Viewer: round requested (mode {}, pad {}), flow state now {}", replay_.mode, active,
                    gw2::LoadBE32(base, kFlowState));
        phase_ = Phase::kRound;
        reads_ = 0;
        mode_checked_ = false;
        abort_sent_ = false;
        return;
      case Phase::kRound:
        if (!mode_checked_ && flow == 2) {
          mode_checked_ = true;
          const uint32_t mode = gw2::LoadBE32(base, kModeVariable);
          REXLOG_INFO("Viewer: the game runs mode {} for a replay of mode {}", mode, replay_.mode);
        }
        if (test_abort_reads_ && reads_ >= test_abort_reads_) Diag().RequestAbort();
        if (Diag().AbortRequested() && !abort_sent_ && (flow == 2 || flow == 3)) {
          // Back: end the round the way the pause menu's "quit" does (reason 1). The game goes on to its end-of-round
          // path as usual; the score it writes there is blocked like any playback's.
          abort_sent_ = true;
          result_.aborted = true;
          PPCContext local = ctx;
          local.r3.u64 = 1;
          sub_820335B0(local, base);
          REXLOG_INFO("Viewer: playback aborted after {} reads, flow state now {}", reads_, gw2::LoadBE32(base, kFlowState));
        }
        if (Diag().ViewerRoundEnded()) {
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
            const auto check = Diag().LastCheck();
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
        Diag().EndViewer();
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
    gw2::replay_file::Replay r = replay_;
    r.game_build = gw2::replay::kEngineRevision;
    r.score = static_cast<uint32_t>(result_.reached_score);
    const uint64_t played = Diag().LastLists(&r.buffer_full, &r.checksums);
    if (played == 0 || played > gw2::replay_file::kMaxSteps) return;
    // The steps the round ran: fewer than the file, or more, answered with a neutral pad (see PlayRow).
    r.pads[0].resize(played);
    std::vector<uint8_t> bytes;
    std::string why;
    if (!gw2::replay_file::Encode(r, &bytes, &why)) {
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
  gw2::replay_file::Replay replay_;
  gw2::replay::ViewerResult result_;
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

void RequestViewTest(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  std::string why;
  const auto result = TheViewer().Request(bytes, &why);
  if (result != gw2::replay::ViewStart::kOk) {
    REXLOG_ERROR("Viewtest: {} refused: {}", path, why);
    if (VerifyResultPath()) FinishVerify("refused", ", \"reason\": " + JsonText(why));
  }
}

}  // namespace

REX_EXTERN(__imp__sub_82030010);
REX_EXTERN(__imp__sub_820E87B0);
REX_EXTERN(__imp__sub_820E8848);
REX_EXTERN(__imp__sub_8212FBB8);

namespace {
void Reseed(PPCContext& ctx, uint8_t* base) { __imp__sub_82030010(ctx, base); }
}  // namespace

// The round setup of the flow state machine (state 1): sets up the mode and the spawn director, then state 2.
REX_EXTERN(__imp__sub_82033148);
REX_HOOK_RAW(sub_82033148) {
  Diag().Start(ctx, base, &Reseed);
  __imp__sub_82033148(ctx, base);
}

// XSessionStart(session, ...)
REX_HOOK_RAW(sub_820E87B0) {
  __imp__sub_820E87B0(ctx, base);
  Diag().SessionStarted();
}

// The flow state machine, once per frame. See FrameMayCount.
REX_EXTERN(__imp__sub_82033E18);
REX_HOOK_RAW(sub_82033E18) {
  if (Diag().FrameMayCount()) {
    __imp__sub_82033E18(ctx, base);
    return;
  }
  constexpr uint32_t kLocks[] = {0x821993E0, 0x821993E4};
  int32_t before[2];
  for (int i = 0; i < 2; i++) before[i] = static_cast<int32_t>(gw2::LoadBE32(base, kLocks[i]));
  __imp__sub_82033E18(ctx, base);
  // A frame without a step leaves both locks as they were: counting them is undone, and so is setting them. The
  // first frame after a step already did both for this step; at 60 Hz there is no second frame that could arm a
  // lock one step early (the locks are exclusive: one armed while the other has run out).
  for (int i = 0; i < 2; i++) gw2::StoreBE32(base, kLocks[i], static_cast<uint32_t>(before[i]));
}

// The per-frame function of a running round (state 2). Its only use of the time step (0x8219D280) is the countdown
// that ends the round; frames without a new simulation step get a step of zero.
REX_EXTERN(__imp__sub_820336D8);
REX_HOOK_RAW(sub_820336D8) {
  constexpr uint32_t kTimeStep = 0x8219D280;
  if (Diag().CountdownMayRun()) {
    __imp__sub_820336D8(ctx, base);
    return;
  }
  const uint32_t step = gw2::LoadBE32(base, kTimeStep);
  gw2::StoreBE32(base, kTimeStep, 0);
  __imp__sub_820336D8(ctx, base);
  gw2::StoreBE32(base, kTimeStep, step);
}

// XSessionEnd(session, ...): the round is over.
REX_HOOK_RAW(sub_820E8848) {
  __imp__sub_820E8848(ctx, base);
  Diag().End();
}

// The effect spawners' "draw buffer full" check: recorded, and answered from the file in a playback. See
// BufferFullFromFile.
REX_EXTERN(__imp__sub_82062FC8);
REX_HOOK_RAW(sub_82062FC8) {
  if (const int answer = Diag().BufferFullFromFile(); answer >= 0) {
    ctx.r3.u64 = static_cast<uint64_t>(answer);
    return;
  }
  __imp__sub_82062FC8(ctx, base);
  Diag().BufferChecked((ctx.r3.u32 & 0xFF) != 0);
}

// rand() of the C runtime: answered from the round's own generator while a round is handled.
REX_HOOK_RAW(sub_8212FBB8) {
  if (Diag().RoundRand(ctx)) return;
  __imp__sub_8212FBB8(ctx, base);
}

// The Sequence mode (sub_8203A4F0) waits for its voice announcement: this asks the audio engine, whose thread runs
// on real time. See VoiceProgress.
REX_EXTERN(__imp__sub_82078520);
REX_HOOK_RAW(sub_82078520) {
  __imp__sub_82078520(ctx, base);
  if (Diag().enabled()) ctx.f1.f64 = Diag().VoiceProgress(ctx.f1.f64);
}

// A watched replay ends without the Game Over screen. sub_820338D8 ends every round: it reports the score and then
// picks the next screen by the end reason at 0x821993D8 (2 = Game Over, 0 = back to the menu). Its last call before
// that choice is sub_8207E1D0, so the reason is changed there, after the score has been seen.
thread_local bool g_ending_viewed_round = false;

REX_EXTERN(__imp__sub_820338D8);
REX_HOOK_RAW(sub_820338D8) {
  g_ending_viewed_round = Diag().Viewing();
  __imp__sub_820338D8(ctx, base);
  g_ending_viewed_round = false;
}

REX_EXTERN(__imp__sub_8207E1D0);
REX_HOOK_RAW(sub_8207E1D0) {
  __imp__sub_8207E1D0(ctx, base);
  if (g_ending_viewed_round) {
    REXLOG_INFO("Viewer: round over (end reason {}), going to the menu without the Game Over screen",
                gw2::LoadBE32(base, 0x821993D8));
    gw2::StoreBE32(base, 0x821993D8, 0);
  }
}

namespace gw2::replay {

void ObserveGuestInput(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
  AutoStart().Poll(ctx, base, user, state);
  TheViewer().Poll(ctx, base, user, state);
  gw2::leaderboard::OnPad(ctx, base, user, state);
  if (Diag().enabled()) Diag().Input(ctx, base, user, state);
}

bool PlaybackActive() { return Diag().Playing(); }

void ConfigureSave(const std::filesystem::path& dir) { Diag().ConfigureSave(dir); }

void OnNewBest(uint32_t view, uint32_t score) { Diag().NewBest(view, score); }

bool OptionsMenuAllowed() { return Diag().OptionsMenuAllowed(); }

ViewStart StartPlayback(std::span<const uint8_t> file, std::string* why) { return TheViewer().Request(file, why); }
bool ViewerBusy() { return TheViewer().Busy(); }
bool TakeViewerResult(ViewerResult* out) { return TheViewer().TakeResult(out); }
void OnPlaybackScore(uint32_t view, int64_t score) { TheViewer().OnScore(view, score); }
bool WritesBlocked() { return Diag().WritesBlocked(); }

void OnSimulationTick(uint8_t* base) {
  if (Diag().enabled()) Diag().Tick(base);
}

}  // namespace gw2::replay
