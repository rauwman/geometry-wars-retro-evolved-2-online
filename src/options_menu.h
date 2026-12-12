#pragma once

#include <functional>

namespace rex {
class Runtime;
}  // namespace rex

namespace rex::system {
class AchievementManager;
}  // namespace rex::system

namespace rex::ui {
class ImGuiDrawer;
class ImmediateDrawer;
class Window;
}  // namespace rex::ui

namespace gw2 {

class GameSettings;

// What the in-game Options menu needs from the app.
struct OptionsMenuHost {
  GameSettings* settings = nullptr;
  // Whether the menu may open now (not over another overlay).
  std::function<bool()> can_open;
  // Tells the game the system UI is up (true) or gone (false), as the Xbox 360 guide does, so it pauses.
  std::function<void(bool)> set_system_ui;
  // Changes the window's Display mode at once, like F11.
  std::function<void(bool)> set_fullscreen;
  // Starts the game again in a new process with the saved settings; false when that could not start.
  std::function<bool()> restart;
  // What the "Achievements" page lists, with the title's own icons. Without them the page is left out.
  const rex::system::AchievementManager* achievements = nullptr;
  rex::ui::ImmediateDrawer* immediate_drawer = nullptr;
  rex::Runtime* runtime = nullptr;
};

// L3 + R3 on a controller the game reads, or F1, opens the in-game Options menu: the launcher's settings, changed
// while playing. Settings the game reads live apply at once; the others are saved and offer "Restart now".
void AttachOptionsMenu(rex::ui::Window* window, rex::ui::ImGuiDrawer* drawer, OptionsMenuHost host);
void DetachOptionsMenu();

// Opens or closes the menu. Safe from any thread: the work runs on the UI thread.
void ToggleOptionsMenu();
// The UI thread's part of ToggleOptionsMenu; set by the app, which owns the UI thread.
void SetOptionsMenuPoster(std::function<void(std::function<void()>)> post_to_ui_thread);

// Opens the menu with the "Player" tab in front, for the card in profile_screen.h. Safe from any thread.
void OpenOptionsMenuOnPlayer();

// The game's Achievements item: opens the menu on its "Achievements" page. Safe from any thread.
void OpenOptionsMenuOnAchievements();
// F7: the same, and closes the menu when that page is already in front. Only on the UI thread.
void ToggleAchievementsPage();

bool OptionsMenuOpen();

// Whether the game may read the keyboard and controller. It may not while the menu is open or the keys and buttons
// that were pressed in it are still held.
bool GameInputActive();

}  // namespace gw2
