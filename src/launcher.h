#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>

#include "game_code.h"
#include "user_data.h"

struct ImFont;
struct ImFontAtlas;
struct ImVec4;

namespace rex {
class Runtime;
namespace system {
class AchievementManager;
}  // namespace system
namespace ui {
class ImGuiDrawer;
class ImmediateDrawer;
}  // namespace ui
}  // namespace rex

namespace rex::ui {
class Window;
}

namespace gw2 {

class GameSettings;

void LoadLauncherFonts(ImFontAtlas* atlas, float density, float menu_size);

// Re-rasterizes the launcher fonts in place when the window moves to a display with another scale.
void UpdateLauncherFonts(rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer, float density);

// The launcher's UI fonts and accent, also used by the in-game options menu. The fonts are null when the system has none.
ImFont* LauncherRegularFont();
ImFont* LauncherSemiboldFont();
// The same faces baked at the in-game menu's text sizes: the runtime's font texture holds one size per font, so the
// launcher's 18 px ones blur when drawn that much larger.
ImFont* LauncherMenuFont();
ImFont* LauncherMenuTitleFont();
ImFont* LauncherMenuBigFont();
// The player's name on the Online page's card, baked at the size it is drawn in.
inline constexpr float kCardNameFontSize = 26.0f;
ImFont* LauncherCardNameFont();
ImVec4 LauncherAccent();

struct LauncherPaths {
  std::filesystem::path game_dir;
  std::filesystem::path user_data_root;
  std::filesystem::path logs_dir;
  UserDataOutcome user_data_outcome = UserDataOutcome::kPortable;
  rex::ui::ImmediateDrawer* immediate_drawer = nullptr;  // launcher header art
  GameCodePaths game_code;
};

// Empty when the launcher opens before the runtime exists: the game files are not installed, or the game code has not
// been made from them yet.
struct LauncherGameContext {
  rex::Runtime* runtime = nullptr;
  rex::ui::ImmediateDrawer* immediate_drawer = nullptr;
  rex::system::AchievementManager* achievements = nullptr;
};

struct LauncherCallbacks {
  std::function<void()> play;     // starts the game in this window, once the launcher has closed
  std::function<bool()> restart;  // starts the game in a new window; false when that could not start
  std::function<void()> quit;
  std::function<void*()> window_handle;      // the native window the launcher is drawn in
  std::function<bool()> window_fullscreen;
  std::function<void(bool)> set_window_fullscreen;  // the launcher's own F11 state, not the game's Display mode
  // Writes the server's scores (view -> best) into the signed-in account's save; false when a file could not be
  // written. Empty before the runtime exists, and the launcher then does not offer it.
  std::function<bool(const std::map<uint32_t, int64_t>&)> restore_save;
  rex::ui::Window* window = nullptr;         // for the keys Steam sends along with a controller
};

// Creates the launcher dialog; it deletes itself when closed.
void ShowLauncher(rex::ui::ImGuiDrawer* drawer, LauncherPaths paths, GameSettings& settings,
                  LauncherGameContext game, LauncherCallbacks callbacks);

}  // namespace gw2
