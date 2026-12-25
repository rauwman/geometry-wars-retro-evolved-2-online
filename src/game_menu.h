#pragma once
// The launcher and the menu in the game: one box with the pages on the left. It fills the small window of the launcher
// and lies over the dimmed picture while the game runs.
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <string>
#include <vector>

#include <rex/ui/ui_system.h>
#include <rex/utility.h>

#include "menu_ui.h"
#include "online_account.h"

namespace rex::hid {
class IInputSystem;
}

namespace gw2 {
class Updater;
}

namespace gw2::menu {

struct AchievementLine {
  std::string name, hint;
  std::filesystem::path picture;
  uint64_t unlocked_at = 0;  // seconds since 1970; 0: locked
};

// What the launcher knows about the player's copy of the game.
struct GameState {
  std::string problem;    // empty: the copy is fine
  bool preparing = false;
  float progress = 0.0f;
  bool failed = false;    // the preparation, which Play tries again
};

class GameMenu final : public rex::ui::DialogBase {
 public:
  enum class Place { kLauncher, kGame };
  struct Host {
    rex::ui::IUISystem* ui = nullptr;
    rex::hid::IInputSystem* input = nullptr;
    std::filesystem::path saves, logs, settings;  // folders, and the file
    Updater* updater = nullptr;
    std::function<void()> play, quit, to_launcher, change_game;
    std::function<void()> updated;             // a new version is in place, start it
    std::function<void()> closed;              // the in-game menu is gone
    std::function<void()> frame_rate_changed;
    std::function<void(uint32_t mode)> watch;  // the replay of the player whose card is open
    std::function<std::vector<AchievementLine>()> achievements;
    std::function<std::filesystem::path()> game_copy;
  };

  GameMenu(Host host, online::OnlineAccount& account);
  ~GameMenu() override;

  // On the UI thread.
  void Open(Place place, Icon page = Icon::kHome, const std::string& player = {});
  void Close();
  bool IsOpen() const { return open_; }
  GameState& game() { return game_; }
  // The font of the menu, for other texts over the game.
  ImFont* Font();
  void ShowPage(Icon page) { page_ = page; }
  // The graphics API for the next start: any, vulkan or d3d12.
  void ChooseDriver(const std::string& driver);
  // Writes changed settings to the file at once.
  void SaveSettings();
  // Something was changed that only counts from the next start on.
  bool NeedsRestart() const;

  bool Draw(ImGuiIO& io) override;

 private:
  void ReadPad(ImGuiIO& io);
  void DrawHints(ImVec2 at);
  void DrawFooter(int arrow);
  void DrawPage();
  void DrawConfirm();
  void Home();
  void Online();
  void SignedOut();
  void Friends();
  void Account();
  void Boards();
  void Player();
  void Achievements();
  void Display();
  void Hdr();
  void GraphicsCard();
  int Pick(const char* label, const char* hint, std::vector<std::string> names, const std::vector<int>& values, int now, const char* other);
  void Sound();
  void Controls();
  void System();
  void Update(bool always);
  void Rows(bool friends, size_t most, bool reachable);
  void ModePicker();
  void Volume();
  void Fullscreen();
  void Vibration();
  void FrameRateShown();
  void Glow();
  void HdrSwitch(const char* hint);
  void Players();
  void Steam();
  void Buttons();
  void Set(const char* setting, const std::string& value);
  // For settings that only the next start can take, and what they will be then.
  void SetLater(const char* setting, const std::string& value);
  std::string Later(const char* setting) const;
  struct Answer {
    std::string button;
    std::function<void()> action;
  };
  void Ask(std::string text, std::vector<Answer> answers);
  void Ask(std::string text, std::string button, std::function<void()> action);
  void AskQuit();
  void Switch(int step);
  void Monitor();
  void Resolution();
  std::vector<Icon> Pages() const;

  Host host_;
  online::OnlineAccount& account_;
  Ui ui_;
  GameState game_;
  Place place_ = Place::kLauncher;
  Icon page_ = Icon::kHome;
  bool open_ = false, fonts_ = false, focus_play_ = false, focus_page_button_ = false, enter_page_ = false, in_page_ = false, was_signed_in_ = false;
  uint32_t left_from_ = 0, right_from_ = 0, down_from_ = 0;  // the control of the page that was focused when the arrow was pressed
  bool enter_side_ = false;  // Right goes to the second column of the first page
  bool focus_quit_ = false;
  enum class Part { kPages, kPage, kFooter } part_ = Part::kFooter;  // has the focus
  bool entered_empty_ = false;  // the page had nothing to focus
  bool start_ = false;
  bool has_player_ = false, enter_player_ = false;  // the page of a player is there; its controls are not yet
  int focus_button_ = -1;  // the page button that gets the focus next
  rex::ScopeGuard dialog_;
  int old_flags_ = 0;
  uint32_t buttons_ = 0;
  std::array<bool, 4> pressing_{};  // the controllers that hold a button
  double changed_at_ = 0, back_at_ = -1;
  std::map<std::string, std::string> later_;
  std::array<std::future<std::vector<std::string>>, 2> looking_for_cards_;  // Vulkan, Direct3D
  std::array<std::vector<std::string>, 2> cards_;
  std::future<std::string> adding_;  // to Steam
  std::string steam_problem_;
  bool in_steam_ = false, steam_found_ = false, steam_added_ = false;
  bool unsaved_ = false, restart_ = false, updated_ = false;

  int mode_ = 2, who_ = 0, online_tab_ = 0, sign_tab_ = 0;
  bool email_open_ = false;
  std::array<char, 32> name_{}, friend_{};
  std::array<std::array<char, 16>, 4> names_{};  // of the players
  std::array<char, 128> email_{}, password_{};
  std::array<char, 256> key_{};
  std::vector<AchievementLine> achievements_;
  struct Question {
    std::string text;
    std::vector<Answer> answers;
  } question_;
  bool ask_ = false;
};

// -- The game's side. The menu opens with F1 or by pressing both sticks, F7 opens the achievements, F2 shows the frame rate
// and F11 changes between window and full screen.

// Tells how to open the menu; `open` runs on the UI thread, `font` is for the frame rate. The guard holds the keys and must go before the UI does.
[[nodiscard]] rex::ScopeGuard ConnectGame(rex::ui::IUISystem& ui, ImFont* font, std::function<void(Icon page, const std::string& player)> open, std::function<void()> to_launcher);
// From any thread: opens the menu as soon as the round is paused.
void RequestOpen();
// From the game's thread: opens it on a page; the one of a player needs the server's id.
void RequestOpen(Icon page, std::string player = {});
// Ends the game and shows the launcher. Any thread.
void ToLauncher();
// The menu is gone: a round it had paused goes on.
void ReturnToGame();
// Every pad read of the game goes through here. While the menu is open the game sees a pad nobody touches, and before it
// opens in a round the game gets a press of Start, so its own pause menu holds the round. The keys for the menus are
// added here. Returns whether the game is to see a controller.
bool FilterGamePad(uint8_t* base, uint32_t user, uint32_t state, bool connected);

}  // namespace gw2::menu
