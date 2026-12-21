#pragma once

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/runtime.h>
#include <rex/system/gpu_plugin.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/overlay/debug_overlay.h>
#include <rex/ui/windowed_app_context.h>
#include <rex/version.h>

#include "active_log.h"
#include "diagnostics.h"
#include "frame_counter.h"
#include "game_code.h"
#include "game_files.h"
#include "game_module.h"
#include "graphics_api.h"
#include "graphics_fallback.h"
#include "guest_functions.h"
#include "input_summary.h"
#include "launcher.h"
#include "launcher_cvars.h"
#include "launcher_platform.h"
#include "launcher_settings.h"
#include "live_fix.h"
#include "profile_name.h"
#include "account_data.h"
#include "account_sync.h"
#include "save_restore.h"
#include "replay_round.h"
#include "profile_sync.h"
#include "log_filter.h"
#include "log_path.h"
#include "options_menu.h"
#include "options_menu_rules.h"
#include "rumble.h"
#include "session_log.h"
#include "system_info.h"
#include "user_data.h"
#include "window_host.h"

inline rex::ui::FrameStats DebugOverlayFrameStats() {
  const gw2::GuestFrameStats stats = gw2::GetGuestFrameStats();
  return {stats.frame_time_ms, stats.fps, stats.frame_count};
}

class GeometryWarsRetroEvolved2App : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    gw2::SetApplicationId();
    gw2::InstallGuestFunctionTable(gw2::GameImage().func_mappings);
    return std::unique_ptr<GeometryWarsRetroEvolved2App>(
        new GeometryWarsRetroEvolved2App(ctx, "geometry_wars_retro_evolved_2", gw2::GameImage()));
  }

 protected:
  void OnConfigurePaths(rex::PathConfig& paths) override {
    if (const auto inherited = gw2::TakeInheritedSessionLog()) {
      rex::cvar::SetFlagFromCommandLine("log_file", gw2::Utf8(*inherited));
      gw2::InstallCrashReports();
    }
    const std::filesystem::path port_folder = gw2::PortFolder();
    if (paths.game_data_root.empty()) {
      paths.game_data_root = port_folder / "game";
    }
    shipped_config_ = paths.config_path;
    ChooseUserData(paths, port_folder);
    // ReXGlue writes its logs beside the executable, which is read-only inside an AppImage.
    const bool appimage = port_folder != rex::filesystem::GetExecutableFolder();
    if (appimage && rex::cvar::GetFlagByName("log_file").empty()) {
      const std::filesystem::path logs = gw2::LogsFolder(port_folder, paths.user_data_root, {}, appimage);
      if (const std::filesystem::path file = gw2::NextLogFile(logs, "geometry_wars_retro_evolved_2");
          !file.empty()) {
        rex::cvar::SetFlagByName("log_file", gw2::Utf8(file));
      }
    }
  }

  bool SetupPresentation() override {
    if (rex::ReXApp::SetupPresentation()) {
      return true;
    }
    REXLOG_WARN("Graphics unavailable; opening the launcher without graphics");
    gw2::RunLauncherWithoutGraphics(
        gw2::DescribeGameFilesWithoutGraphics(game_data_root(), gw2::CheckGameFiles(game_data_root()).state));
    return false;
  }

  void OnPostInitLogging() override {
    gw2::InitializeProcessUptime();
    gw2::InstallCrashReports();
    const gw2::UserDataMessage message = gw2::DescribeUserData(user_data_);
    if (message.warning) {
      REXLOG_WARN("{}", message.text);
    } else {
      REXLOG_INFO("{}", message.text);
    }
    gw2::LoadPlayerSettings(gw2::LauncherSettingsPath(user_data_root()));
    gw2::ApplyHdrPeakDefault(cvars_);
    gw2::ApplyDetailedLogging();
    gw2::InstallSessionLogCleanup();
    gw2::RemoveDiscardedSessionLogs();
    const gw2::ApplicationIdentity identity{
        .product = "Geometry Wars: Retro Evolved 2",
        .version = GW2_PORT_VERSION,
        .build_config = gw2::BuildConfigurationName(),
        .architecture = gw2::ArchitectureName(),
        .sdk = REXGLUE_VERSION_STRING,
        .backend = gw2::GraphicsBackendName(),
    };
    REXLOG_INFO("{}", gw2::FormatApplicationVersion(identity));
    REXLOG_INFO("{}", gw2::FormatBuildIdentity(identity));
    gw2::ApplyGraphicsAdapter();
    gw2::ApplyAspectRatio();
    gw2::ApplyTearingPolicy();
  }

  // The requested window is recorded before the display fit caps it, so a size the player saved is not reported as
  // changed.
  void OnPreSetup(rex::RuntimeConfig& config) override {
#if defined(_WIN32)
    // The SDK would load the plugin with any backend, which on Windows is Direct3D 12. A plugin that fails here is
    // loaded by the SDK the usual way.
    if (!config.graphics && !config.gpu_plugin.empty()) {
      const std::string_view backend = gw2::GraphicsApiBackend(gw2::ChosenGraphicsApi());
      config.graphics = rex::system::LoadGpuPlugin(config.gpu_plugin, backend);
      REXLOG_INFO("Graphics API: {}", backend);
    }
#else
    (void)config;
#endif
    settings_ =std::make_unique<gw2::GameSettings>(cvars_, gw2::LauncherSettingsPath(user_data_root()),
                                                    shipped_config_);
    settings_->Capture();
    settings_->MarkWindowCreated();
    gw2::SettleStartupCvars();
    SetGuestFrameStats(DebugOverlayFrameStats);
    PlaceLauncherWindow();
  }

  // The window is shown inside Open(), so a saved placement has to be in effect before it is created. The SDK opens
  // it fullscreen from the `fullscreen` cvar, which carries the launcher's own choice until Play applies Display mode.
  void PlaceLauncherWindow() {
    const bool game_ready = GameReady(game_data_root(), user_data_root());
    if (!gw2::LauncherWanted(game_ready, gw2::ShowLauncherSetting(*settings_), gw2::ShiftHeld(),
                             REXCVAR_GET(gw2_skip_launcher))) {
      return;
    }
    const gw2::WindowPlacement saved = gw2::ReadPlacement(*settings_);
    rex::cvar::SetFlagByName(gw2::kFullscreenKey, saved.fullscreen ? "true" : "false");
    gw2::InstallPreShowPlacement(gw2::PlanPreShow(saved, gw2::WorkAreas()), saved);
    KeepLauncherInSdr();
  }

  // The HDR choice is for the game only. The presenter reads hdr_output once and builds the swap chain for it, and
  // the launcher shares that window, so with HDR on the launcher itself would be shown in HDR. The launcher starts
  // with HDR off; the setting stays chosen in the launcher (read before this), and PLAY then sees a changed
  // restart-only cvar and restarts the game once with the saved HDR (the new process skips the launcher).
  void KeepLauncherInSdr() {
    if (rex::cvar::GetFlagByName(gw2::kHdrKey) != "true") {
      return;
    }
    rex::cvar::SetFlagByName(gw2::kHdrKey, "false");
    rex::cvar::ClearPendingRestartFlags();
    hdr_held_back_ = true;
    REXLOG_INFO("HDR output is held back while the launcher is open; the game restarts with it on Play");
  }

  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    if (drawer) {
      gw2::CreateFrameCounter(drawer);
      gw2::CreateCursorSync(drawer);
    }
  }

  void OnConfigureFonts(ImFontAtlas* atlas) override {
    // The in-game menu's text size on the chosen screen when the window fills it.
    const gw2::MonitorInfo monitor =
        gw2::MonitorForSetting(settings_ ? settings_->GetInt(gw2::kMonitorKey, 1) : 1);
    const float menu_size =
        gw2::OptionsMenuFontSize(float(monitor.height) / (monitor.scale > 0.0f ? monitor.scale : 1.0f));
    gw2::LoadLauncherFonts(atlas, window() ? float(window()->GetDpi()) / float(window()->GetMediumDpi()) : 1.0f,
                           menu_size);
  }

  void OnDpiScaleChanged(float scale) override {
    gw2::UpdateLauncherFonts(imgui_drawer(), immediate_drawer(), scale);
  }

  // Missing or invalid game files, or game code not made yet, open the launcher before the runtime exists: it installs
  // the files and makes the code, which the runtime needs.
  // Valid files open it after the runtime is built, so the Achievements page reads the game's own achievement data.
  std::optional<rex::PathConfig> OnFinalizePaths(const rex::PathConfig& defaults,
                                                 std::function<void(rex::PathConfig)> resume) override {
    gw2::AttachWindowHost(window(), app_context(), [this] { ToggleWindowMode(); },
                          [this] { return !launcher_open_; }, [this] { return CursorUiActive(); });
    gw2::ApplyWindowIcon();
    settings_->CaptureLateRegistered();
    gw2::ApplyMultisampling(cvars_);
    REXLOG_INFO("Multisampling: {}", REXCVAR_GET(gw2_msaa_compatibility) ? "4x MSAA (Compatibility)" : "2x MSAA");
    // Before the runtime builds the render target cache, which reads the path once; the launcher may open after it.
    if (gw2::ApplyInternalRenderPath(cvars_)) {
      REXLOG_INFO("Internal render resolution: using D3D12 host render targets");
    }
    gw2::ApplyPlayerNames(cvars_);
    const bool game_ready = GameReady(defaults.game_data_root, defaults.user_data_root);
    const bool show = gw2::LauncherWanted(game_ready, gw2::ShowLauncherSetting(*settings_), gw2::ShiftHeld(),
                                          gw2::TakeSkipLauncher());
    if (hdr_held_back_ && (!show || !imgui_drawer())) {
      // The launcher turned out not to open (for example Shift was released): the game must not run without HDR.
      if (RestartInNewWindow()) {
        return std::nullopt;
      }
    }
    if (!show || !imgui_drawer()) {
      return defaults;
    }
    if (game_ready) {
      show_launcher_after_runtime_ = true;
      return defaults;
    }
    launcher_open_ = true;
    const std::filesystem::path logs_dir = LogsDirectory(defaults.user_data_root);
    gw2::ShowLauncher(imgui_drawer(),
                      {defaults.game_data_root, defaults.user_data_root, logs_dir, user_data_.outcome,
                       immediate_drawer(), GameCode(defaults.game_data_root, defaults.user_data_root)},
                      *settings_, {},
                      {.play = [this, resume, defaults] {
                         launcher_open_ = false;
                         app_context().CallInUIThreadDeferred([resume, defaults] {
                           gw2::ApplyDetailedLogging();
                           resume(defaults);
                         });
                       },
                       .restart = [this] { return RestartInNewWindow(); },
                       .quit = [this] {
                         launcher_open_ = false;
                         QuitFromLauncher();
                       },
                       .window_handle = [this] { return window() ? window()->GetNativeWindowHandle() : nullptr; },
                       .window_fullscreen = [this] { return window() && window()->IsFullscreen(); },
                       .set_window_fullscreen = [this](bool on) { if (window()) window()->SetFullscreen(on); },
                       .window = window()});
    return std::nullopt;
  }

  void LaunchModule() override {
    if (!show_launcher_after_runtime_) {
      StartGame();
      return;
    }
    show_launcher_after_runtime_ = false;
    launcher_open_ = true;
    gw2::ShowLauncher(imgui_drawer(),
                      {game_data_root(), user_data_root(), LogsDirectory(user_data_root()), user_data_.outcome,
                       immediate_drawer(), GameCode(game_data_root(), user_data_root())},
                      *settings_, {runtime(), immediate_drawer(), &achievements()},
                      {.play = [this] {
                         launcher_open_ = false;
                         gw2::ApplyDetailedLogging();
                         StartGame();
                       },
                       .restart = [this] { return RestartInNewWindow(); },
                       .quit = [this] {
                         launcher_open_ = false;
                         QuitFromLauncher();
                       },
                       .window_handle = [this] { return window() ? window()->GetNativeWindowHandle() : nullptr; },
                       .window_fullscreen = [this] { return window() && window()->IsFullscreen(); },
                       .set_window_fullscreen = [this](bool on) { if (window()) window()->SetFullscreen(on); },
                       .account_saves = {.open = [this] { return OpenAccountSave(); },
                                         .add = [this](const gw2::AccountDownload& save) { return AddToSave(save); },
                                         .restore = [this](const gw2::AccountDownload& save) { return RestoreSave(save); }},
                       .window = window()});
  }

  void OnPostSetup() override {
    auto* kernel = runtime()->kernel_state();
    const auto* profile = kernel ? kernel->user_profile() : nullptr;
    if (!profile) return;
    UseAccountSaves(kernel);
    gw2::live::Install({
        .stats_file = StatsFileForAccount(kernel),
        .user = {profile->xuid(), profile->name()},
        .bridge = {
            .open_achievements = [] { gw2::OpenOptionsMenuOnAchievements(); },
            .toggle_options = [] { gw2::ToggleOptionsMenu(); },
        },
    });
  }

  void OnShutdown() override {
    // ReXApp destroys the window before the runtime; the input drivers must detach while it still exists. The
    // runtime's own Shutdown call later finds nothing left to release.
    if (auto* input = runtime() ? runtime()->input_system() : nullptr) {
      gw2::rumble::Shutdown(input);
      input->Shutdown();
    }
    gw2::DetachOptionsMenu();
    gw2::DetachWindowHost();
    REXLOG_INFO("Execution complete: clean exit, uptime {}", gw2::ProcessUptimeText());
  }

  // Window close is a hard exit: the base TerminateTitle would wait on guest threads that are still running guest
  // code. Those threads may still log, so logging is not shut down here.
  void OnClosing(rex::ui::UIEvent&) override {
    REXLOG_INFO("Window closing, hard-exiting process.");
    gw2::DiscardSessionLogBeforeHardExit();
    rex::FlushLogging();
    std::_Exit(0);
  }

  // F7 opens the options menu on the same page as the game's Achievements item. ReXApp gets no overlay to own.
  std::unique_ptr<rex::ui::ImGuiDialog> CreateAchievementsOverlay() override {
    if (!launcher_open_) {
      gw2::ToggleAchievementsPage();
    }
    return nullptr;
  }

 private:
  // XN_SYS_UI: the Xbox 360 guide's notification, broadcast while the Options menu is open so the game pauses.
  static constexpr uint32_t kXNotificationSystemUI = 0x9;

  static gw2::GameCodePaths GameCode(const std::filesystem::path& game_dir, const std::filesystem::path& user_data) {
    return {rex::filesystem::GetExecutableFolder(), user_data / "game_code", game_dir / "default.xex"};
  }

  // The game files are valid and the code made from them is loaded.
  static bool GameReady(const std::filesystem::path& game_dir, const std::filesystem::path& user_data) {
    if (gw2::CheckGameFiles(game_dir).state != gw2::GameFileState::kValid) {
      return false;
    }
    return gw2::GameModuleLoaded() || gw2::LoadMadeGameCode(GameCode(game_dir, user_data));
  }

  std::filesystem::path LogsDirectory(const std::filesystem::path& user_data) const {
    const std::filesystem::path port_folder = gw2::PortFolder();
    return gw2::LogsFolder(port_folder, user_data, gw2::ActiveLogFile(),
                           port_folder != rex::filesystem::GetExecutableFolder());
  }

  // The cache folder ReXGlue derived from the system root follows the user data root unless it was set explicitly.
  void ChooseUserData(rex::PathConfig& paths, const std::filesystem::path& port_folder) {
    user_data_ = gw2::SelectUserData({port_folder, paths.user_data_root, !REXCVAR_GET(user_data_root).empty()});
    if (user_data_.root == paths.user_data_root) {
      return;
    }
    paths.user_data_root = user_data_.root;
    if (REXCVAR_GET(cache_root).empty()) {
      paths.cache_root = user_data_.root / "cache";
    }
  }

  void StartGame() {
    const int monitor = std::atoi(rex::cvar::GetFlagByName(gw2::kMonitorKey).c_str());
    gw2::StartupWindowInfo startup_window;
    startup_window.fullscreen = window() != nullptr && window()->IsFullscreen();
    const int window_width = std::atoi(rex::cvar::GetFlagByName(gw2::kWindowWidthKey).c_str());
    const int window_height = std::atoi(rex::cvar::GetFlagByName(gw2::kWindowHeightKey).c_str());
    startup_window.selected_width = settings_ ? settings_->GetInt(gw2::kWindowWidthKey, window_width) : window_width;
    startup_window.selected_height = settings_ ? settings_->GetInt(gw2::kWindowHeightKey, window_height) : window_height;
    startup_window.configured_width = window() != nullptr ? int(window()->GetDesiredLogicalWidth()) : window_width;
    startup_window.configured_height = window() != nullptr ? int(window()->GetDesiredLogicalHeight()) : window_height;
    const gw2::WindowSize drawable = gw2::CurrentDrawableSize(window());
    startup_window.output_width = drawable.width;
    startup_window.output_height = drawable.height;
    startup_window.controller = gw2::ControllerSummary();
    gw2::LogStartupDiagnostics(gw2::MonitorForSetting(monitor), monitor, game_data_root(), startup_window);
    // The launcher may have signed in, switched or renamed the account since OnPostSetup.
    if (auto* kernel = runtime() ? runtime()->kernel_state() : nullptr) {
      UseAccountSaves(kernel);
      gw2::live::ReloadStats(StatsFileForAccount(kernel));
    }
    std::filesystem::path replay_dir;
    if (const std::string account = ActiveAccount(); !account.empty() && runtime() && runtime()->kernel_state()) {
      replay_dir = gw2::AccountReplayDir(LiveDir(runtime()->kernel_state()), account);
    }
    gw2::live::OnlineParams online{settings_->Get(gw2::kOnlineUrlKey, gw2::kDefaultOnlineUrl),
                                   settings_->Get(gw2::kOnlineTokenKey), settings_->Get(gw2::kOnlineNameKey), replay_dir};
    if (!replay_dir.empty()) {
      CatchUpWithServer(online);
      const auto live_dir = LiveDir(runtime()->kernel_state());
      const std::string account = ActiveAccount();
      online.progress = [profile = ProfileFile(live_dir, account), manager = &achievements()] {
        return ReadProgress(profile, *manager);
      };
      online.progress_merged = [cache = ProgressFile(live_dir, account)](const gw2::AccountProgress& merged) {
        gw2::WriteProgressFile(cache, merged);
      };
      achievements().RegisterUnlockCallback([](const rex::system::AchievementEvent&) { gw2::live::ProgressChanged(); });
    }
    gw2::live::ConfigureOnline(online);
    ShowOnlineNameInGame();
    InstallOptionsMenu();
    ReXApp::LaunchModule();
  }

  // The signed-in online account's name, empty when playing offline (or when the name cannot be a folder).
  std::string ActiveAccount() const {
    const std::string name = settings_->Get(gw2::kOnlineNameKey);
    if (name.empty() || settings_->Get(gw2::kOnlineTokenKey).empty() || !gw2::AccountNameIsSafe(name)) return {};
    return name;
  }

  std::filesystem::path LiveDir(rex::system::KernelState* kernel) const {
    return gw2::StatsFilePath(std::filesystem::absolute(user_data_root()), kernel->title_id()).parent_path();
  }

  // Scores and progress belong to the account that played them. The first account takes over the installation's
  // existing data, every later account starts empty. Runs once per account, before the stats file is loaded and before
  // the game reads its profile.
  void PrepareAccountData(rex::system::KernelState* kernel) {
    if (!kernel) return;
    const std::string account = ActiveAccount();
    if (account.empty() || account == prepared_account_) return;
    prepared_account_ = account;
    const auto live_dir = LiveDir(kernel);
    const auto claim = gw2::ClaimInstallationData(live_dir, live_dir.parent_path() / "profile", account);
    first_account_ = claim.first_account;
    if (claim.took_over_now) {
      REXLOG_INFO("Online: \"{}\" is the first account here and took over the existing scores and progress ({} progress file(s))",
                  account, claim.progress_files);
    } else if (!claim.first_account) {
      REXLOG_INFO("Online: \"{}\" is not the first account here, it starts with its own empty scores and progress", account);
    }
  }

  // Prepares the active account's data and records replays into it; without an account nothing is recorded.
  void UseAccountSaves(rex::system::KernelState* kernel) {
    PrepareAccountData(kernel);
    const std::string account = ActiveAccount();
    gw2::replay::ConfigureSave(account.empty() ? std::filesystem::path()
                                               : gw2::AccountReplayDir(LiveDir(kernel), account));
    UseAccountAchievements(kernel);
  }

  // Achievements belong to the account like the scores. The runtime loaded the installation's own file, which stays the
  // one for playing without an account.
  void UseAccountAchievements(rex::system::KernelState* kernel) {
    char name[16];
    std::snprintf(name, sizeof(name), "%08X.toml", kernel->title_id());
    const auto shared = std::filesystem::absolute(user_data_root()) / "achievements" / name;
    const std::string account = ActiveAccount();
    std::filesystem::path file = shared;
    if (!account.empty()) {
      file = LiveDir(kernel) / "accounts" / account / "achievements.toml";
      if (gw2::PrepareAccountAchievements(file, shared, first_account_).empty()) {
        REXLOG_WARN("Online: the achievements of \"{}\" could not be stored in {}", account, gw2::Utf8(file));
      }
    }
    if (file == achievements_file_ || (achievements_file_.empty() && account.empty())) return;
    achievements_file_ = file;
    achievements().SetUnlockSavePath(file);
    achievements().LoadUnlockState();
  }

  static std::filesystem::path ProfileFile(const std::filesystem::path& live_dir, const std::string& account) {
    return live_dir.parent_path() / "profile" / account / "63E83FFF";
  }
  static std::filesystem::path ProgressFile(const std::filesystem::path& live_dir, const std::string& account) {
    return live_dir / "accounts" / account / "progress.json";
  }

  // The account's progress on this PC. Also called on the upload thread while the game runs.
  static gw2::AccountProgress ReadProgress(const std::filesystem::path& profile_file,
                                           const rex::system::AchievementManager& manager) {
    gw2::AccountProgress progress;
    if (const auto profile = gw2::ReadGameProfile(profile_file)) progress = gw2::ProgressOf(*profile);
    for (const auto& info : manager.ListAchievements()) {
      if (!manager.IsUnlocked(info.id)) continue;
      progress.achievements[info.id] = std::max<uint64_t>(gw2::UnixFromFileTime(manager.GetUnlockTime(info.id)), 1);
    }
    return progress;
  }

  std::optional<gw2::AccountSaves::Local> OpenAccountSave() {
    auto* kernel = runtime() ? runtime()->kernel_state() : nullptr;
    if (!kernel) return std::nullopt;
    UseAccountSaves(kernel);
    const std::string account = ActiveAccount();
    if (account.empty()) return std::nullopt;
    const auto live_dir = LiveDir(kernel);
    return gw2::AccountSaves::Local{ReadProgress(ProfileFile(live_dir, account), achievements()),
                                    !gw2::ReadProgressFile(ProgressFile(live_dir, account)).has_value()};
  }

  void AddAchievements(const gw2::AccountProgress& save) {
    gw2::AccountProgress mine = ReadProgress({}, achievements());
    if (!gw2::MergeProgress(mine, {.achievements = save.achievements})) return;
    if (!gw2::WriteAchievements(achievements_file_, mine.achievements)) {
      REXLOG_WARN("Online: the achievements could not be written to {}", gw2::Utf8(achievements_file_));
      return;
    }
    achievements().SetUnlockSavePath(achievements_file_);
    achievements().LoadUnlockState();
  }

  // Adds what the server knows and this PC does not. Before the game starts, because it reads its profile then.
  bool AddToSave(const gw2::AccountDownload& save) {
    auto* kernel = runtime() ? runtime()->kernel_state() : nullptr;
    const auto* profile = kernel ? kernel->user_profile() : nullptr;
    const std::string account = ActiveAccount();
    if (!profile || account.empty()) return false;
    const auto live_dir = LiveDir(kernel);
    gw2::GameProfile from_scores = gw2::DefaultGameProfile();
    gw2::UnlockFromScores(from_scores, save.scores);
    gw2::AccountProgress all = gw2::ProgressOf(from_scores);
    gw2::MergeProgress(all, save.progress);
    if (!gw2::AddProgressToFile(ProfileFile(live_dir, account), all)) {
      REXLOG_WARN("Online: the server's progress of \"{}\" could not be added to the save", account);
      return false;
    }
    AddAchievements(save.progress);
    if (!save.scores.empty()) {
      const auto file = gw2::AccountStatsFile(live_dir, account);
      gw2::LocalStats stats(file);
      stats.Load();
      for (const auto& [view, score] : save.scores) stats.Record(profile->xuid(), view, score);
      gw2::live::ReloadStats(file);
    }
    if (save.complete) gw2::WriteProgressFile(ProgressFile(live_dir, account), save.progress);
    return true;
  }

  // Right before the game starts: adds the server's last answer, which may hold what another device sent. An account
  // that never got one on this PC (signed in before the game files were there, or the launcher was skipped) asks now,
  // with a short wait; without a connection the game starts with what is here.
  void CatchUpWithServer(const gw2::live::OnlineParams& online) {
    const auto local = OpenAccountSave();
    if (!local) return;
    if (!local->first_time) {
      const auto known = gw2::ReadProgressFile(ProgressFile(LiveDir(runtime()->kernel_state()), ActiveAccount()));
      if (known) AddToSave({.progress = *known});
      return;
    }
    const std::string url = gw2::online::NormalizeBaseUrl(online.url);
    if (url.empty()) return;
    struct ShortWait final : gw2::online::HttpTransport {
      std::unique_ptr<gw2::online::HttpTransport> inner = gw2::online::MakeSystemTransport();
      gw2::online::HttpResponse Send(const gw2::online::HttpRequest& request) override {
        gw2::online::HttpRequest quick = request;
        quick.timeout_ms = 3000;
        return inner->Send(quick);
      }
    } transport;
    const auto save = gw2::DownloadAccount(transport, url, online.token, local->progress, true);
    if (save.complete || save.boards) AddToSave(save);
    REXLOG_INFO("Online: first start of this account here, the server's save was {}",
                save.complete ? "added" : save.boards ? "rebuilt from the scores" : "not reached (" + save.message + ")");
  }

  std::filesystem::path StatsFileForAccount(rex::system::KernelState* kernel) const {
    const std::string account = ActiveAccount();
    if (account.empty()) return gw2::StatsFilePath(std::filesystem::absolute(user_data_root()), kernel->title_id());
    return gw2::AccountStatsFile(LiveDir(kernel), account);
  }

  // "Restore from server" on the launcher's Online page. The game has not started yet, so it reads the restored
  // profile; the stats are already loaded and are read again.
  bool RestoreSave(const gw2::AccountDownload& save) {
    auto* kernel = runtime() ? runtime()->kernel_state() : nullptr;
    const auto* profile = kernel ? kernel->user_profile() : nullptr;
    const std::string account = ActiveAccount();
    if (!profile || account.empty()) return false;
    const auto live_dir = LiveDir(kernel);
    const auto profile_root = live_dir.parent_path() / "profile";
    // An account that signed in just now takes over the installation's data first, so that is not lost either.
    gw2::ClaimInstallationData(live_dir, profile_root, account);
    const auto stats = gw2::AccountStatsFile(live_dir, account);
    if (!gw2::RestoreSave({stats, ProfileFile(live_dir, account), stats.parent_path()}, profile->xuid(), save.scores,
                          save.progress)) {
      REXLOG_WARN("Online: the save of \"{}\" could not be restored from the server", account);
      return false;
    }
    AddAchievements(save.progress);
    if (save.complete) gw2::WriteProgressFile(ProgressFile(live_dir, account), save.progress);
    gw2::live::ReloadStats(stats);
    REXLOG_INFO("Online: restored {} score(s) of \"{}\" from the server", save.scores.size(), account);
    return true;
  }

  std::string prepared_account_;
  bool first_account_ = false;  // prepared_account_ took over what the installation had
  std::filesystem::path achievements_file_;  // empty: the runtime's own

  // The game shows the profile's name under the menus. The profile is the runtime's fixed "User"; with an online
  // account its name becomes the online name.
  void ShowOnlineNameInGame() {
    const std::string name = settings_->Get(gw2::kOnlineNameKey);
    if (name.empty() || settings_->Get(gw2::kOnlineTokenKey).empty()) {
      return;
    }
    auto* kernel = runtime() ? runtime()->kernel_state() : nullptr;
    const auto* profile = kernel ? kernel->user_profile() : nullptr;
    // The runtime keeps the game's progress in a folder named after the profile, so each account has its own.
    // The first account to sign in takes over what this installation already had (see account_data.h).
    if (kernel) PrepareAccountData(kernel);
    if (!gw2::SetProfileName(profile, name)) {
      REXLOG_WARN("Online: the game's profile name could not be changed to \"{}\"", name);
    }
    // The name the game shows for player 1 is the runtime's local_player_1_name (SDK patch 0054), which the launcher
    // fills from the Player 1 name setting. With an online account the online name is shown instead.
    rex::cvar::SetFlagByName("local_player_1_name", name);
  }

  void InstallOptionsMenu() {
    if (!window() || !imgui_drawer()) {
      return;
    }
    gw2::SetOptionsMenuPoster(
        [this](std::function<void()> work) { app_context().CallInUIThreadDeferred(std::move(work)); });
    gw2::AttachOptionsMenu(
        window(), imgui_drawer(),
        {.settings = settings_.get(),
         .can_open = [] { return gw2::replay::OptionsMenuAllowed(); },
         .set_system_ui = [this](bool open) {
           if (auto* kernel = runtime() ? runtime()->kernel_state() : nullptr) {
             kernel->BroadcastNotification(kXNotificationSystemUI, open ? 1 : 0);
           }
         },
         .set_fullscreen = [this](bool fullscreen) {
           if (window()) {
             window()->SetFullscreen(fullscreen);
           }
           cvars_.Assign(gw2::kFullscreenKey, fullscreen ? "true" : "false");
         },
         .restart = [this] { return RestartInNewWindow(); },
         .achievements = &achievements(),
         .immediate_drawer = immediate_drawer(),
         .runtime = runtime()});
    // Replaces ReXApp's own callback, which the menu's version repeats.
    if (auto* input = static_cast<rex::input::InputSystem*>(runtime()->input_system())) {
      input->SetActiveCallback(gw2::GameInputActive);
    }
  }

  bool CursorUiActive() const {
    return launcher_open_ || gw2::OptionsMenuOpen();
  }

  // Quit, and the end of the old process after a self-update. On Linux the full teardown from the launcher made the
  // GPU read unmapped memory on the Steam Deck, and the driver's reset restarted the whole desktop. So this
  // hard-exits like OnClosing, at once: nothing is released and the current frame is never submitted.
  void QuitFromLauncher() {
#if defined(__linux__)
    REXLOG_INFO("Leaving from the launcher, hard-exiting process.");
    gw2::DiscardSessionLogBeforeHardExit();
    rex::FlushLogging();
    std::_Exit(0);
#else
    app_context().CallInUIThreadDeferred([this] { app_context().QuitFromUIThread(); });
#endif
  }

  // The new process owns the game, so this one hard-exits like OnClosing, without the subsystem teardown.
  // Deferred, so the launcher has saved its placement first.
  bool RestartInNewWindow() {
    if (!gw2::RelaunchSelf(L"--gw2_skip_launcher=true")) {
      return false;
    }
    app_context().CallInUIThreadDeferred([] {
      REXLOG_INFO("Restarted in a new window; hard-exiting this process.");
      rex::FlushLogging();
      std::_Exit(0);
    });
    return true;
  }

  // In the game, F11 changes the window at once and keeps the choice as the player's Display mode. In the launcher it
  // only toggles the launcher's own fullscreen, which is saved with the launcher placement.
  void ToggleWindowMode() {
    if (launcher_open_) {
      window()->SetFullscreen(!window()->IsFullscreen());
      return;
    }
    const bool fullscreen = !window()->IsFullscreen();
    const std::string value = fullscreen ? "true" : "false";
    window()->SetFullscreen(fullscreen);
    cvars_.Assign(gw2::kFullscreenKey, value);
    settings_->SaveNow(gw2::kFullscreenKey, value);
  }

  std::filesystem::path shipped_config_;
  gw2::UserDataSelection user_data_;
  gw2::RexCvars cvars_;
  std::unique_ptr<gw2::GameSettings> settings_;
  bool show_launcher_after_runtime_ = false;
  bool launcher_open_ = false;
  bool hdr_held_back_ = false;
};
