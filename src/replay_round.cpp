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
// The game has a second random generator besides the Mersenne Twister: the C runtime rand() (sub_8212FBB8), which the
// spawn director in sub_8203ECC0 uses to pick one of four spawn points for enemy type 6. Its state lives in the
// thread data and is not reset between rounds. During a handled round rand() is answered from our own generator
// (the same linear congruential formula) that starts from the seed, so every round draws the same numbers.
//
// Only one round of a run is handled. The file format is the one tools/replay-compare.py reads.
#include "replay_round.h"

#include <atomic>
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
    rand_calls_ = 0;
    rand_state_ = seed_;
    own_rand_ = true;
    if (perturb_) REXLOG_INFO("Round replay: rand() answers {} for this round (GW2_REPLAY_PERTURB_RAND)", perturb_value_);
    next_ = 0;
    REXLOG_INFO("Round replay: {} started, random generator reseeded with {}",
                mode_ == Mode::kRecord ? "recording" : "playback", seed_);
  }

  // XSessionEnd: the round is over.
  void End() {
    std::lock_guard lock(mutex_);
    if (!active_) return;
    active_ = false;
    if (own_rand_.exchange(false)) {
      REXLOG_INFO("Round replay: the C runtime rand() was called {} times in this round", rand_calls_.load());
    }
    if (out_) {
      std::fclose(out_);
      out_ = nullptr;
    }
    REXLOG_INFO("Round replay: round ended after {} reads", next_);
    mode_ = Mode::kOff;  // one round per run
  }

  void Input(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
    std::lock_guard lock(mutex_);
    if (!active_ || !state || user != 0) return;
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
  }

 private:
  enum class Mode { kOff, kRecord, kPlay };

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
  bool started_ = false;
  bool active_ = false;
  bool ended_ = false;
  bool perturb_ = false;
  uint32_t perturb_value_ = 0;
  std::atomic<bool> own_rand_{false};
  std::atomic<uint32_t> rand_state_{1};
  std::atomic<uint64_t> rand_calls_{0};
};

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
  if (Diag().enabled()) Diag().Input(ctx, base, user, state);
}

}  // namespace gw2::replay
