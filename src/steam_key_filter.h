#pragma once

#include <deque>
#include <vector>

namespace gw2 {

// With Steam running, its desktop layout types along with the controller: arrows for the D-pad and the stick (often two
// at once), Enter for A, Escape for B, Alt for RB and Ctrl for LB. Those keys cannot be told from the real keyboard by
// themselves, but they arrive together with the controller input. So a key is held back for a moment: if the controller
// was in use around that time, the press was Steam's and is dropped, otherwise it is passed on.
class SteamKeyFilter {
 public:
  // How long a key waits for the controller to show up. Steam's key comes about 10 ms before the pad is seen.
  static constexpr double kWait = 0.08;
  // How long before the key the controller still counts, for a key that arrives after a short tap.
  static constexpr double kPadBefore = 0.15;

  struct Key {
    int code;
    bool down;
  };

  // `now` is in seconds, on any clock that only moves forward.
  void Hold(int code, bool down, double now) { held_.push_back({{code, down}, now}); }

  // Whether this key still waits; its release then has to wait behind it.
  bool Holding(int code) const {
    for (const Held& h : held_) {
      if (h.key.code == code) {
        return true;
      }
    }
    return false;
  }

  // Call for as long as any button or the stick is pushed.
  void PadUsed(double now) {
    pad_used_ = now;
    pad_seen_ = true;
  }

  // The keys that waited long enough and are the keyboard's, in the order they came. Releases are never dropped:
  // releasing a key that was not pressed does nothing, losing a release would leave a key stuck.
  std::vector<Key> Take(double now) {
    std::vector<Key> keys;
    while (!held_.empty() && now - held_.front().since >= kWait) {
      const Held& h = held_.front();
      if (!h.key.down || !pad_seen_ || pad_used_ < h.since - kPadBefore) {
        keys.push_back(h.key);
      }
      held_.pop_front();
    }
    return keys;
  }

 private:
  struct Held {
    Key key;
    double since;
  };

  std::deque<Held> held_;
  double pad_used_ = 0.0;
  bool pad_seen_ = false;
};

}  // namespace gw2
