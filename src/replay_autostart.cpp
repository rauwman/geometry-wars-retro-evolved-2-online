// Test runs that start a round by themselves.
//
//   GW2_REPLAY_AUTOSTART=<mode>     test only: press through intro and title, then pick the mode in the single player
//                                   menu (deadline, king, evolved, pacifism, waves, sequence) with the D-pad and A,
//                                   so a round starts without touching the pad.
//   GW2_REPLAY_AUTOSTART=keys:down,a tap these buttons in the main menu instead.
//   GW2_REPLAY_DIRECTSTART=<mode>  test only (spike): like AUTOSTART through intro and title, then start the mode
//                                   with the calls the single player menu handler sub_8208D410 makes, without the
//                                   menu: deadline, evolved, king, mode2, mode3, mode4 (value of 0x8219D254).
//   GW2_REPLAY_VIEWTEST=<file>      play this replay from the main menu.
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#include <rex/logging/log_category.h>

#include "guest_memory.h"
#include "replay_parts.h"

namespace gw2::replay {
namespace {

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
    const uint32_t flow = GetU32(base, kFlowState);
    if (flow != 0 && rounds_to_pass_ > 0) {
      // A round that is only passed: a connected pad that does nothing, so it ends by itself.
      in_passed_round_ = true;
      ctx.r3.u64 = 0;
      PutU32(base, state, ++packet_);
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
                  reads_, GetU32(base, kModeVariable));
      return;
    }
    reads_++;
    const int32_t active = static_cast<int32_t>(GetU32(base, kActivePad));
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
          PlayTestFile(view_file_);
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
    PutU32(base, state, packet_);
    PutU16(base, state + 4, buttons);
    for (uint32_t i = 6; i < 16; i++) base[state + i] = 0;
  }

 private:
  void DirectStart(PPCContext& ctx, uint8_t* base, uint32_t pad) {
    REXLOG_INFO("Directstart: calling the menu handler's start sequence for pad {}", pad);
    StartRound(ctx, base, direct_setup_, pad);
    REXLOG_INFO("Directstart: flow state now {}, start callback 0x{:08X}", GetU32(base, kFlowState),
                GetU32(base, 0x821993CC));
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

}  // namespace

void PollAutostart(PPCContext& ctx, uint8_t* base, uint32_t user, uint32_t state) {
  static Autostart autostart;
  autostart.Poll(ctx, base, user, state);
}

}  // namespace gw2::replay
