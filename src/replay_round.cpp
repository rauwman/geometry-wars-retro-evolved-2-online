// Replay diagnostics for one round: the game's XSessionStart and XSessionEnd mark where a round begins and ends.
//
//   GW2_REPLAY_ROUND_RECORD=<file>  records user 0's pad state for every read between XSessionStart and XSessionEnd,
//                                   and the watched guest memory next to it.
//   GW2_REPLAY_ROUND_PLAY=<file>    answers those reads from the file instead of the pad and writes
//                                   <file>.trace-<unix time>.csv in the same format.
//   GW2_REPLAY_TRACE=<addr:len>[,...]   guest memory to log per read (hex address; over 128 bytes: an FNV-1a hash).
//   GW2_REPLAY_SEED=<number>        the seed the random number generator gets at XSessionStart (default 12345 here).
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

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>

#include "frame_limiter.h"
#include "guest_memory.h"

namespace {

constexpr uint32_t kRandomState = 0x821A1E28;  // the Mersenne Twister the game seeds in sub_82037C20
constexpr uint32_t kStateButtons = 4;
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

  // XSessionStart: the round begins. Reseed first, so the whole round draws the same numbers.
  void Start(PPCContext& ctx, uint8_t* base, void (*reseed)(PPCContext&, uint8_t*)) {
    std::lock_guard lock(mutex_);
    if (mode_ == Mode::kOff || started_) return;
    if (seen_ < skip_) {
      seen_++;
      REXLOG_INFO("Round replay: round {} passes untouched", seen_);
      return;
    }
    started_ = true;
    std::string name = path_;
    if (mode_ == Mode::kPlay) name += ".trace-" + std::to_string(static_cast<long long>(std::time(nullptr))) + ".csv";
    out_ = std::fopen(name.c_str(), "wb");
    if (!out_) {
      REXLOG_ERROR("Round replay: cannot write {}", name);
      mode_ = Mode::kOff;
      return;
    }
    PPCContext local = ctx;
    local.r3.u64 = kRandomState;
    local.r4.u64 = seed_;
    reseed(local, base);
    Header();
    active_ = true;
    gw2::SetReplayRoundActive(true);
    rand_calls_ = 0;
    rand_state_ = seed_;
    own_rand_ = true;
    if (perturb_) REXLOG_INFO("Round replay: rand() answers {} for this round (GW2_REPLAY_PERTURB_RAND)", perturb_value_);
    next_ = 0;
    start_ticks_ = gw2::SimulationTicks();
    REXLOG_INFO("Round replay: XSessionStart {} the simulation update, at simulation tick {}",
                gw2::InSimulationTick() ? "inside" : "outside", start_ticks_);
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
    REXLOG_INFO("Round replay: round ended after {} reads", next_);
    mode_ = Mode::kOff;  // one round per run
    if (exit_) QuitForTest("the round ended");
  }

  void Input(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
    std::lock_guard lock(mutex_);
    if (!active_ || !state || user != 0) return;
    if (next_ < 30) {
      REXLOG_INFO("Round replay: read {} after {} simulation ticks of the round", next_,
                  gw2::SimulationTicks() - start_ticks_);
    }
    Row row;
    if (mode_ == Mode::kPlay) {
      if (next_ < rows_.size()) {
        row = rows_[next_];
        last_ = row;
      } else {
        row = last_;
        row.buttons = 0;
        row.lt = row.rt = row.lx = row.ly = row.rx = row.ry = 0;
        row.result = 0;
        if (!ended_) {
          ended_ = true;
          REXLOG_INFO("Round replay: the recording ended after {} reads, answering with a neutral pad.", rows_.size());
        }
      }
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
    } else {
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
    }
    Write(base, row);
    next_++;
    if (exit_ && exit_reads_ && next_ >= exit_reads_) {
      if (out_) std::fclose(out_);
      out_ = nullptr;
      QuitForTest("GW2_REPLAY_EXIT reads reached");
    }
  }

 private:
  enum class Mode { kOff, kRecord, kPlay };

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

  bool Load(const char* path) {
    std::ifstream in(path);
    if (!in) {
      REXLOG_ERROR("Round replay: cannot read {}", path);
      return false;
    }
    std::string line;
    while (std::getline(in, line)) {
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

  Mode mode_ = Mode::kOff;
  std::mutex mutex_;
  std::FILE* out_ = nullptr;
  std::string path_;
  std::vector<Window> windows_;
  std::vector<Row> rows_;
  Row last_;
  uint32_t seed_ = 12345;
  uint32_t skip_ = 0;
  uint32_t seen_ = 0;
  uint64_t next_ = 0;
  uint64_t start_ticks_ = 0;
  bool exit_ = false;
  uint64_t exit_reads_ = 0;
  bool started_ = false;
  bool active_ = false;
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

namespace {

// Starts a round without touching the pad (test only): drives pad 0 through the game's own menus. While no pad is the
// active player (0x821993DC is -1: intro and title screen) it taps A about once a second, which skips the intro and
// answers "Press Start". Once a pad is active it waits, walks the 2x3 single player menu (left column Deadline, King,
// Evolved; right column Pacifism, Waves, Sequence; the cursor starts on Deadline) and taps A. It stops as soon
// as the flow state (0x821993F0) leaves 0, so the round itself only sees the real pad or the replay.
class Autostart {
 public:
  Autostart() {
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
    const char* text = std::getenv("GW2_REPLAY_AUTOSTART");
    if (!text || !*text) return;
    std::string mode(text);
    for (char& c : mode) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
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
    if (flow != 0) {
      armed_ = false;
      REXLOG_INFO("Autostart: flow state {} after {} reads, pad handed back; mode variable 0x8219D254 = {}", flow,
                  reads_, gw2::LoadBE32(base, kModeVariable));
      return;
    }
    reads_++;
    const int32_t active = static_cast<int32_t>(gw2::LoadBE32(base, kActivePad));
    uint16_t buttons = 0;
    if (active < 0 || active > 3) {
      menu_reads_ = 0;
      if (reads_ % 60 < kHold) buttons = kButtonA;  // intro and title screen
    } else {
      if (menu_reads_ == 0) REXLOG_INFO("Autostart: pad {} is active after {} reads", active, reads_);
      menu_reads_++;
      if (direct_setup_ && menu_reads_ == kMenuWait + 1) {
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
          REXLOG_ERROR("Autostart: no round started after pressing A, giving up");
          armed_ = false;
        }
      }
    }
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
    PPCContext local = ctx;
    local.r3.u64 = 0;
    local.r4.u64 = 0;
    local.r5.u64 = 0x8207CA48;
    local.r6.u64 = 0;
    local.r7.u64 = 0;
    local.r8.u64 = 0;
    sub_8208FFF0(local, base);
    local = ctx;
    local.r3.u64 = direct_setup_;
    sub_82032F90(local, base);
    local = ctx;
    local.r3.u64 = pad;
    sub_820334F8(local, base);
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
  uint32_t direct_setup_ = 0;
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

}  // namespace

REX_EXTERN(__imp__sub_82030010);
REX_EXTERN(__imp__sub_820E87B0);
REX_EXTERN(__imp__sub_820E8848);
REX_EXTERN(__imp__sub_8212FBB8);

namespace {
void Reseed(PPCContext& ctx, uint8_t* base) { __imp__sub_82030010(ctx, base); }
}  // namespace

// XSessionStart(session, ...): the game starts a round.
REX_HOOK_RAW(sub_820E87B0) {
  __imp__sub_820E87B0(ctx, base);
  Diag().Start(ctx, base, &Reseed);
}

// XSessionEnd(session, ...): the round is over.
REX_HOOK_RAW(sub_820E8848) {
  __imp__sub_820E8848(ctx, base);
  Diag().End();
}

// rand() of the C runtime: answered from the round's own generator while a round is handled.
REX_HOOK_RAW(sub_8212FBB8) {
  if (Diag().RoundRand(ctx)) return;
  __imp__sub_8212FBB8(ctx, base);
}

namespace gw2::replay {

void ObserveGuestInput(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
  AutoStart().Poll(ctx, base, user, state);
  if (Diag().enabled()) Diag().Input(ctx, base, user, state);
}

}  // namespace gw2::replay
