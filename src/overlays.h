#pragma once
// What is written over the game: a notice when the server did not take a score, unlocked achievements, and the frame rate.
#include <filesystem>
#include <string>

#include "online_client.h"

struct ImFont;

namespace rex::ui {
class IUISystem;
}

namespace gw2 {
// These on the UI thread.
void ShowScoreNotice(rex::ui::IUISystem& ui, ImFont* font, online::ReplayRefusal reason);
void ShowFrameRate(rex::ui::IUISystem& ui, ImFont* font, bool on);
// One after the other, when several come at once.
void ShowAchievement(rex::ui::IUISystem& ui, ImFont* font, std::string name, std::string text, std::filesystem::path picture);
// The game has drawn a picture. On its thread.
void CountPicture();
}  // namespace gw2
