// Vector Evolved: the program's entry point.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <rex/app/title_app.h>
#include <rex/apu/audio_system.h>
#include <rex/gpu/graphics_system.h>
#include <rex/hid/input_system.h>
#include <rex/kernel/kernel_settings.h>
#include <rex/kernel/title_paths.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include <rex/setting.h>
#include <rex/ui/style.h>
#include <rex/ui/ui_system.h>
#include <rex/filesystem/xdbf.h>
#include <rex/xam/achievement_manager.h>
#include <rex/xam/user_profile.h>

#include "account_saves.h"
#include "frame_limiter.h"
#include "game_copy.h"
#include "game_menu.h"
#include "game_module.h"
#include "leaderboard_screen.h"
#include "live_answers.h"
#include "old_version.h"
#include "online_account.h"
#include "online_board.h"
#include "overlays.h"
#include "pads.h"
#include "picture.h"
#include "player_names.h"
#include "achievement_list.h"
#include "release_sign.h"
#include "updater.h"
#include "vibration.h"

class GameSettings : public rex::SettingOwner {
 public:
  GameSettings() : SettingOwner("game") {}
  REX_SETTING(i32, frame_rate, 0, "Pictures per second, 0 for the refresh rate of the display, 1000 for no limit",
              rex::Range{0, 1000});
  REX_SETTING(std::filesystem::path, code_root, "{app.user_root}/game-code",
              "Folder for the game code made on this computer", rex::kInitOnly);
  REX_SETTING(std::string, online_url, GW2_ONLINE_URL, "Leaderboard server, https://host. Empty: offline",
              rex::kRequiresRestart);
  REX_SETTING(bool, launcher, true, "Shows the launcher before the game starts", rex::kNoSave);
  REX_SETTING(bool, show_launcher, true, "Shows the launcher at each start. Off: the game starts right away");
  REX_SETTING(std::string, online_name, "", "Name of the online account", rex::kRequiresRestart);
  REX_SETTING(std::string, update_url, "https://api.github.com/repositories/1422644262/releases/latest",
              "Where to look for a new version. Empty: nowhere", rex::kNoSave);
  REX_SETTING(std::string, player_order, "", "Controller of each player, such as 2134. Empty: the first to press a button is player one");
  REX_SETTING(std::string, glow, "original", "How strong the game glows", rex::Allowed("original", "reduced", "off"));
  REX_SETTING(i32, resolution, 720, "Height of the picture chosen in the menu, which sets the sizes of the renderers", rex::Range{180, 4320});
  REX_SETTING(i32, supersampling, 100, "How much larger the picture is drawn before it is made smaller, in percent", rex::Range{100, 400});
  REX_SETTING(std::string, aspect_ratio, "16:9", "Shape of the picture, such as 21:9", rex::kRequiresRestart);
  REX_SETTING(std::string, hdr_blending, "smooth", "How enemies and shots stand out from bright explosions with HDR",
              rex::Allowed("smooth", "vivid", "shadowed", "original"));
  REX_SETTING(bool, show_frame_rate, false, "Shows the frame rate at the top right");
  REX_SETTING(std::string, player_1_name, "Player 1", "Name of player one while no online account is signed in, up to 15 characters");
  REX_SETTING(std::string, player_2_name, "", "Name of player two, up to 15 characters. Empty: the game's own");
  REX_SETTING(std::string, player_3_name, "", "Name of player three");
  REX_SETTING(std::string, player_4_name, "", "Name of player four");
  REX_SETTING(std::string, buttons, "", "Controller button for a,b,x,y,lb,rb,lt,rt,back,start,ls,rs. Empty: the normal ones");
};

class VectorEvolvedApp : public rex::app::TitleApp {
 public:
  VectorEvolvedApp() : TitleApp("vector_evolved", gw2::GameCode()) {}

  int Main(const rex::CLIArgList& args) {
    if (Init(args)) {
      while (in_launcher_ && RunFrame()) {
      }
      if (LaunchTitle()) {
        while (RunFrame()) FollowDisplay();
      }
    }
    const int code = Shutdown();
#if !defined(_WIN32)
    if (start_again_) {
      const auto file = gw2::Updater::AppImage();
      const std::string image = (file.empty() ? rex::platform::GetExecutablePath() : file).string();
      std::vector<char*> args = {const_cast<char*>(image.c_str())};
      for (std::string& arg : restart_args_) args.push_back(arg.data());
      args.push_back(nullptr);
      execv(image.c_str(), args.data());
    }
#endif
    return code;
  }

 protected:
  // The SDK writes the report into the log and shows a message.
  rex::platform::CrashReporterOptions GetCrashOptions() override {
    auto options = TitleApp::GetCrashOptions();
    options.app_name = "Vector Evolved";
    if (std::getenv("GW2_TEST_CRASH")) options.show_dialog = false;
    return options;
  }
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    REX_TRY_VOID(GetTitleRuntime().GetKernelSettings().license_mask.Set(1));  // the full game, not the trial
    auto& ui = GetUI().GetSettings();
    REX_TRY_VOID(ui.title.Set("Vector Evolved"));
    REX_TRY_VOID(ui.cursor_timeout.Set(2.0));
    REX_TRY_VOID(ui.achievement_toast.Set(false));  // ShowAchievement
#ifdef __linux__
    // Other ways to present stutter in the Steam Deck's Desktop Mode.
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.vulkan.force_present_mode_fifo", "true"));
#endif
    // The console's screen, whatever the window is. Larger pictures come from the resolution setting alone.
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "ui.video_mode_width", "1280"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "ui.video_mode_height", "720"));
    // Half of what the SDK waits with, so sounds come 21 ms after the game makes them and not 42 ms.
    REX_TRY_VOID(GetAudio().GetSettings().max_queued_frames.Set(4));
    // The game is played with a controller only, the same for everybody. The keyboard stays for the menu.
    auto& input = GetInput().GetSettings();
    REX_TRY_VOID(input.vibration.Set(false));  // as the original game
    REX_TRY_VOID(input.mnk_mode.Lock(false));
    REX_TRY_VOID(input.mnk_mouse.Lock(false));
    REX_TRY_VOID(input.mnk_passthrough.Lock(false));
    // An AppImage is a read-only file: what belongs to the player lies beside it, as in versions up to 1.6.
    if (const auto image = gw2::Updater::AppImage(); !image.empty() && rex::platform::IsDirectoryWritable(image.parent_path())) {
      REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "app.root", image.parent_path().string()));
    }
    // The folder that versions up to 1.6 use, so an update finds what is there.
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "app.user_root", "{app.root}/user_data"));
    return settings.Register(settings_);
  }

  // Whether this start shows the launcher. Shift brings a launcher that is switched off back for one start.
  bool WantsLauncher() {
    const auto args = GetCommandLine().GetAll();
    if (!settings_.launcher.Get() || settings_.show_launcher.Get()) return settings_.launcher.Get();
    if (std::ranges::any_of(args, [](const auto& arg) { return std::string_view(arg).starts_with("--game.launcher"); })) return true;
#if defined(_WIN32)
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) return true;
#endif
    direct_ = true;
    return false;
  }

  // The game's files can be read only now. When something is missing, the launcher is where the player can help it.
  void CheckDirectStart() {
    if (!direct_) return;
    if (!GameCopy().empty() && gw2::LoadMadeGameCode(CodePaths())) {
      REXLOG_INFO("Launcher: switched off, starting the game");
      return;
    }
    REXLOG_INFO("Launcher: shown although it is switched off, the game is not ready");
    in_launcher_ = true;
    if (const auto set = GetUI().GetSettings().compact.Set(true); !set) REXLOG_WARN("Launcher: no window of its own: {}", set.error().message);
  }

  // The last call before the window opens, and the first one that knows the command line.
  rex::AppSysRequirements GetRequirements() const override {
    auto& self = const_cast<VectorEvolvedApp&>(*this);
    self.in_launcher_ = self.WantsLauncher();
    if (const auto set = self.GetUI().GetSettings().compact.Set(in_launcher_); !set) {
      REXLOG_WARN("Launcher: no window of its own: {}", set.error().message);
    }
    return TitleApp::GetRequirements();
  }

  std::span<const rex::CLIAction> GetActions() const override {
    static constexpr rex::CLIAction kActions[] = {
        {"setup", "Makes the game code from the player's copy, without a window", true, {}}};
    return kActions;
  }

  // For launchers. Prints "progress <0 to 1> <text>" while it works, and "wrong-input game <reason>" when the copy is not
  // the supported one.
  rex::Result<rex::i32> OnToolAction(const rex::CLIActionHit&) override {
    const auto paths = CodePaths();
    if (paths.xex.empty()) {
      std::puts("wrong-input game This is not an Xbox 360 game");
      return 1;
    }
    // Tells the launcher that there is game code; without this file it asks the player to set up again.
    const auto ready = [&] {
      std::ofstream(paths.cache / "ready") << gw2::GameCodeKey(paths) << '\n';
      std::puts("progress 1 Ready");
      return 0;
    };
    if (gw2::LoadMadeGameCode(paths)) return ready();
    if (!gw2::IsSupportedGame(paths.xex)) {
      std::puts("wrong-input game This is not the supported version of the game");
      return 1;
    }
    const auto result = gw2::BuildGameCode(paths, [last = size_t(-1)](size_t done, size_t total) mutable {
      if (done == last) return true;
      last = done;
      std::printf("progress %.3f Preparing the game\n", total ? double(done) / double(total) : 0.0);
      std::fflush(stdout);
      return true;
    });
    if (result.status != gw2::GameCodeStatus::kBuilt) {
      std::fprintf(stderr, "%s\n", result.detail.c_str());
      return 1;
    }
    if (const std::string error = gw2::LoadGameModule(result.file); !error.empty()) {
      std::fprintf(stderr, "%s\n", error.c_str());
      return 1;
    }
    return ready();
  }

  rex::Result<void> OnInit() override {
    user_ = REX_PATHS().user_root.Get();
    // The SDK's own messages, such as errors, in the colors of the menu.
    auto& palette = GetUI().GetStyle().palette;
    const auto shade = [](ImU32 c) { return rex::ui::Color::FromRGBA(float(c & 255) / 255, float((c >> 8) & 255) / 255, float((c >> 16) & 255) / 255); };
    namespace color = gw2::menu::color;
    palette.accent = palette.border = shade(color::kLine), palette.accent_hovered = palette.accent_active = shade(color::kTileHover);
    palette.panel = palette.panel_popup = shade(color::kCard), palette.text = shade(color::kText);
    std::string old_driver = TakeOldSettings();
    CheckDirectStart();
    // Without this the SDK shows the picture squeezed to 4:3.
    REX_TRY_VOID(REX_SETTINGS().SetText(rex::SettingLayer::kTitle, "gpu.xenos.present_aspect", gw2::picture::SetShape(settings_.aspect_ratio.Get())));
    gw2::picture::SetGlow(settings_.glow.Get());
    if (const auto hdr = REX_SETTINGS().Find("gpu.xenos.hdr"); hdr) hdr_ = (*hdr)->GetText() == "true";
    gw2::picture::SetHdrBlending(hdr_ ? settings_.hdr_blending.Get() : "");
    PlaceSaves();
    if (in_launcher_) updater_ = std::make_unique<gw2::Updater>(settings_.update_url.Get(), GW2_PORT_VERSION);
    account_ = std::make_unique<gw2::online::OnlineAccount>(user_, signed_in_, [this] { PlaceSaves(); });
    menu_ = std::make_unique<gw2::menu::GameMenu>(
        gw2::menu::GameMenu::Host{.ui = &GetUI(), .input = &GetInput(), .saves = user_, .logs = log_root.Get(), .settings = REX_PATHS().config_file.Get(),
                                  .updater = updater_.get(), .play = [this] { Prepare(); }, .quit = [this] { RequestShutdown(); }, .to_launcher = [this] { StartLauncher(); },
                                  .change_game = [this] { ChooseGame(); }, .updated = [this] { StartUpdated(); }, .closed = [] { gw2::menu::ReturnToGame(); },
                                  .frame_rate_changed = [this] { ApplyFrameRate(); },
                                  .watch = gw2::leaderboard::WatchFromCard,
                                  .achievements = [this] { return ListAchievements(); },
                                  .game_copy = [this] { return GameCopy(); }},
        *account_);
    ApplyFrameRate();
    gw2::pads::Configure(settings_.player_order.Get(), settings_.buttons.Get());
    if (in_launcher_) {
      if (!old_driver.empty()) menu_->ChooseDriver(old_driver);
      updater_->Look();
      CheckGame();
      RoundCorners(true);
      menu_->Open(gw2::menu::GameMenu::Place::kLauncher);
      return {};
    }
    if (const auto paths = CodePaths(); !gw2::LoadMadeGameCode(paths)) {
      if (!gw2::IsSupportedGame(paths.xex)) {
        return rex::Err(rex::ErrorCategory::kRuntime, "This is not the supported version of the game: " + GameCopy().string());
      }
      REXLOG_INFO("Game code: making it from {}", GameCopy().string());
      const auto result = gw2::BuildGameCode(paths, {});
      const std::string error =
          result.status == gw2::GameCodeStatus::kBuilt ? gw2::LoadGameModule(result.file) : result.detail;
      if (!error.empty()) return rex::Err(rex::ErrorCategory::kRuntime, "Game code: " + error);
    }
    if (online_) AddServerProgress(files_, folder_, signed_in_);
    ConnectSaves();
    return {};
  }

  // The SDK's list of achievements exists only while the game is loaded.
  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    unlock_guard_ = title.GetAchievementManager().RegisterNotificationCallback(
        [this](const rex::xam::AchievementEvent& event) {
          gw2::live::ProgressChanged();
          GetUI().PostTask([this, a = event.achievement] { gw2::ShowAchievement(GetUI(), menu_->Font(), a.label, a.description, AchievementPicture(a.id)); });
        });
    KeepAchievementList(ReadGame());
    if (const char* numbers = std::getenv("GW2_TEST_ACHIEVEMENT")) {
      std::istringstream list(numbers);
      const auto all = title.GetAchievementManager().ListAchievements();
      for (std::string number; std::getline(list, number, ',');) {
        for (const auto& a : all) {
          if (std::to_string(a.id) == number) gw2::ShowAchievement(GetUI(), menu_->Font(), a.label, a.description, AchievementPicture(a.id));
        }
      }
    }
    gw2::ShowFrameRate(GetUI(), menu_->Font(), settings_.show_frame_rate.Get());
    keys_guard_ = gw2::menu::ConnectGame(GetUI(), menu_->Font(), [this](gw2::menu::Icon page, const std::string& player) { menu_->Open(gw2::menu::GameMenu::Place::kGame, page, player); },
                                         [this] { StartLauncher(); });
    return {};
  }
  // The game has asked already. The SDK would offer to start it again.
  void OnTitleExit(rex::kernel::TitleExitReason reason) override {
    using enum rex::kernel::TitleExitReason;
    if (reason != kNormalExit && reason != kHardExit) return TitleApp::OnTitleExit(reason);
    RequestShutdown();
  }
  void OnTitleUnload(rex::kernel::TitleRuntime&) override {
    unlock_guard_ = {};
  }

  void OnShutdown() override {
    if (work_.joinable()) work_.join();
    if (menu_) menu_->SaveSettings();
    keys_guard_ = {};
  }

 private:
  std::filesystem::path GameCopy() { return GetTitleRuntime().GetTitlePaths().game_root.Get(); }

  gw2::GameCodePaths CodePaths() {
    return {rex::platform::GetExecutableFolder(), settings_.code_root.Get(), gw2::ReadGameExecutable(GameCopy())};
  }

  // -- After an update

  // The first start after 1.6: its settings and its game folder go on being used. Returns the graphics API, which can only
  // change for the next start.
  std::string TakeOldSettings() {
    std::error_code ec;
    if (std::filesystem::exists(REX_PATHS().config_file.Get(), ec)) return {};
    const auto take = [](const std::string& name, const std::string& value) {
      if (const auto set = REX_SETTINGS().SetText(rex::SettingLayer::kFile, name, value); !set) {
        REXLOG_WARN("Settings of 1.6: {} was not taken over: {}", name, set.error().message);
      }
    };
    auto old = gw2::ReadOldSettings(user_);
    const std::string driver = std::exchange(old["gpu.driver"], {});
    old.erase("gpu.driver");
    for (const auto& [name, value] : old) take(name, value);
    const auto game = user_.parent_path() / "game";
    const bool has_game = GameCopy().empty() && std::filesystem::exists(game / "default.xex", ec);
    if (has_game) {
      const std::u8string text = game.generic_u8string();
      take("title.game_root", {reinterpret_cast<const char*>(text.data()), text.size()});
    }
    if (old.empty() && !has_game) return driver;
    REXLOG_INFO("Settings of 1.6: {} taken over{}", old.size(), has_game ? ", and the game folder" : "");
    if (const auto saved = rex::app::SaveSettings(); !saved) REXLOG_WARN("The settings were not saved: {}", saved.error().message);
    return driver;
  }

  void StartLauncher() {
    const auto all = GetCommandLine().GetAll();
    std::vector<std::string> args(all.begin(), all.end());
    std::erase_if(args, [](const std::string& arg) { return arg.starts_with("--game.launcher"); });
    args.push_back("--game.launcher=true");
    REXLOG_INFO("Back to the launcher");
    StartAgain(std::move(args));
  }

  void StartUpdated() {
    const auto all = GetCommandLine().GetAll();
    REXLOG_INFO("Updater: starting the new version");
    StartAgain({all.begin(), all.end()});
  }

  // On Linux the same process becomes the new program. Steam ends a game together with the process it has started, and
  // would take a second one down with it.
  void StartAgain(std::vector<std::string> args) {
#if defined(_WIN32)
    rex::app::RequestRestart(std::move(args));
#else
    restart_args_ = std::move(args), start_again_ = true;
    RequestShutdown();
#endif
  }

  // -- The launcher

  // Windows 11 gives a window without a frame square corners unless it is asked.
  void RoundCorners([[maybe_unused]] bool round) {
#if defined(_WIN32)
    const auto window = GetUI().GetNativeWindow();
    const HMODULE library = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto set = library ? reinterpret_cast<HRESULT(WINAPI*)(HWND, DWORD, const void*, DWORD)>(GetProcAddress(library, "DwmSetWindowAttribute")) : nullptr;
    constexpr DWORD kCorners = 33;  // DWMWA_WINDOW_CORNER_PREFERENCE
    const int preference = round ? 2 : 0;
    if (window && set) set(HWND(window->window), kCorners, &preference, sizeof preference);
    constexpr DWORD kBorderColor = 34;  // DWMWA_BORDER_COLOR, 0x00bbggrr as ImGui's colors
    const COLORREF border = round ? gw2::menu::color::kEdge & 0xFFFFFF : 0xFFFFFFFF;  // the usual one
    if (window && set) set(HWND(window->window), kBorderColor, &border, sizeof border);
#endif
  }

  void CheckGame() {
    const std::string xex = ReadGame();
    menu_->game().failed = false;
    menu_->game().problem = GameCopy().empty() ? "Game files needed"
                            : xex.empty() ? "This is not an Xbox 360 game"
                            : !gw2::IsSupportedGame(xex) ? "This is not the supported version of the game" : "";
    if (menu_->game().problem.empty()) KeepAchievementList(xex);
  }
  std::string ReadGame() { return GameCopy().empty() ? std::string() : gw2::ReadGameExecutable(GameCopy()); }

  void ChooseGame() {
    const auto chosen = GetUI().ShowFileDialog({.title = "Select your Geometry Wars: Retro Evolved 2 package", .filters = {}, .default_location = GameCopy()});
    if (!chosen || chosen->empty()) return;
    std::filesystem::path copy = chosen->front();
    if (copy.filename() == "default.xex") copy = copy.parent_path();  // an extracted game
    const std::u8string text = copy.generic_u8string();
    if (const auto set = REX_SETTINGS().SetText(rex::SettingLayer::kRuntime, "title.game_root", {reinterpret_cast<const char*>(text.data()), text.size()}); !set) {
      REXLOG_WARN("Launcher: the game folder could not be set: {}", set.error().message);
      return;
    }
    if (const auto saved = rex::app::SaveSettings(); !saved) REXLOG_WARN("Launcher: the settings were not saved: {}", saved.error().message);
    CheckGame();
  }

  // The graphics start only once per process, so some settings need a new one.
  void RestartIntoGame() {
    const auto all = GetCommandLine().GetAll();
    std::vector<std::string> args(all.begin(), all.end());
    std::erase_if(args, [](const std::string& arg) { return arg.starts_with("--gpu.driver") || arg.starts_with("--gpu.resolution_scale") || arg.starts_with("--gpu.vulkan.device") ||
           arg.starts_with("--gpu.d3d12.adapter") || arg.starts_with("--gpu.xenos.") || arg.starts_with("--game.aspect_ratio") || arg.starts_with("--game.launcher"); });
    args.push_back("--game.launcher=false");
    REXLOG_INFO("Launcher: starting again with the changed settings");
    StartAgain(std::move(args));
  }

  // Play: makes the game code when there is none yet and asks the server for progress, while the launcher stays alive.
  void Prepare() {
    menu_->SaveSettings();
    auto& game = menu_->game();
    game.preparing = true, game.failed = false, game.progress = 0;
    if (work_.joinable()) work_.join();
    work_ = std::thread([this, paths = CodePaths(), restart = menu_->NeedsRestart()] {  // a new process asks the server itself
      std::string error;
      if (!gw2::LoadMadeGameCode(paths)) {
        REXLOG_INFO("Game code: making it from {}", GameCopy().string());
        const auto result = gw2::BuildGameCode(paths, [this](size_t done, size_t total) {
          const float part = total ? float(done) / float(total) : 0.0f;
          GetUI().PostTask([this, part] { menu_->game().progress = part; });
          return !rex::app::IsShutdownRequested();
        });
        error = result.status == gw2::GameCodeStatus::kBuilt ? gw2::LoadGameModule(result.file) : result.detail;
      }
      if (error.empty() && online_ && !restart) AddServerProgress(files_, folder_, signed_in_);
      GetUI().PostTask([this, error, restart] {
        menu_->game().preparing = false;
        if (!error.empty()) {
          REXLOG_ERROR("Game code: {}", error);
          menu_->game().failed = true;
          return;
        }
        if (restart) return RestartIntoGame();
        ConnectSaves();
        menu_->Close();
        RoundCorners(false);
        if (const auto set = GetUI().GetSettings().compact.Set(false); !set) REXLOG_WARN("Launcher: its window stays: {}", set.error().message);
        in_launcher_ = false;
      });
    });
  }

  void ApplyFrameRate() {
    double rate = settings_.frame_rate.Get();
    if (rate <= 0.0) {
      const auto displays = GetUI().GetDisplays();
      const auto wanted = size_t(GetUI().GetSettings().monitor.Get());  // counts from 1, 0 is the main display
      if (!displays.empty()) rate = displays[wanted && wanted <= displays.size() ? wanted - 1 : 0].refresh_rate;
    }
    // A frame limit of the system, such as the one of the Steam Deck: more pictures than it shows would be wasted.
    if (settings_.frame_rate.Get() <= 0 && shown_rate_ >= 20.0 && shown_rate_ < rate) rate = shown_rate_;
    if (rate < 20.0) rate = 60.0;
    const bool own_pace = !GetGraphics().GetSettings().vsync.Get();
    gw2::SetOwnPace(own_pace);
    // A display with G-Sync or FreeSync follows the pictures only below its own rate. Slow displays rarely have it.
    if (own_pace && settings_.frame_rate.Get() <= 0 && rate >= 100.0) rate -= rate * rate / 3600.0;
    // The game waits for the vblank of the emulated console before each present, so this sets the pace.
    const auto set = GetGraphics().GetSettings().vblank_rate.Set(rex::SettingLayer::kTitle, rate);
    if (!set) rate = GetGraphics().GetSettings().vblank_rate.Get();  // given by the user
    if (rate <= 0.0) rate = 60.0;
    gw2::SetPictureRate(rate);
    REXLOG_INFO("Aiming for {:.1f} pictures per second", rate);
  }

  // Looks twice a second whether the rate at which the display takes pictures has changed.
  void FollowDisplay() {
    const auto now = std::chrono::steady_clock::now();
    if (now < next_look_) return;
    next_look_ = now + std::chrono::milliseconds(500);
    const double shown = gw2::ShownRate();
    if (std::abs(shown - shown_rate_) < 0.01) return;
    shown_rate_ = shown;
    ApplyFrameRate();
  }

  // -- Achievements. The launcher shows them from a list and pictures that are read from the game once.

  std::filesystem::path AchievementList() const { return user_ / "launcher/achievement_list.txt"; }

  std::filesystem::path AchievementPicture(uint32_t id) const { return user_ / "launcher/achievements" / (std::to_string(id) + ".png"); }

  // Written again only when something is missing, because that takes a moment.
  void KeepAchievementList(const std::string& xex) {
    std::error_code ec;
    if (std::filesystem::exists(AchievementList(), ec) && std::filesystem::exists(AchievementPicture(1), ec)) return;
    std::filesystem::create_directories(user_ / "launcher", ec);
    if (!gw2::WriteAchievementList(xex, AchievementList(), user_ / "launcher/achievements")) REXLOG_WARN("Achievements: the game's list could not be read");
  }

  std::vector<gw2::menu::AchievementLine> ListAchievements() {
    const auto unlocked = gw2::ReadProgress(files_).achievements;
    std::vector<gw2::menu::AchievementLine> lines;
    std::ifstream in(AchievementList(), std::ios::binary);
    for (std::string line; std::getline(in, line);) {
      std::istringstream parts(line);
      std::string id, name, locked, open;
      std::getline(parts, id, '\t'), std::getline(parts, name, '\t'), std::getline(parts, locked, '\t'), std::getline(parts, open);
      const auto found = unlocked.find(uint32_t(std::strtoul(id.c_str(), nullptr, 10)));
      const bool has = found != unlocked.end();
      lines.push_back({name, has || locked.empty() ? open : locked, AchievementPicture(uint32_t(std::strtoul(id.c_str(), nullptr, 10))), has ? found->second : 0});
    }
    std::ranges::stable_partition(lines, [](const auto& line) { return line.unlocked_at != 0; });
    return lines;
  }

  // -- Saves

  // Puts the saves of the account that is signed in in place. Runs at the start and after signing in or out.
  void PlaceSaves() {
    signed_in_ = gw2::ReadSignedInAccount(user_);
    if (!settings_.online_name.Get().empty()) signed_in_.name = settings_.online_name.Get();
    if (signed_in_.url.empty() || settings_.online_url.Get() != GW2_ONLINE_URL) signed_in_.url = settings_.online_url.Get();
    // Every account has its own files. They go by the name: it never changes, while each sign-in gives a new key.
    folder_ = gw2::kNoAccount;
    if (!signed_in_.key.empty()) {
      if (const std::string folder = gw2::AccountFolder(signed_in_.name); !folder.empty()) {
        folder_ = folder;
      } else {
        REXLOG_ERROR("Online: the name of the account is missing or not usable, playing offline");
        signed_in_.key.clear();
      }
    }
    files_ = {user_ / "accounts", user_ / "584108FF/profile" / profile_.GetName() / "63E83FFF",
              user_ / "achievements/584108FF.toml", user_ / "scores.txt"};
    const bool own_saves = gw2::ImportOldSaves(user_, files_) && gw2::UseAccount(files_, folder_);
    if (!own_saves) REXLOG_ERROR("Online: the saves of the account could not be put in place, playing offline");
    online_ = own_saves && !signed_in_.key.empty();
  }

  // Connects the game to the saves and, with an account, to the server.
  void ConnectSaves() {
    const std::string own = online_ ? signed_in_.name : settings_.player_1_name.Get().empty() ? "Player 1" : settings_.player_1_name.Get();
    gw2::names::Configure({own, settings_.player_2_name.Get(), settings_.player_3_name.Get(), settings_.player_4_name.Get()});
    gw2::live::Install(files_.scores, profile_.GetXUID(), own.empty() ? profile_.GetName() : own);
    if (!online_) return;
    gw2::live::ConfigureOnline({signed_in_.url, signed_in_.key, signed_in_.name, files_.accounts / folder_ / "replays",
                                [files = files_] { return gw2::ReadProgress(files); },
                                [file = gw2::ProgressFile(files_, folder_)](const gw2::AccountProgress& merged) {
                                  gw2::WriteProgressFile(file, merged);
                                },
                                [this](gw2::online::ReplayRefusal reason) {
                                  GetUI().PostTask([this, reason] { gw2::ShowScoreNotice(GetUI(), menu_->Font(), reason); });
                                }});
  }

  // What other devices reached. The first time, this waits for the server's answer; later the last one is here already,
  // and a new one comes in while the game runs.
  void AddServerProgress(const gw2::SaveFiles& files, const std::string& account,
                         const gw2::SignedInAccount& signed_in) {
    const auto file = gw2::ProgressFile(files, account);
    if (const auto known = gw2::ReadProgressFile(file)) {
      if (!gw2::AddToSave(files, *known)) REXLOG_WARN("Online: the server's progress could not be added to the save");
      return;
    }
    const std::string url = gw2::online::NormalizeBaseUrl(signed_in.url);
    if (url.empty()) return;
    const auto transport = gw2::online::MakeSystemTransport();
    const auto answer = gw2::online::SyncProgress(*transport, url, signed_in.key, gw2::ReadProgress(files));
    if (!answer.ok()) {
      REXLOG_WARN("Online: no progress from the server ({})", answer.message);
      return;
    }
    std::map<uint32_t, int64_t> scores;
    const auto boards = gw2::online::FetchBoards(*transport, url, signed_in.key, {});
    if (boards.kind == gw2::online::FetchKind::kUpdated && boards.snapshot) {
      for (const auto& [view, board] : boards.snapshot->views) {
        if (board.mine) scores[view] = board.mine->score;
      }
    }
    if (gw2::AddToSave(files, answer.progress, scores)) gw2::WriteProgressFile(file, answer.progress);
    REXLOG_INFO("Online: progress of the account loaded, {} achievement(s)", answer.progress.achievements.size());
  }

  rex::ScopeGuard unlock_guard_, keys_guard_;
  GameSettings settings_;
  const rex::xam::UserProfile profile_;  // the SDK knows one player with a fixed id and name
  std::filesystem::path user_;
  gw2::SignedInAccount signed_in_;
  gw2::SaveFiles files_;
  std::string folder_;  // of the account that plays, in files_.accounts
  std::unique_ptr<gw2::Updater> updater_;
  std::vector<std::string> restart_args_;
  bool online_ = false, in_launcher_ = false, direct_ = false, start_again_ = false;
  bool hdr_ = false;  // as it was at the start
  double shown_rate_ = 0.0;
  std::chrono::steady_clock::time_point next_look_{};
  std::unique_ptr<gw2::online::OnlineAccount> account_;
  std::unique_ptr<gw2::menu::GameMenu> menu_;
  std::thread work_;
};

namespace {
int StartVectorEvolved(VectorEvolvedApp& app, const rex::CLIArgList& args) { return app.Main(args); }
}  // namespace

REX_TITLE_APP_MAIN(VectorEvolvedApp, StartVectorEvolved)
