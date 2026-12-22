#include "options_menu.h"

#include <algorithm>
#include <atomic>
#include <bitset>
#include <cfloat>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>

#include <rex/logging.h>
#include <rex/system/achievement_manager.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/overlay/achievement_icon_cache.h>
#include <rex/ui/virtual_key.h>
#include <rex/ui/window.h>
#include <rex/ui/window_listener.h>

#include "aspect_ratio.h"
#include "frame_limiter.h"
#include "imgui_gamepad.h"
#include "launcher.h"
#include "launcher_achievements.h"
#include "launcher_cvars.h"
#include "launcher_platform.h"
#include "launcher_options.h"
#include "launcher_settings.h"
#include "options_menu_rules.h"
#include "profile_screen.h"

namespace gw2 {
namespace {

// Above the ImGui drawer (64), so F1 and Escape are consumed before the drawer or the game.
constexpr size_t kInputZOrder = 1001;

const ImVec4 kPanel(0.03f, 0.04f, 0.09f, 0.94f);
const ImVec4 kDim(0.64f, 0.66f, 0.76f, 1.0f);
const ImVec4 kGamerscore(0.96f, 0.77f, 0.26f, 1.0f);
const ImVec4 kGreen(0.365f, 1.0f, 0.478f, 1.0f);
const ImVec4 kShade(0.0f, 0.0f, 0.0f, 0.55f);
// ImGui's own navigation would take the arrow keys and the D-pad; the menu moves through its rows itself.
constexpr ImGuiConfigFlags kNavFlags = ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
constexpr char kArrowLeft[] = "\xE2\x80\xB9";
constexpr char kArrowRight[] = "\xE2\x80\xBA";
// The footer reserves this many text lines for the restart banner and the status message, whether or not either
// is shown this frame, plus one more for the always-shown hints line.
constexpr float kFooterOptionalLines = 2.0f;
constexpr const char* kModeNames[online::kProfileModes] = {"Deadline", "Evolved", "Sequence", "Waves", "Pacifism", "King"};
constexpr char kNoValue[] = "\xE2\x80\x94";  // an em dash

float RowHeight(float em) { return ImGui::GetFrameHeight() + em * 0.3f; }

float WrappedTextHeight(const char* text, float wrap_width) {
  return text && *text ? ImGui::CalcTextSize(text, nullptr, false, wrap_width).y : 0.0f;
}

struct Row {
  std::string label;
  std::string help;
  std::string key;
  // Stored with GetBool / SetBool, the choices being false then true.
  bool is_bool = false;
  bool bool_default = false;
  std::string def;
  std::vector<SettingChoice> choices;
  // An instant action (e.g. Add 100 Lives) rather than a setting: Change runs it, there is nothing to step.
  std::function<void()> action;
  std::string action_state;
};

struct Page {
  std::string name;
  std::vector<Row> rows;
  // Dim text under the rows, naming the settings this page leaves to the launcher.
  const char* note = nullptr;
  // The player card, which has its own rows.
  bool player = false;
  // The achievements list, likewise.
  bool achievements = false;
};

Row BoolRow(const char* label, const char* help, std::string key, bool def, const char* off, const char* on) {
  Row row{label, help, std::move(key)};
  row.is_bool = true;
  row.bool_default = def;
  row.choices = {{"false", off}, {"true", on}};
  return row;
}

Row ChoiceRow(const char* label, const char* help, std::string key, std::string def,
              std::vector<SettingChoice> choices) {
  Row row{label, help, std::move(key)};
  row.def = std::move(def);
  row.choices = std::move(choices);
  return row;
}

// Highlight strength and saturation are stored as plain decimal text (no float ValueKind exists); a fixed step
// list keeps their row the same shape as every other Choice.
std::vector<SettingChoice> HdrStrengthChoices() {
  return {{"0.0", "0%"}, {"0.25", "25%"}, {"0.5", "50%"}, {"0.75", "75%"},
          {"1.0", "100%"}, {"1.25", "125%"}, {"1.5", "150%"}};
}

std::vector<Page> BuildPages(const GameSettings& settings) {
  const AspectRatio aspect = ParseAspectRatio(settings.Get(kAspectKey, "16:9"));
  std::vector<Page> pages;

  Page display{std::string(PageName(PageId::kDisplay)), {}};
  display.rows.push_back(BoolRow("Display mode", "Borderless Fullscreen fills the monitor. F11 also switches it.",
                                  kFullscreenKey, false, "Windowed", "Borderless Fullscreen"));
  const std::vector<MonitorInfo> monitors = ListMonitors();
  const ScreenRates screen =
      ScreenRatesFor(MonitorForSetting(settings.GetInt(kMonitorKey, 1)), monitors.size());
  display.rows.push_back(ChoiceRow(
      "Frame rate", "The frame rate limit. Auto follows your screen.", kFrameRateKey, "60",
      FrameRateChoices(screen.offered, screen.current, settings.GetInt(kFrameRateKey, kFrameRateDefault))));
  display.rows.push_back(BoolRow("Frame counter", "Shows the frame rate in the corner. F2 also toggles it.",
                                 kShowFrameCounterKey, kShowFrameCounterDefault, "Hidden", "Shown"));
  display.rows.push_back(
      BoolRow("Frame rate in title", "Shows the frame rate in the window title.", kShowFpsKey, kShowFpsDefault, "Off",
              "On"));
  display.rows.push_back(BoolRow("Render resolution in title", "Shows the render resolution in the window title.",
                                 kShowResolutionKey, kShowResolutionDefault, "Off", "On"));
#if defined(_WIN32)
  display.note = "Window size, Monitor, VSync and Aspect Ratio are launcher-only: change them before pressing Play.";
#else
  display.note = "Window size, Monitor and Aspect Ratio are launcher-only: change them before pressing Play.";
#endif
  pages.push_back(std::move(display));

  Page graphics{std::string(PageName(PageId::kGraphics)), {}};
  graphics.rows.push_back(ChoiceRow("Render resolution", "Draw resolution scale. Higher is sharper and costs more.",
                                    kRenderScaleKey, "1", RenderScaleChoices(aspect)));
  graphics.rows.push_back(ChoiceRow("Internal render resolution",
                                    "Draws at a share of the render resolution, then scales it up.",
                                    kInternalRenderScaleKey, "100", InternalRenderScaleChoices()));
  graphics.rows.push_back(ChoiceRow("Anti-aliasing", "Post-process anti-aliasing of the final picture.",
                                    kAntiAliasingKey, "none", AntiAliasingChoices()));
  graphics.rows.push_back(ChoiceRow("Texture filtering", "Forces anisotropic filtering for eligible textures.",
                                    kTextureFilteringKey, "-1", TextureFilteringChoices()));
  graphics.rows.push_back(
      ChoiceRow("Bloom", "The intensity of the game's own glow.", kBloomKey, "original", BloomChoices()));
  if (SmoothGlowAvailable()) {
    graphics.rows.push_back(ChoiceRow("Smooth glow",
                                      "Keeps the glow's precision between bloom passes, so it fades out smoothly.",
                                      kSmoothGlowKey, kSmoothGlowDefault ? "true" : "false", SmoothGlowChoices()));
  }
  graphics.note = "Graphics card is launcher-only: change it before pressing Play.";
  pages.push_back(std::move(graphics));

  Page hdr{"HDR", {}};
  Row blending = ChoiceRow("HDR glow blending", "How enemies stand out from bright explosions in HDR.",
                           kHdrGlowBlendingKey, kHdrGlowBlendingDefault,
                           HdrGlowBlendingChoices(HdrGlowBlendingAvailable(),
                                                  settings.Get(kHdrGlowBlendingKey, kHdrGlowBlendingDefault)));
#if defined(_WIN32)
  hdr.rows.push_back(ChoiceRow("HDR", "Neon light the game adds up goes brighter than white. Needs Windows HDR on.",
                               kHdrKey, kHdrDefault ? "true" : "false", HdrChoices()));
  hdr.rows.push_back(ChoiceRow("HDR paper white", "Brightness of the game's normal white and of the overlays.",
                               kHdrPaperWhiteKey, kHdrPaperWhiteAuto, HdrPaperWhiteChoices()));
  hdr.rows.push_back(
      ChoiceRow("HDR peak brightness", "The brightest the highlights go.", kHdrPeakKey, kHdrPeakDefault, HdrPeakChoices()));
  hdr.rows.push_back(std::move(blending));
  hdr.rows.push_back(ChoiceRow("HDR highlight strength", "How far above white the brightest highlights push.",
                               kHdrHighlightStrengthKey, kHdrHighlightStrengthDefault, HdrStrengthChoices()));
  hdr.rows.push_back(ChoiceRow("HDR highlight saturation", "Color strength of the brightest highlights.",
                               kHdrHighlightSaturationKey, kHdrHighlightSaturationDefault, HdrStrengthChoices()));
  hdr.rows.push_back(BoolRow("HDR debug view", "Highlights the pixels driven above white.", kHdrDebugViewKey,
                             kHdrDebugViewDefault, "Off", "On"));
#else
  hdr.rows.push_back(std::move(blending));
  hdr.note = "HDR and HDR paper white are launcher-only: change them before pressing Play.";
#endif
  pages.push_back(std::move(hdr));

  Page controls{std::string(PageName(PageId::kControls)), {}};
  controls.rows.push_back(BoolRow("Vibration", "Controller rumble.", kVibrationKey, kVibrationDefault, "Off", "On"));
  controls.rows.push_back(
      BoolRow("Keyboard", "Keyboard and mouse controller emulation.", kKeyboardKey, true, "Off", "On"));
  controls.note = "Keyboard remapping is launcher-only.";
  pages.push_back(std::move(controls));

  return pages;
}

size_t MaxPageRowCount(const std::vector<Page>& pages) {
  std::vector<size_t> row_counts;
  row_counts.reserve(pages.size());
  for (const Page& page : pages) {
    row_counts.push_back(page.rows.size());
  }
  return MaxRowCount(row_counts);
}

class OptionsMenuDialog;

std::atomic<bool> g_open{false};
OptionsMenuDialog* g_dialog = nullptr;
rex::ui::Window* g_window = nullptr;
std::atomic<rex::ui::ImGuiDrawer*> g_drawer{nullptr};
OptionsMenuHost g_host;
std::function<void(std::function<void()>)> g_post;

class OptionsMenuDialog final : public rex::ui::ImGuiDialog {
 public:
  enum class Start { kOptions, kPlayer, kAchievements };

  OptionsMenuDialog(rex::ui::ImGuiDrawer* drawer, Start start)
      : ImGuiDialog(drawer),
        pages_(BuildPages(*g_host.settings)),
        max_rows_(MaxPageRowCount(pages_)),
        player_(start == Start::kPlayer),
        titled_(start == Start::kOptions) {
    if (g_host.achievements && g_host.immediate_drawer && g_host.runtime) {
      achievements_ = LoadAchievementEntries(*g_host.achievements);
    }
    if (!achievements_.empty()) {
      icons_ = std::make_unique<rex::ui::AchievementIconCache>(g_host.immediate_drawer, g_host.runtime);
      Page page{std::string(PageName(PageId::kAchievements)), {}};
      page.achievements = true;
      pages_.push_back(std::move(page));
      if (start == Start::kAchievements) {
        page_ = int(pages_.size()) - 1;
      }
    }
    if (player_) {
      Page page{"Player", {}};
      page.player = true;
      pages_.insert(pages_.begin(), std::move(page));
    }
    g_open.store(true, std::memory_order_release);
    if (g_host.set_system_ui) {
      g_host.set_system_ui(true);
    }
    REXLOG_INFO("Options menu opened");
  }

  ~OptionsMenuDialog() override {
    g_open.store(false, std::memory_order_release);
    g_dialog = nullptr;
  }

  void RequestClose() { close_.Request(); }

  // F7: to the achievements, or out of the menu when they are in front already.
  void ToggleAchievements() {
    if (close_.requested()) {
      return;
    }
    if (OnAchievementsPage()) {
      close_.Request();
    } else if (!achievements_.empty()) {
      SelectPage(int(pages_.size()) - 1);
    }
  }

  enum class Action { kUp, kDown, kLeft, kRight, kChange, kPreviousPage, kNextPage, kRestart, kBack };

  // From the controller, or from the keyboard through the window's input listener.
  void Do(Action action, bool from_keyboard) {
    if (close_.requested()) {
      return;
    }
    const uint64_t now_ms = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
            .count());
    const bool echo = echo_.IsEcho(int(action), from_keyboard, now_ms);
    REXLOG_INFO("Options menu input {} from the {}{}", int(action), from_keyboard ? "keyboard" : "controller",
                echo ? " (echo, ignored)" : "");
    if (echo) {
      return;
    }
    if (action == Action::kBack) {
      // B leaves the card's question first.
      if (OnPlayerPage() && profile_screen::Snapshot().confirming) {
        PressCard(online::kCardB);
      } else {
        close_.Request();
      }
      return;
    }
    if (OnPlayerPage()) {
      switch (action) {
        case Action::kUp: PressCard(online::kCardUp); return;
        case Action::kDown: PressCard(online::kCardDown); return;
        case Action::kLeft: PressCard(online::kCardLeft); return;
        case Action::kRight: PressCard(online::kCardRight); return;
        case Action::kChange: PressCard(online::kCardA); return;
        default: break;
      }
    }
    if (OnAchievementsPage()) {
      const int count = int(achievements_.size());
      switch (action) {
        case Action::kUp: achievement_ = StepTwoColumns(achievement_, count, 0, -1); return;
        case Action::kDown: achievement_ = StepTwoColumns(achievement_, count, 0, 1); return;
        case Action::kLeft: achievement_ = StepTwoColumns(achievement_, count, -1, 0); return;
        case Action::kRight: achievement_ = StepTwoColumns(achievement_, count, 1, 0); return;
        case Action::kChange: return;
        default: break;
      }
    }
    const int row_count = int(pages_[size_t(page_)].rows.size());
    switch (action) {
      case Action::kUp:
        row_ = WrapIndex(row_, row_count, -1);
        break;
      case Action::kDown:
        row_ = WrapIndex(row_, row_count, 1);
        break;
      case Action::kLeft:
        Step(row_, -1);
        break;
      case Action::kRight:
        Step(row_, 1);
        break;
      case Action::kChange:
        Cycle(row_);
        break;
      case Action::kPreviousPage:
        SelectPage(WrapIndex(page_, int(pages_.size()), -1));
        break;
      case Action::kNextPage:
        SelectPage(WrapIndex(page_, int(pages_.size()), 1));
        break;
      case Action::kRestart:
        if (restart_pending_) {
          Restart();
        }
        break;
      case Action::kBack:
        break;
    }
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (!started_) {
      started_ = true;
      saved_nav_flags_ = io.ConfigFlags & kNavFlags;
      io.ConfigFlags &= ~kNavFlags;
    }
    gamepad_.Update(io);
    // The A that opened the player card is still down on the first frames: A counts once it has been seen released.
    if (opened_at_ < 0.0) {
      opened_at_ = ImGui::GetTime();
    } else if (ImGui::GetTime() - opened_at_ > 0.25 && !gamepad_.Held(ImGuiKey_GamepadFaceDown)) {
      a_ready_ = true;
    }
    TrackPressedKeys();
    if (!close_.requested()) {
      HandleInput();
    }
    if (close_.requested()) {
      if (close_.Step(pressed_.any(), ImGui::GetTime())) {
        Finish();
        Close();
      }
      return;
    }
    Draw(io);
  }

  void OnClose() override {
    ImGuiIO& io = GetIO();
    gamepad_.Release(io);
    io.ConfigFlags = (io.ConfigFlags & ~kNavFlags) | saved_nav_flags_;
  }

 private:
  bool OnPlayerPage() const { return pages_[size_t(page_)].player; }
  bool OnAchievementsPage() const { return pages_[size_t(page_)].achievements; }

  void PressCard(uint16_t buttons) {
    const online::ProfileCard::Action action = profile_screen::Press(buttons);
    if (action == online::ProfileCard::Action::kClose || action == online::ProfileCard::Action::kWatch) {
      close_.Request();
    }
  }

  void Finish() {
    if (player_) {
      profile_screen::Close();
    }
    if (!g_host.settings->Save()) {
      REXLOG_WARN("Options menu: could not save the settings");
    }
    if (g_host.set_system_ui) {
      g_host.set_system_ui(false);
    }
    REXLOG_INFO("Options menu closed{}", restart_pending_ ? " (a restart is pending)" : "");
  }

  void TrackPressedKeys() {
    for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
      if (key >= ImGuiKey_MouseLeft && key <= ImGuiKey_MouseWheelY) {
        continue;
      }
      const size_t index = size_t(key - ImGuiKey_NamedKey_BEGIN);
      if (ImGui::IsKeyPressed(ImGuiKey(key), false)) {
        pressed_.set(index);
      } else if (!ImGui::IsKeyDown(ImGuiKey(key))) {
        pressed_.reset(index);
      }
    }
  }

  static bool Pressed(ImGuiKey key) { return ImGui::IsKeyPressed(key, false); }

  // The L3 + R3 that opened the menu is usually still held when the first frame draws: the pair closes the menu
  // only once a poll has found a connected pad with both released.
  void HandleInput() {
    const bool combo_down = gamepad_.Held(ImGuiKey_GamepadL3) && gamepad_.Held(ImGuiKey_GamepadR3);
    if (gamepad_.AnyConnected() && !gamepad_.Held(ImGuiKey_GamepadL3) && !gamepad_.Held(ImGuiKey_GamepadR3)) {
      combo_released_ = true;
    }
    const bool combo_pressed = combo_released_ && combo_down && !combo_was_down_;
    combo_was_down_ = combo_down;
    if (combo_pressed) {
      close_.Request();
      return;
    }
    if (Pressed(ImGuiKey_GamepadFaceRight)) {
      Do(Action::kBack, false);
      return;
    }
    if (Pressed(ImGuiKey_GamepadL1)) {
      Do(Action::kPreviousPage, false);
      return;
    }
    if (Pressed(ImGuiKey_GamepadR1)) {
      Do(Action::kNextPage, false);
      return;
    }
    if (Pressed(ImGuiKey_GamepadDpadUp)) {
      Do(Action::kUp, false);
    }
    if (Pressed(ImGuiKey_GamepadDpadDown)) {
      Do(Action::kDown, false);
    }
    if (Pressed(ImGuiKey_GamepadDpadLeft)) {
      Do(Action::kLeft, false);
    }
    if (Pressed(ImGuiKey_GamepadDpadRight)) {
      Do(Action::kRight, false);
    }
    if (a_ready_ && Pressed(ImGuiKey_GamepadFaceDown)) {
      Do(Action::kChange, false);
    }
    if (Pressed(ImGuiKey_GamepadFaceUp)) {
      Do(Action::kRestart, false);
    }
  }

  void SelectPage(int page) {
    page_ = page;
    row_ = 0;
  }

  std::string Current(const Row& row) const {
    if (row.is_bool) {
      return g_host.settings->GetBool(row.key, row.bool_default) ? "true" : "false";
    }
    return g_host.settings->Get(row.key, row.def);
  }

  int CurrentIndex(const Row& row) const {
    std::vector<std::string> values;
    values.reserve(row.choices.size());
    for (const SettingChoice& choice : row.choices) {
      values.push_back(choice.value);
    }
    return ChoiceIndex(values, Current(row));
  }

  void Step(int row_index, int step) {
    const Row& row = pages_[size_t(page_)].rows[size_t(row_index)];
    if (row.action) {
      return;
    }
    Choose(row, StepChoice(CurrentIndex(row), int(row.choices.size()), step));
  }

  void Cycle(int row_index) {
    const Row& row = pages_[size_t(page_)].rows[size_t(row_index)];
    if (row.action) {
      row.action();
      return;
    }
    Choose(row, NextChoiceWrapping(CurrentIndex(row), int(row.choices.size())));
  }

  void Choose(const Row& row, int index) {
    if (index < 0 || index == CurrentIndex(row)) {
      return;
    }
    const std::string& value = row.choices[size_t(index)].value;
    if (row.is_bool) {
      g_host.settings->SetBool(row.key, value == "true");
    } else {
      g_host.settings->Set(row.key, value);
    }
    // Display mode changes the window at once, like F11; it is never a restart setting.
    if (row.key == kFullscreenKey) {
      if (g_host.set_fullscreen) {
        g_host.set_fullscreen(value == "true");
      }
      return;
    }
    const bool needs_restart = g_host.settings->Apply() || g_host.settings->WindowChanged();
    restart_pending_ = restart_pending_ || needs_restart;
  }

  void Restart() {
    if (!g_host.settings->Save()) {
      status_ = "Could not save the settings.";
      return;
    }
    if (g_host.restart && g_host.restart()) {
      status_ = "Restarting...";
      return;
    }
    status_ = "Could not restart the game. Restart it to apply the changes.";
  }

  // The tallest a page's note, or a row's help text, wraps to at this window width: reserving this capacity for
  // every page keeps the note/help position, and so the outer window height, the same regardless of which page or
  // row is selected.
  float NoteCapacity(float wrap_width) const {
    float max_h = 0.0f;
    for (const Page& page : pages_) {
      max_h = std::max(max_h, WrappedTextHeight(page.note, wrap_width));
    }
    return max_h;
  }

  float HelpCapacity(float wrap_width) const {
    float max_h = 0.0f;
    for (const Page& page : pages_) {
      for (const Row& row : page.rows) {
        max_h = std::max(max_h, WrappedTextHeight(row.help.c_str(), wrap_width));
      }
    }
    for (const AchievementEntry& entry : achievements_) {
      max_h = std::max(max_h, WrappedTextHeight(AchievementDescription(entry).c_str(),
                                                AchievementTextWidth(entry, wrap_width)));
    }
    return max_h;
  }

  // The description stands left of the state ("Locked", "Unlocked ...") and wraps before it.
  static float AchievementTextWidth(const AchievementEntry& entry, float width) {
    return width - ImGui::CalcTextSize(AchievementStateText(entry).c_str()).x - ImGui::GetFontSize() * 1.5f;
  }

  // The achievements page above its description: the summary line and two columns of rows.
  static float AchievementsHeadHeight(float em) { return em * 1.6f; }
  float AchievementsHeight(float em) const {
    if (achievements_.empty()) {
      return 0.0f;
    }
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    return AchievementsHeadHeight(em) + (RowHeight(em) + spacing) * float((achievements_.size() + 1) / 2);
  }

  // Everything between the tabs and the help text: the rows of the tallest page and the note, or the achievements.
  float SettingsHeight(float em, float note_capacity) const {
    return (RowHeight(em) + ImGui::GetStyle().ItemSpacing.y) * float(max_rows_) + note_capacity;
  }
  float BodyHeight(float em, float note_capacity) const {
    return std::max(SettingsHeight(em, note_capacity), AchievementsHeight(em));
  }

  // The player card: the head with name and rank, the column names and one row per mode.
  static float CardHeadHeight(float em) { return em * 3.8f; }
  static float CardHeight(float em) {
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    return CardHeadHeight(em) + spacing + em * 1.4f + (RowHeight(em) + spacing) * float(online::kProfileModes);
  }

  // The outer window's one fixed height: title, tabs, the body (BodyHeight), the help capacity above, and the footer's
  // reserved restart/status lines plus its always-shown hints line. A menu opened on the player card or the
  // achievements has the tabs on top and no title; with the card it is at least as tall as the card with its message
  // and hints.
  float FixedWindowHeight(ImFont* strong, float em, float note_capacity, float help_capacity) const {
    const ImGuiStyle& style = ImGui::GetStyle();
    float title_h = 0.0f;
    if (titled_) {
      ImGui::PushFont(strong, em * kOptionsMenuTitleScale);
      title_h = ImGui::GetTextLineHeightWithSpacing();
      ImGui::PopFont();
    }
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float separator_h = style.ItemSpacing.y * 2.0f + 1.0f;
    const float settings = style.WindowPadding.y * 2.0f + title_h + line /* tabs */ + separator_h +
                           BodyHeight(em, note_capacity) + separator_h + help_capacity + line * (kFooterOptionalLines + 1.0f) +
                           style.ItemSpacing.y * 4.0f;
    if (!player_) {
      return settings;
    }
    const float card = style.WindowPadding.y * 2.0f + line + separator_h + CardHeight(em) + line /* message */ +
                       separator_h + line + style.ItemSpacing.y * 2.0f;
    return std::max(settings, card);
  }

  void Draw(ImGuiIO& io) {
    ImFont* regular = LauncherMenuFont();
    ImFont* strong = LauncherMenuTitleFont() ? LauncherMenuTitleFont() : regular;
    const ImVec4 accent = LauncherAccent();
    const ImVec4 focus(accent.x, accent.y, accent.z, 0.38f);
    ImGui::PushFont(regular, OptionsMenuFontSize(io.DisplaySize.y));
    const float em = ImGui::GetFontSize();

    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, ImGui::GetColorU32(kShade));
    const float width = std::min(em * 40.0f, io.DisplaySize.x - em * 2.0f);
    const float wrap_width = width - ImGui::GetStyle().WindowPadding.x * 2.0f;
    const float note_capacity = NoteCapacity(wrap_width) + em * 0.2f;
    const float help_capacity = HelpCapacity(wrap_width) + em * 0.2f;
    const float height = FixedWindowHeight(strong, em, note_capacity, help_capacity);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    if (!focused_) {
      focused_ = true;
      ImGui::SetNextWindowFocus();
    }
    ImGui::PushStyleColor(ImGuiCol_WindowBg, kPanel);
    ImGui::PushStyleColor(ImGuiCol_Border, accent);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, focus);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, focus);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.0f, em * 0.8f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##gw2_options_menu", nullptr, kFlags)) {
      if (titled_) {
        ImGui::PushFont(strong, em * kOptionsMenuTitleScale);
        ImGui::TextColored(accent, "%s", kOptionsMenuTitle);
        ImGui::PopFont();
      }
      DrawTabs(accent, em);
      ImGui::Separator();
      if (OnPlayerPage()) {
        DrawPlayerPage(strong, accent, focus, em);
      } else if (OnAchievementsPage()) {
        const float top = ImGui::GetCursorPosY();
        DrawAchievements(accent, focus, em);
        ImGui::SetCursorPosY(top + BodyHeight(em, note_capacity));
        ImGui::Separator();
        DrawAchievementDetails(help_capacity);
        DrawFooter(accent, ImGui::GetTextLineHeightWithSpacing());
      } else {
        const Page& page = pages_[size_t(page_)];
        DrawRows(accent, focus, em);
        ReserveSpace(BodyHeight(em, note_capacity), SettingsHeight(em, note_capacity));
        DrawNote(note_capacity, page.note ? page.note : "");
        ImGui::Separator();
        DrawHelp(help_capacity,
                 row_ >= 0 && row_ < int(page.rows.size()) ? page.rows[size_t(row_)].help : std::string());
        DrawFooter(accent, ImGui::GetTextLineHeightWithSpacing());
      }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(4);
    ImGui::PopFont();
  }

  void DrawTabs(const ImVec4& accent, float em) {
    ImGui::TextColored(kDim, "%s[LB]", kArrowLeft);
    for (size_t i = 0; i < pages_.size(); ++i) {
      ImGui::SameLine(0.0f, em * 0.9f);
      const bool selected = int(i) == page_;
      ImGui::PushStyleColor(ImGuiCol_Text, selected ? accent : kDim);
      ImGui::PushID(int(i));
      const ImVec2 size = ImGui::CalcTextSize(pages_[i].name.c_str());
      if (ImGui::Selectable(pages_[i].name.c_str(), false, ImGuiSelectableFlags_None, size)) {
        SelectPage(int(i));
      }
      if (selected) {
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(min.x, max.y + 2.0f), ImVec2(max.x, max.y + 2.0f),
                                            ImGui::GetColorU32(accent), 2.0f);
      }
      ImGui::PopID();
      ImGui::PopStyleColor();
    }
    ImGui::SameLine(0.0f, em * 0.9f);
    ImGui::TextColored(kDim, "[RB]%s", kArrowRight);
  }

  void DrawRows(const ImVec4& accent, const ImVec4& focus, float em) {
    const Page& page = pages_[size_t(page_)];
    const float height = RowHeight(em);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (size_t i = 0; i < page.rows.size(); ++i) {
      const Row& row = page.rows[i];
      ImGui::PushID(int(i));
      const bool clicked = ImGui::Selectable("##row", false, ImGuiSelectableFlags_None, ImVec2(0.0f, height));
      const bool hovered = ImGui::IsItemHovered();
      if (hovered && ImGui::GetIO().MouseDelta.x * ImGui::GetIO().MouseDelta.x +
                             ImGui::GetIO().MouseDelta.y * ImGui::GetIO().MouseDelta.y > 0.0f) {
        row_ = int(i);
      }
      const ImVec2 min = ImGui::GetItemRectMin();
      const ImVec2 max = ImGui::GetItemRectMax();
      if (int(i) == row_) {
        draw->AddRectFilled(min, max, ImGui::GetColorU32(focus), 3.0f);
      }
      const float pad = em * 0.5f;
      const float y = min.y + (height - ImGui::GetFontSize()) * 0.5f;
      draw->AddText(ImVec2(min.x + pad, y), ImGui::GetColorU32(ImGuiCol_Text), row.label.c_str());
      const int index = CurrentIndex(row);
      const std::string shown = row.action ? row.action_state
                                 : index >= 0 ? std::string(kArrowLeft) + "  " + row.choices[size_t(index)].label +
                                                    "  " + kArrowRight
                                              : Current(row);
      const float value_w = ImGui::CalcTextSize(shown.c_str()).x;
      draw->AddText(ImVec2(max.x - pad - value_w, y), ImGui::GetColorU32(int(i) == row_ ? accent : kDim),
                    shown.c_str());
      ImGui::PopID();
      if (clicked) {
        row_ = int(i);
        if (row.action) {
          Cycle(int(i));
        } else {
          const float x = ImGui::GetIO().MousePos.x;
          if (x >= max.x - pad - value_w && x < max.x - pad - value_w * 0.5f) {
            Step(int(i), -1);
          } else if (x >= max.x - pad - value_w * 0.5f) {
            Step(int(i), 1);
          } else {
            Cycle(int(i));
          }
        }
      }
    }
    if (max_rows_ > page.rows.size()) {
      ImGui::Dummy(ImVec2(0.0f, float(max_rows_ - page.rows.size()) * height));
    }
  }

  // Draws into the space reserved by `capacity` (NoteCapacity/HelpCapacity plus the gap after it) and pads out the
  // rest, so the row below always starts at the same Y whatever the current page or row is.
  void ReserveSpace(float capacity, float used) {
    if (capacity > used) {
      ImGui::Dummy(ImVec2(0.0f, capacity - used));
    }
  }

  void DrawNote(float capacity, const std::string& note) {
    const float start_y = ImGui::GetCursorPosY();
    if (!note.empty()) {
      ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
      ImGui::TextColored(kDim, "%s", note.c_str());
      ImGui::PopTextWrapPos();
    }
    ReserveSpace(capacity, ImGui::GetCursorPosY() - start_y);
  }

  void DrawHelp(float capacity, const std::string& help) {
    const float start_y = ImGui::GetCursorPosY();
    if (!help.empty()) {
      ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
      ImGui::TextColored(kDim, "%s", help.c_str());
      ImGui::PopTextWrapPos();
    }
    ReserveSpace(capacity, ImGui::GetCursorPosY() - start_y);
  }

  // All achievements at once: how many are unlocked, then two columns with icon, name, a tick once unlocked and the
  // gamerscore. The marked one is described below.
  void DrawAchievements(const ImVec4& accent, const ImVec4& focus, float em) {
    const AchievementTotals totals = TotalAchievements(achievements_);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 top = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 dim = ImGui::GetColorU32(ImVec4(kDim.x, kDim.y, kDim.z, 0.75f));

    const std::string count = std::to_string(totals.unlocked) + " / " + std::to_string(totals.total) + " unlocked";
    const std::string score =
        std::to_string(totals.gamerscore_earned) + "G / " + std::to_string(totals.gamerscore_total) + "G";
    const float head_y = top.y + (AchievementsHeadHeight(em) - em) * 0.5f;
    Text(nullptr, em, top.x, head_y, text, count);
    Text(nullptr, em, top.x + width, head_y, ImGui::GetColorU32(kGamerscore), score, 1.0f);
    const float bar_x0 = top.x + TextWidth(nullptr, em, count) + em * 0.8f;
    const float bar_x1 = top.x + width - TextWidth(nullptr, em, score) - em * 0.8f;
    const float bar_y = head_y + em * 0.5f;
    const float half = em * 0.12f;
    if (bar_x1 > bar_x0) {
      draw->AddRectFilled(ImVec2(bar_x0, bar_y - half), ImVec2(bar_x1, bar_y + half), IM_COL32(42, 44, 64, 255), half);
      if (totals.unlocked > 0) {
        const float end = bar_x0 + (bar_x1 - bar_x0) * float(totals.unlocked) / float(totals.total);
        draw->AddRectFilled(ImVec2(bar_x0, bar_y - half), ImVec2(end, bar_y + half), ImGui::GetColorU32(accent), half);
      }
    }

    const int rows = (int(achievements_.size()) + 1) / 2;
    const float gap = em * 0.5f;
    const ImVec2 size((width - gap) * 0.5f, RowHeight(em));
    const ImVec2 delta = ImGui::GetIO().MouseDelta;
    for (int i = 0; i < int(achievements_.size()); ++i) {
      const AchievementEntry& entry = achievements_[size_t(i)];
      const ImVec2 min(top.x + (size.x + gap) * float(i / rows),
                       top.y + AchievementsHeadHeight(em) + (size.y + spacing) * float(i % rows));
      const ImVec2 max(min.x + size.x, min.y + size.y);
      ImGui::SetCursorScreenPos(min);
      ImGui::PushID(i);
      const bool clicked = ImGui::InvisibleButton("##achievement", size);
      ImGui::PopID();
      if (clicked || (ImGui::IsItemHovered() && (delta.x != 0.0f || delta.y != 0.0f))) {
        achievement_ = i;
      }
      const bool marked = i == achievement_;
      if (marked) {
        draw->AddRectFilled(min, max, ImGui::GetColorU32(focus), 4.0f);
        draw->AddRectFilled(min, ImVec2(min.x + em * 0.2f, max.y), ImGui::GetColorU32(accent), 2.0f);
      }
      const float middle = (min.y + max.y) * 0.5f;
      const float text_y = middle - em * 0.5f;
      const float icon = em * 1.4f;
      const float icon_x = min.x + em * 0.4f;
      if (rex::ui::ImmediateTexture* texture = icons_->GetIcon(entry.info)) {
        draw->AddImage(reinterpret_cast<ImTextureID>(texture), ImVec2(icon_x, middle - icon * 0.5f),
                       ImVec2(icon_x + icon, middle + icon * 0.5f), ImVec2(0, 0), ImVec2(1, 1),
                       entry.unlocked ? IM_COL32_WHITE : IM_COL32(150, 150, 165, 90));
      }
      Text(nullptr, em, icon_x + icon + em * 0.5f, text_y, entry.unlocked || marked ? text : dim, entry.info.label);
      const std::string points = std::to_string(entry.info.gamerscore) + "G";
      const float points_x = max.x - em * 0.5f;
      const ImVec4 points_color(kGamerscore.x, kGamerscore.y, kGamerscore.z, entry.unlocked ? 1.0f : 0.55f);
      Text(nullptr, em, points_x, text_y, ImGui::GetColorU32(points_color), points, 1.0f);
      if (entry.unlocked) {
        // The font has no tick, so it is drawn. It stands left of the widest gamerscore.
        const float x = points_x - em * 2.7f;
        const ImVec2 tick[] = {ImVec2(x, middle), ImVec2(x + em * 0.2f, middle + em * 0.22f),
                               ImVec2(x + em * 0.6f, middle - em * 0.25f)};
        draw->AddPolyline(tick, 3, ImGui::GetColorU32(kGreen), 0, std::max(2.0f, em * 0.09f));
      }
    }
  }

  // The marked achievement: what it takes on the left, "Locked" or when it was unlocked on the right.
  void DrawAchievementDetails(float capacity) {
    const float start_y = ImGui::GetCursorPosY();
    const AchievementEntry& entry = achievements_[size_t(achievement_)];
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    Text(nullptr, ImGui::GetFontSize(), at.x + width, at.y, ImGui::GetColorU32(entry.unlocked ? kGreen : kDim),
         AchievementStateText(entry), 1.0f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + AchievementTextWidth(entry, width));
    ImGui::TextUnformatted(AchievementDescription(entry).c_str());
    ImGui::PopTextWrapPos();
    ReserveSpace(capacity, ImGui::GetCursorPosY() - start_y);
  }

  struct PlayerRow {
    ImVec2 min, max;
    bool clicked;
  };

  // Text at a size of its own. `align` is 0 to start at x, 0.5 to centre on it and 1 to end there.
  static float TextWidth(ImFont* font, float size, const std::string& text) {
    return (font ? font : ImGui::GetFont())->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x;
  }
  static void Text(ImFont* font, float size, float x, float y, ImU32 color, const std::string& text,
                   float align = 0.0f) {
    ImFont* face = font ? font : ImGui::GetFont();
    ImGui::GetWindowDrawList()->AddText(face, size, ImVec2(x - TextWidth(face, size, text) * align, y), color,
                                        text.c_str());
  }

  // The card with its message and, at the bottom of the window, the hints.
  void DrawPlayerPage(ImFont* strong, const ImVec4& accent, const ImVec4& focus, float em) {
    const online::ProfileCard::View card = profile_screen::Snapshot();
    DrawPlayer(card, strong, accent, focus, em);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float bottom = ImGui::GetWindowHeight() - style.WindowPadding.y - line - style.ItemSpacing.y * 2.0f - 1.0f;
    const std::string message = !status_.empty() ? status_ : card.message;
    if (!message.empty()) {
      ImGui::SetCursorPosY(bottom - line);
      ImGui::TextColored(kDim, "%s", message.c_str());
    }
    ImGui::SetCursorPosY(bottom);
    ImGui::Separator();
    DrawHints();
  }

  // One row of the card. `entry` is the card's cursor position it stands for.
  PlayerRow BeginPlayerRow(const online::ProfileCard::View& card, int entry, const ImVec4& accent, const ImVec4& focus,
                           float height, float em) {
    ImGui::PushID(entry);
    const bool clicked = ImGui::Selectable("##player", false, ImGuiSelectableFlags_None, ImVec2(0.0f, height));
    ImGui::PopID();
    const ImVec2 delta = ImGui::GetIO().MouseDelta;
    if (ImGui::IsItemHovered() && (delta.x != 0.0f || delta.y != 0.0f)) {
      profile_screen::SetCursor(entry);
    }
    const PlayerRow row{ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), clicked};
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (card.cursor == entry && !card.confirming) {
      draw->AddRectFilled(row.min, row.max, ImGui::GetColorU32(focus), 4.0f);
      draw->AddRectFilled(row.min, ImVec2(row.min.x + em * 0.2f, row.max.y), ImGui::GetColorU32(accent), 2.0f);
    } else if (entry % 2 != 0) {
      draw->AddRectFilled(row.min, row.max, IM_COL32(255, 255, 255, 9), 4.0f);
    }
    return row;
  }

  // A button in the card's head: framed, filled when marked. `right` is where it ends. Returns where it starts.
  float CardButton(const char* label, float right, float y, bool marked, const ImVec4& accent, const ImVec4& focus,
                   float em, bool* hovered, bool* clicked) {
    const ImVec2 text = ImGui::CalcTextSize(label);
    const ImVec2 size(text.x + em * 1.4f, RowHeight(em));
    const ImVec2 min(right - size.x, y);
    const ImVec2 max(right, y + size.y);
    ImGui::SetCursorScreenPos(min);
    *clicked = ImGui::InvisibleButton(label, size);
    *hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    if (marked) {
      draw->AddRectFilled(min, max, ImGui::GetColorU32(focus), 4.0f);
    }
    draw->AddRect(min, max, ImGui::GetColorU32(accent), 4.0f, 0, marked ? 2.0f : 1.0f);
    draw->AddText(ImVec2(min.x + em * 0.7f, min.y + (size.y - text.y) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), label);
    return min.x;
  }

  // The friend button at the right of the head, or its question. Returns where it starts.
  float DrawFriendControls(const online::ProfileCard::View& card, ImVec2 top_right, const ImVec4& accent,
                           const ImVec4& focus, float em) {
    bool hovered = false;
    bool clicked = false;
    const ImVec2 delta = ImGui::GetIO().MouseDelta;
    const bool moved = delta.x != 0.0f || delta.y != 0.0f;
    if (card.confirming) {
      float x = CardButton("Cancel", top_right.x, top_right.y, !card.confirm_remove, accent, focus, em, &hovered,
                           &clicked);
      if (clicked) {
        PressCard(online::kCardB);
      }
      x = CardButton("Remove", x - em * 0.6f, top_right.y, card.confirm_remove, accent, focus, em, &hovered, &clicked);
      if (clicked) {
        if (!card.confirm_remove) {
          PressCard(online::kCardLeft);
        }
        PressCard(online::kCardA);
      }
      const char* question = "Remove this friend?";
      x -= em * 0.8f + ImGui::CalcTextSize(question).x;
      ImGui::GetWindowDrawList()->AddText(ImVec2(x, top_right.y + (RowHeight(em) - ImGui::GetFontSize()) * 0.5f),
                                          ImGui::GetColorU32(ImGuiCol_Text), question);
      return x;
    }
    const char* label = card.profile.relation == online::Relation::kFriends ? "Remove Friend"
                        : card.profile.relation == online::Relation::kSent  ? "Request Sent"
                                                                            : "Add Friend";
    const float x = CardButton(label, top_right.x, top_right.y, card.cursor == online::ProfileCard::kFriendButton,
                               accent, focus, em, &hovered, &clicked);
    if ((hovered && moved) || clicked) {
      profile_screen::SetCursor(online::ProfileCard::kFriendButton);
    }
    if (clicked) {
      PressCard(online::kCardA);
    }
    return x;
  }

  // The head: a round initial, name and since when, the overall rank and the friend button.
  void DrawPlayerHead(const online::ProfileCard::View& card, ImFont* strong, const ImVec4& accent, const ImVec4& focus,
                      float em) {
    const online::PlayerProfile& profile = card.profile;
    ImFont* big = LauncherMenuBigFont() ? LauncherMenuBigFont() : strong;
    const float big_size = em * kOptionsMenuBigScale;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 top = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = CardHeadHeight(em);
    const ImVec2 end(top.x + width, top.y + height);
    const ImU32 strong_tint = ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, 0.30f));
    const ImU32 faint_tint = ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, 0.03f));
    draw->AddRectFilledMultiColor(top, end, strong_tint, faint_tint, faint_tint, strong_tint);

    const float radius = em * 1.25f;
    const ImVec2 centre(top.x + em * 0.7f + radius, top.y + height * 0.5f);
    draw->AddCircleFilled(centre, radius, ImGui::GetColorU32(ImVec4(accent.x * 0.35f, accent.y * 0.35f, accent.z * 0.35f, 1.0f)), 48);
    draw->AddCircle(centre, radius, ImGui::GetColorU32(accent), 48, 2.0f);
    // The first character of the name, which may take several bytes.
    size_t length = 1;
    while (length < profile.name.size() && (static_cast<unsigned char>(profile.name[length]) & 0xC0) == 0x80) {
      ++length;
    }
    std::string initial = profile.name.substr(0, length);
    if (initial.size() == 1 && initial[0] >= 'a' && initial[0] <= 'z') {
      initial[0] = static_cast<char>(initial[0] - 'a' + 'A');
    }
    Text(big, big_size, centre.x, centre.y - big_size * 0.5f, ImGui::GetColorU32(ImGuiCol_Text), initial, 0.5f);

    const float name_x = centre.x + radius + em * 0.8f;
    const float name_y = top.y + (height - big_size - em * 1.1f) * 0.5f;
    Text(big, big_size, name_x, name_y, ImGui::GetColorU32(ImGuiCol_Text), profile.name);
    Text(nullptr, em * 0.9f, name_x, name_y + big_size + em * 0.15f, ImGui::GetColorU32(kDim),
         "Member since " + online::MemberSinceText(profile.member_since));

    // The overall rank keeps its place at the right; the friend button, when there is one, stands left of it.
    const char* caption = "OVERALL RANK";
    const float box_width = std::max(TextWidth(nullptr, em * 0.7f, caption), em * 4.0f) + em * 1.4f;
    const ImVec2 max(end.x - em * 0.7f, end.y - em * 0.4f);
    const ImVec2 min(max.x - box_width, top.y + em * 0.4f);
    draw->AddRectFilled(min, max, IM_COL32(12, 12, 28, 210), 4.0f);
    draw->AddRect(min, max, ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, 0.5f)), 4.0f);
    const float mid = (min.x + max.x) * 0.5f;
    const float block = big_size + em * 0.8f;
    const float y = min.y + (max.y - min.y - block) * 0.5f;
    Text(big, big_size, mid, y, IM_COL32(93, 255, 122, 255),
         profile.overall_rank ? "#" + std::to_string(*profile.overall_rank) : std::string(kNoValue), 0.5f);
    Text(nullptr, em * 0.7f, mid, y + big_size, ImGui::GetColorU32(kDim), caption, 0.5f);
    if (profile.relation != online::Relation::kSelf) {
      DrawFriendControls(card, ImVec2(min.x - em * 0.8f, top.y + (height - RowHeight(em)) * 0.5f), accent, focus, em);
    }
    ImGui::SetCursorScreenPos(top);
    ImGui::Dummy(ImVec2(width, height));
  }

  // A rank in a pill; the first three places in gold, silver and bronze.
  static void DrawRank(ImFont* strong, float centre_x, float middle_y, uint32_t rank, float em) {
    const std::string text = "#" + std::to_string(rank);
    const float size = em * 0.9f;
    const float width = std::max(TextWidth(strong, size, text) + em * 0.9f, em * 2.4f);
    const ImVec2 min(centre_x - width * 0.5f, middle_y - em * 0.65f);
    const ImVec2 max(centre_x + width * 0.5f, middle_y + em * 0.65f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImU32 text_color = IM_COL32(196, 198, 218, 255);
    if (rank >= 1 && rank <= 3) {
      const ImU32 medal[] = {IM_COL32(245, 197, 66, 255), IM_COL32(207, 213, 226, 255), IM_COL32(217, 139, 82, 255)};
      draw->AddRectFilled(min, max, medal[rank - 1], em);
      text_color = IM_COL32(24, 18, 8, 255);
    } else {
      draw->AddRect(min, max, IM_COL32(86, 88, 118, 255), em);
    }
    Text(strong, size, centre_x, middle_y - size * 0.52f, text_color, text, 0.5f);
  }

  void DrawPlayer(const online::ProfileCard::View& card, ImFont* strong, const ImVec4& accent, const ImVec4& focus,
                  float em) {
    if (card.state != online::ProfileCard::State::kReady) {
      ImGui::TextColored(kDim, "%s",
                         card.state == online::ProfileCard::State::kFailed ? "Could not reach the server." : "...");
      return;
    }
    DrawPlayerHead(card, strong, accent, focus, em);

    // The columns: the mode on the left, the score ending at 62% of the row, the rank around 74%, the replay at its end.
    constexpr float kScoreEnd = 0.62f;
    constexpr float kRankMiddle = 0.74f;
    const ImVec2 head = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const float pad = em * 0.7f;
    const ImU32 dim = ImGui::GetColorU32(kDim);
    const float caption_size = em * 0.75f;
    Text(nullptr, caption_size, head.x + pad, head.y + em * 0.45f, dim, "RECORDS");
    Text(nullptr, caption_size, head.x + width * kScoreEnd, head.y + em * 0.45f, dim, "SCORE", 1.0f);
    Text(nullptr, caption_size, head.x + width * kRankMiddle, head.y + em * 0.45f, dim, "RANK", 0.5f);
    ImGui::Dummy(ImVec2(0.0f, em * 1.4f));

    const float height = RowHeight(em);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    for (int mode = 0; mode < online::kProfileModes; ++mode) {
      const auto& record = card.profile.records[size_t(mode)];
      const PlayerRow row = BeginPlayerRow(card, mode, accent, focus, height, em);
      const float middle = (row.min.y + row.max.y) * 0.5f;
      const float y = middle - em * 0.5f;
      const float row_width = row.max.x - row.min.x;
      const ImU32 name_color = record ? ImGui::GetColorU32(ImGuiCol_Text) : IM_COL32(110, 112, 136, 255);
      Text(nullptr, em, row.min.x + pad, y, name_color, kModeNames[mode]);
      if (record) {
        const float score_size = em * kOptionsMenuTitleScale;
        Text(strong, score_size, row.min.x + row_width * kScoreEnd, middle - score_size * 0.52f,
             ImGui::GetColorU32(ImGuiCol_Text), online::ScoreText(record->score), 1.0f);
        DrawRank(strong, row.min.x + row_width * kRankMiddle, middle, record->rank, em);
      } else {
        Text(nullptr, em, row.min.x + row_width * kScoreEnd, y, name_color, kNoValue, 1.0f);
        Text(nullptr, em, row.min.x + row_width * kRankMiddle, y, name_color, kNoValue, 0.5f);
      }
      if (record && record->replay) {
        const ImU32 green = IM_COL32(93, 255, 122, 255);
        const float size = em * 0.85f;
        const float chip = TextWidth(nullptr, size, "Replay") + em * 2.0f;
        const ImVec2 min(row.max.x - em * 0.5f - chip, middle - em * 0.7f);
        const ImVec2 max(row.max.x - em * 0.5f, middle + em * 0.7f);
        draw->AddRect(min, max, green, 4.0f);
        // The font has no "play" character, so the triangle is drawn.
        draw->AddTriangleFilled(ImVec2(min.x + em * 0.5f, middle - em * 0.32f),
                                ImVec2(min.x + em * 0.5f, middle + em * 0.32f),
                                ImVec2(min.x + em * 1.05f, middle), green);
        Text(nullptr, size, max.x - em * 0.5f, middle - size * 0.52f, green, "Replay", 1.0f);
      }
      if (row.clicked) {
        profile_screen::SetCursor(mode);
        PressCard(online::kCardA);
      }
    }
  }

  // `line` is one reserved slot: the restart banner and the status message get one each, shown or not, so Restart
  // now and a failed restart never change the window height; the hints line always shows.
  void DrawFooter(const ImVec4& accent, float line) {
    const float start_y = ImGui::GetCursorPosY();
    if (restart_pending_) {
      ImGui::TextColored(accent, "Some changes apply after a restart.  Y / R  Restart now");
    }
    if (!status_.empty()) {
      ImGui::TextColored(accent, "%s", status_.c_str());
    }
    ReserveSpace(line * kFooterOptionalLines, ImGui::GetCursorPosY() - start_y);
    DrawHints();
  }

  void DrawHints() {
    // The achievements are only read, so A does nothing there.
    std::string change;
    if (OnPlayerPage()) {
      change = "A  Choose     ";
    } else if (!OnAchievementsPage()) {
      change = std::string(kArrowLeft) + " " + kArrowRight + " / A  Change     ";
    }
    const std::string hints = "D-pad / Arrows  Select     " + change + "[LB] [RB] / Q E  Page     B / Esc  Back";
    ImGui::TextColored(kDim, "%s", hints.c_str());
  }

  std::vector<Page> pages_;
  size_t max_rows_;
  bool player_ = false;  // opened from the leaderboard, with the "Player" tab
  bool titled_ = true;   // opened as the Options menu, not on one page from the game
  std::vector<AchievementEntry> achievements_;
  std::unique_ptr<rex::ui::AchievementIconCache> icons_;
  int achievement_ = 0;
  bool a_ready_ = false;
  double opened_at_ = -1.0;
  InputEcho echo_;
  int page_ = 0;
  int row_ = 0;
  bool restart_pending_ = false;
  bool focused_ = false;
  bool started_ = false;
  bool combo_released_ = false;
  bool combo_was_down_ = false;
  ImGuiConfigFlags saved_nav_flags_ = 0;
  std::string status_;
  // One step per press: with ImGui's key repeat a held direction runs through the rows and wraps around.
  ImGuiGamepad gamepad_{true};
  std::bitset<ImGuiKey_NamedKey_COUNT> pressed_;
  CloseGate close_;
};

void ToggleOnUiThread() {
  if (g_dialog) {
    g_dialog->RequestClose();
    return;
  }
  if (!g_drawer || !g_host.settings || (g_host.can_open && !g_host.can_open())) {
    return;
  }
  g_dialog = new OptionsMenuDialog(g_drawer, OptionsMenuDialog::Start::kOptions);
}

void OpenPlayerOnUiThread() {
  if (g_dialog || !g_drawer || !g_host.settings || (g_host.can_open && !g_host.can_open())) {
    profile_screen::Close();
    return;
  }
  g_dialog = new OptionsMenuDialog(g_drawer, OptionsMenuDialog::Start::kPlayer);
}

void OpenAchievementsOnUiThread() {
  if (g_dialog || !g_drawer || !g_host.settings || (g_host.can_open && !g_host.can_open())) {
    return;
  }
  g_dialog = new OptionsMenuDialog(g_drawer, OptionsMenuDialog::Start::kAchievements);
}

class OptionsMenuKeys final : public rex::ui::WindowInputListener {
 public:
  void OnKeyDown(rex::ui::KeyEvent& e) override {
    if (e.target() != g_window) {
      return;
    }
    const rex::ui::VirtualKey key = e.virtual_key();
    if (key == rex::ui::VirtualKey::kF1) {
      e.set_handled(true);
      if (!e.prev_state()) {
        ToggleOnUiThread();
      }
    } else if (g_dialog) {
      using VK = rex::ui::VirtualKey;
      using Action = OptionsMenuDialog::Action;
      std::optional<Action> action;
      switch (key) {
        case VK::kEscape:
          action = Action::kBack;
          break;
        case VK::kUp:
          action = Action::kUp;
          break;
        case VK::kDown:
          action = Action::kDown;
          break;
        case VK::kLeft:
          action = Action::kLeft;
          break;
        case VK::kRight:
          action = Action::kRight;
          break;
        case VK::kReturn:
        case VK::kSpace:
          action = Action::kChange;
          break;
        case VK::kQ:
          action = Action::kPreviousPage;
          break;
        case VK::kE:
        case VK::kTab:
          action = Action::kNextPage;
          break;
        case VK::kR:
          action = Action::kRestart;
          break;
        default:
          return;
      }
      e.set_handled(true);
      // One press, one step: a held key does not repeat.
      if (!e.prev_state()) {
        g_dialog->Do(*action, true);
      }
    }
  }
};

OptionsMenuKeys g_keys;

}  // namespace

void AttachOptionsMenu(rex::ui::Window* window, rex::ui::ImGuiDrawer* drawer, OptionsMenuHost host) {
  if (g_window) {
    return;
  }
  g_window = window;
  g_drawer = drawer;
  g_host = std::move(host);
  window->AddInputListener(&g_keys, kInputZOrder);
}

void DetachOptionsMenu() {
  if (g_window) {
    g_window->RemoveInputListener(&g_keys);
    g_window = nullptr;
  }
  delete g_dialog;
  g_drawer = nullptr;
  g_host = {};
  g_post = nullptr;
}

void SetOptionsMenuPoster(std::function<void(std::function<void()>)> post_to_ui_thread) {
  g_post = std::move(post_to_ui_thread);
}

void ToggleOptionsMenu() {
  if (g_post) {
    g_post([] { ToggleOnUiThread(); });
  }
}

void OpenOptionsMenuOnPlayer() {
  if (g_post) {
    g_post([] { OpenPlayerOnUiThread(); });
  } else {
    profile_screen::Close();
  }
}

void OpenOptionsMenuOnAchievements() {
  if (g_post) {
    g_post([] { OpenAchievementsOnUiThread(); });
  }
}

void ToggleAchievementsPage() {
  if (g_dialog) {
    g_dialog->ToggleAchievements();
  } else {
    OpenAchievementsOnUiThread();
  }
}

bool OptionsMenuOpen() {
  return g_open.load(std::memory_order_acquire);
}

bool GameInputActive() {
  rex::ui::ImGuiDrawer* drawer = g_drawer.load(std::memory_order_acquire);
  const bool pointer_over_overlay = drawer && drawer->HasDialogs() && drawer->GetIO().WantCaptureMouse;
  return GameInputAllowed(OptionsMenuOpen(), pointer_over_overlay);
}

}  // namespace gw2
