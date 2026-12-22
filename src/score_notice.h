#pragma once

#include <chrono>
#include <mutex>
#include <optional>

#include "online_client.h"

namespace rex::ui {
class ImGuiDrawer;
}  // namespace rex::ui

namespace gw2 {

// What the player reads when the server refused a score.
inline const char* ScoreNoticeText(online::ReplayRefusal reason) {
  return reason == online::ReplayRefusal::kOutdated ? "Score not accepted: please update the game"
                                                    : "Score not accepted by the server";
}

// The one notice on the screen: set by the upload thread, read by the drawing thread. Its time starts with the first
// frame that shows it, so a notice from the start of the game is not used up before there is a picture.
class ScoreNotice {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr std::chrono::seconds kShown{8};

  void Show(online::ReplayRefusal reason) {
    std::lock_guard lock(mutex_);
    reason_ = reason;
    since_.reset();
  }

  // The text to draw now, or null.
  const char* Text(Clock::time_point now) {
    std::lock_guard lock(mutex_);
    if (!reason_) return nullptr;
    if (!since_) since_ = now;
    if (now - *since_ >= kShown) {
      reason_.reset();
      return nullptr;
    }
    return ScoreNoticeText(*reason_);
  }

 private:
  std::mutex mutex_;
  std::optional<online::ReplayRefusal> reason_;
  std::optional<Clock::time_point> since_;
};

// Adds the overlay that draws the notice.
void CreateScoreNotice(rex::ui::ImGuiDrawer* drawer);

// Shows the notice for a few seconds, from any thread.
void ShowScoreNotice(online::ReplayRefusal reason);

}  // namespace gw2
