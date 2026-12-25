// The box of the menu: its frame, the page buttons, the footer, and how to move in it.
#include "game_menu.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>

#include <imgui_internal.h>

#include <rex/app/app.h>
#include <rex/hid/input_system.h>
#include <rex/logging/log_category.h>
#include <rex/settings_registry.h>

#include "menu_parts.h"
#include "pads.h"
#include "pictures.h"
#include "steam_shortcut.h"
#include "updater.h"

namespace gw2::menu {

const char* PageName(Icon page) {
  switch (page) {
    case Icon::kHome: return "Home";
    case Icon::kOnline: return "Online";
    case Icon::kBoards: return "Leaderboard";
    case Icon::kPlayer: return "Player";
    case Icon::kAchievements: return "Achievements";
    case Icon::kDisplay: return "Display";
    case Icon::kSound: return "Sound";
    case Icon::kControls: return "Controls";
    default: return "System";
  }
}

std::string Setting(const char* name) {
  const auto found = REX_SETTINGS().Find(name);
  return found ? (*found)->GetText() : std::string();
}
bool Switched(const char* name) { return Setting(name) == "true"; }
double Number(const char* name) { return std::atof(Setting(name).c_str()); }

bool Typing() {
  const ImGuiContext& gui = *ImGui::GetCurrentContext();
  return gui.ActiveId != 0 && gui.ActiveId == gui.InputTextState.ID;
}

namespace {
constexpr std::pair<ImGuiKey, uint32_t> kPadKeys[] = {{ImGuiKey_UpArrow, kUp}, {ImGuiKey_DownArrow, kDown},
    {ImGuiKey_LeftArrow, kLeft}, {ImGuiKey_RightArrow, kRight}, {ImGuiKey_Enter, rex::hid::kPadA}};

// Two letters for the name: the first one and the next capital or word.
std::string Initials(const std::string& name) {
  std::string out(1, char(std::toupper(static_cast<unsigned char>(name.front()))));
  for (size_t i = 1; i < name.size() && out.size() < 2; ++i) {
    const auto c = static_cast<unsigned char>(name[i]);
    if (std::isupper(c) || std::isdigit(c) || (std::isalpha(c) && !std::isalnum(static_cast<unsigned char>(name[i - 1])))) {
      out += char(std::toupper(c));
    }
  }
  if (out.size() < 2 && name.size() > 1) out += char(std::toupper(static_cast<unsigned char>(name[1])));
  return out;
}

// Writes one setting into the player's file, for a setting the SDK does not let go once the program runs.
bool WriteSetting(const std::filesystem::path& file, const std::string& scope, const std::string& name, const std::string& value) {
  std::vector<std::string> lines;
  {
    std::ifstream in(file);
    for (std::string line; std::getline(in, line);) {
      if (line.ends_with('\r')) line.pop_back();
      lines.push_back(line);
    }
  }
  const std::string entry = name + " = " + value;
  // The SDK indents the parts of a part.
  const auto bare = [](std::string_view line) { return line.substr(std::min(line.find_first_not_of(" \t"), line.size())); };
  auto section = std::find_if(lines.begin(), lines.end(), [&](const std::string& line) { return bare(line) == '[' + scope + ']'; });
  if (section == lines.end()) {
    lines.push_back('[' + scope + ']'), lines.push_back(entry);
  } else {
    auto at = section + 1;
    while (at != lines.end() && !bare(*at).starts_with('[') && !bare(*at).starts_with(name + ' ') && !bare(*at).starts_with(name + '=')) ++at;
    if (at != lines.end() && !bare(*at).starts_with('[')) *at = entry; else lines.insert(section + 1, entry);
  }
  const std::filesystem::path next = file.string() + ".new";
  std::ofstream out(next, std::ios::binary);
  for (const std::string& line : lines) out << line << '\n';
  out.close();
  std::error_code ec;
  if (out) std::filesystem::rename(next, file, ec);
  return out && !ec;
}
}  // namespace

GameMenu::GameMenu(Host host, online::OnlineAccount& account) : host_(std::move(host)), account_(account) {
  TestInput::Get().Start();
}
GameMenu::~GameMenu() = default;

ImFont* GameMenu::Font() {
  if (!std::exchange(fonts_, true)) ui_.LoadFonts(host_.ui->GetFonts());
  return ui_.font();
}

void GameMenu::Open(Place place, Icon page, const std::string& player) {
  if (open_) return;
  Font();
  place_ = place, open_ = true, page_ = page, focus_play_ = true;
  has_player_ = enter_player_ = !player.empty();
  if (has_player_) account_.Say({}), account_.ShowPlayer(player);
  buttons_ = ~0u;  // what is held now does not count
  ImGuiIO& io = host_.ui->GetImGuiIO();
  old_flags_ = io.ConfigFlags;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  for (int i = 0; i < int(names_.size()); ++i) {
    const std::string name = Setting(("game.player_" + std::to_string(i + 1) + "_name").c_str());
    names_[size_t(i)].fill(0), name.copy(names_[size_t(i)].data(), 15);
  }
  if (host_.achievements) achievements_ = host_.achievements();
  if (place_ == Place::kLauncher) steam_found_ = steam::Found(), in_steam_ = steam_found_ && steam::InLibrary();
  dialog_ = host_.ui->AddDialog(*this);
}

void GameMenu::Close() {
  if (!open_) return;
  open_ = false;
  SaveSettings();
  ImGuiIO& io = host_.ui->GetImGuiIO();
  for (const auto& [key, button] : kPadKeys) {
    if (buttons_ != ~0u && (buttons_ & button)) io.AddKeyEvent(key, false);
  }
  io.ConfigFlags = old_flags_;
  dialog_ = {};
  if (host_.closed) host_.closed();
}

void GameMenu::Set(const char* setting, const std::string& value) {
  if (const auto set = REX_SETTINGS().SetText(rex::SettingLayer::kRuntime, setting, value); !set) {
    REXLOG_WARN("Menu: {} could not be set to {}: {}", setting, value, set.error().message);
    return;
  }
  unsaved_ = true, changed_at_ = ImGui::GetTime();
}

void GameMenu::SaveSettings() {
  if (!std::exchange(unsaved_, false)) return;
  if (const auto saved = rex::app::SaveSettings(); !saved) REXLOG_WARN("Menu: the settings were not saved: {}", saved.error().message);
  for (const auto& [name, value] : later_) {
    const size_t dot = name.rfind('.');
    const bool number = value.find_first_not_of("-0123456789") == value.npos;
    if (!WriteSetting(host_.settings, name.substr(0, dot), name.substr(dot + 1), number ? value : '"' + value + '"')) REXLOG_WARN("Menu: {} was not saved", name);
  }
}

void GameMenu::ChooseDriver(const std::string& driver) { SetLater("gpu.driver", driver); }

std::string GameMenu::Later(const char* setting) const {
  const auto found = later_.find(setting);
  return found == later_.end() ? Setting(setting) : found->second;
}

void GameMenu::SetLater(const char* setting, const std::string& value) {
  later_[setting] = value, unsaved_ = true, changed_at_ = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
}

bool GameMenu::NeedsRestart() const {
  return std::ranges::any_of(later_, [](const auto& entry) { return entry.second != Setting(entry.first.c_str()); }) || !REX_SETTINGS().GetRestartPending().empty();
}

void GameMenu::Ask(std::string text, std::string button, std::function<void()> action) {
  Ask(std::move(text), std::vector<Answer>{{std::move(button), std::move(action)}});
}
void GameMenu::Ask(std::string text, std::vector<Answer> answers) { question_ = {std::move(text), std::move(answers)}, ask_ = true; }
void GameMenu::AskQuit() { Ask("Exit the game?", {{"Launcher", host_.to_launcher}, {"Desktop", host_.quit}}); }

// The next of the three parts, the pages on the left, the page and the line below, or the one before.
void GameMenu::Switch(int step) {
  int next = (int(part_) + step + 3) % 3;
  if (Part(next) == Part::kPage && std::exchange(entered_empty_, false)) next = (next + step + 3) % 3;
  if (Part(next) == Part::kPages) focus_page_button_ = true;
  if (Part(next) == Part::kPage) enter_page_ = entered_empty_ = true;
  if (Part(next) == Part::kFooter) focus_play_ = true;
}

std::vector<Icon> GameMenu::Pages() const {
  std::vector<Icon> pages = {Icon::kHome, Icon::kOnline, Icon::kBoards, Icon::kAchievements,
                             Icon::kDisplay, Icon::kSound, Icon::kControls};
  if (has_player_) pages.insert(pages.begin() + 3, Icon::kPlayer);
  if (place_ == Place::kLauncher) pages.push_back(Icon::kSystem);
  return pages;
}

void GameMenu::ReadPad(ImGuiIO& io) {
  uint32_t buttons = 0;
  if (place_ == Place::kGame) {
    // Never asks the input system itself: the game's thread holds its lock while it waits for this one.
    for (uint32_t user = 0; user < guest_pads.size(); ++user) {
      const uint32_t pad = guest_pads[user];
      buttons |= pad;
      if (const uint32_t controller = pads::ControllerOf(user); controller < pressing_.size()) pressing_[controller] = pad != 0;
    }
  } else {
    pads::FindPlayerOne(*host_.input);
    for (rex::u32 user = 0; user < rex::hid::IInputSystem::kMaxUsers; ++user) {
      const auto pad = host_.input->GetState(user);
      const uint32_t held = pad ? WithStick(pad->state.buttons, pad->state.thumb_lx, pad->state.thumb_ly) : 0;
      buttons |= held;
      if (user < pressing_.size()) pressing_[user] = held != 0;
    }
  }
  TestInput& test = TestInput::Get();
  buttons |= test.Buttons();
  if (const std::string text = test.TakeText(); !text.empty()) io.AddInputCharactersUTF8(text.c_str());
  if (test.Pointing()) {
    ImVec2 at;
    const bool down = test.Click(at);
    at = ui_.At(at.x, at.y);
    io.AddMousePosEvent(at.x, at.y), io.AddMouseButtonEvent(0, down);
  }
  if (buttons_ == ~0u && buttons) return;
  if (buttons_ == ~0u) buttons_ = 0;
  const uint32_t pressed = buttons & ~buttons_, released = buttons_ & ~buttons;
  buttons_ = buttons;
  // Steam's desktop layout types Escape along with B, a moment before or after: that is one step back, not two.
  const bool back_key = ImGui::IsKeyPressed(ImGuiKey_Escape, false), back_button = pressed & rex::hid::kPadB;
  const bool again = ImGui::GetTime() - back_at_ < 0.15;
  if (back_key || back_button) back_at_ = ImGui::GetTime();
  // As keys, because the SDK switches ImGui's own gamepad input off. Only changes, so the real keyboard keeps working.
  if (Typing() && (pressed & (kUp | kDown | rex::hid::kPadB))) {  // leaves a text field, up and down also move on
    ImGui::ClearActiveID();
    if (pressed & rex::hid::kPadB) return;
  }
  for (const auto& [key, button] : kPadKeys) {
    if (pressed & button) io.AddKeyEvent(key, true);
    if (released & button) io.AddKeyEvent(key, false);
  }
  if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
    if (pressed & rex::hid::kPadB) question_ = {}, ImGui::ClosePopupsOverWindow(nullptr, false);
    return;
  }

  int turn = 0;
  if ((pressed & rex::hid::kPadLeftShoulder) || ImGui::IsKeyPressed(ImGuiKey_PageUp)) turn = -1;
  if ((pressed & rex::hid::kPadRightShoulder) || ImGui::IsKeyPressed(ImGuiKey_PageDown)) turn = 1;
  if (turn) Switch(turn);
  if (place_ == Place::kLauncher && (pressed & rex::hid::kPadStart)) start_ = true;
  const bool back = !again && ((back_key && !Typing()) || back_button);
  const bool both_sticks = (buttons & (rex::hid::kPadLeftThumb | rex::hid::kPadRightThumb)) ==
                               (rex::hid::kPadLeftThumb | rex::hid::kPadRightThumb) &&
                           (pressed & (rex::hid::kPadLeftThumb | rex::hid::kPadRightThumb));
  if (place_ == Place::kGame && (back || both_sticks || (pressed & rex::hid::kPadStart))) {
    Close();
  } else if (place_ == Place::kLauncher && back) {
    // Back from page to page, and from the first one to the button that closes the launcher.
    if (part_ == Part::kPages && page_ == Icon::kHome) {
      focus_quit_ = true;
    } else {
      if (!in_page_) page_ = Icon::kHome;
      focus_page_button_ = true;
    }
  }
}

bool GameMenu::Draw(ImGuiIO& io) {
  ReadPad(io);
  if (!open_) return true;
  account_.Poll(ImGui::GetTime());
  if (host_.updater && !updated_ && host_.updater->Get().stage == Updater::Stage::kInstalled) {
    updated_ = true, SaveSettings(), host_.updated();
  }
  if (unsaved_ && ImGui::GetTime() - changed_at_ > 0.7) SaveSettings();

  // The launcher is a window of its own, which the box fills. In the game the box lies over the dimmed picture.
  const bool in_game = place_ == Place::kGame;
  if (in_game) {
    // Smaller on a large display, full size on a handheld.
    const float zoom = std::clamp(1.0f - (io.DisplaySize.y - 800) / 1400, 0.8f, 1.0f);
    const ImVec2 area(1280 / zoom, 720 / zoom);
    ui_.Begin(io.DisplaySize, {640 - area.x / 2, 360 - area.y / 2}, area);
  } else {
    ui_.Begin(io.DisplaySize, {kBoxX, kBoxY}, {kBoxWidth, kBoxHeight});
  }
  ImDrawList& draw = *ImGui::GetWindowDrawList();
  draw.AddRectFilled({0, 0}, io.DisplaySize, in_game ? IM_COL32(8, 9, 12, 128) : color::kBar);
  const ImVec2 box = ui_.At(kBoxX, kBoxY), end = ui_.At(kBoxX + kBoxWidth, kBoxY + kBoxHeight);
  const float round = in_game ? ui_.S(16) : 0.0f;
  for (int i = in_game ? 12 : 0; i > 0; --i) {  // the shadow
    const float grow = ui_.S(float(i) * 3);
    draw.AddRectFilled({box.x - grow, box.y - grow + ui_.S(14)}, {end.x + grow, end.y + grow + ui_.S(14)},
                       IM_COL32(0, 0, 0, 11), ui_.S(16) + grow);
  }
  // The bar with the pages and the player and the line with the buttons are one dark frame around the page.
  const ImVec2 page = ui_.At(kBoxX + kNavWidth, kBoxY), foot = ui_.At(kBoxX + kNavWidth, kBoxY + kBoxHeight - kFooter);
  draw.AddRectFilled(box, end, color::kCard, round);
  draw.AddRectFilled(box, {page.x, end.y}, color::kBar, round, ImDrawFlags_RoundCornersLeft);
  draw.AddRectFilled(foot, end, color::kBar, round, ImDrawFlags_RoundCornersBottomRight);
  draw.AddRect(box, end, color::kEdge, round);

  const float sign = std::round(ui_.S(24));
  const ImVec2 corner = ui_.At(kBoxX + 22, kBoxY + (in_game ? 18 : 19)), sign_at(std::round(corner.x), std::round(corner.y));
  if (auto* logo = LogoPicture(int(sign))) draw.AddImage(logo->GetTexRef(), sign_at, {sign_at.x + sign, sign_at.y + sign});
  float x = ui_.At(kBoxX + 55, 0).x;
  constexpr std::string_view kName = "VECTOR EVOLVED";  // wide letters, closer together where the font itself is wide
  float letters = 0;
  for (const char c : kName) letters += ui_.Measure(12, {&c, 1}, true).x;
  const float gap = std::min(ui_.S(1.2f), (ui_.At(kBoxX + kNavWidth - 14, 0).x - x - letters) / float(kName.size()));
  for (const char c : kName) {
    ui_.Text({x, ui_.At(0, kBoxY + (in_game ? 23 : 15)).y}, 12, color::kText, {&c, 1}, true);
    x += ui_.Measure(12, {&c, 1}, true).x + gap;
  }
  if (!in_game) ui_.Text(ui_.At(kBoxX + 55, kBoxY + 32.5f), 11.5f, color::kDim, GW2_PORT_VERSION);
  // The bar, the page and the line below are areas of their own. The arrows between them are decided here and not by
  // ImGui, which would jump to whatever is closest.
  int arrow = 0;
  if (ImGui::IsWindowFocused()) {
    for (const auto& [key, button] : kPadKeys) {
      if (button <= kRight && ImGui::IsKeyPressed(key)) arrow = int(button);
    }
    if (arrow) ImGui::NavMoveRequestCancel();
  }
  float y = kBoxY + 62;
  const auto pages = Pages();
  int focus = -1;
  if (focus_button_ >= 0 && focus_button_ < int(pages.size())) page_ = pages[size_t(focus_button_)];  // up and down open the pages
  for (int i = 0; i < int(pages.size()); ++i, y += 45) {
    const Icon icon = pages[i];
    if ((focus_page_button_ && icon == page_) || focus_button_ == i) {
      ImGui::SetKeyboardFocusHere(), ImGui::SetNavCursorVisible(true), focus_page_button_ = false, focus_button_ = -1;
    }
    if (ui_.Navigation(icon, PageName(icon), ui_.At(kBoxX + 12, y), kNavWidth - 24, icon == page_)) {
      if (icon == page_ && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) enter_page_ = true;
      page_ = icon;
    }
    if (!ImGui::IsItemFocused()) continue;
    part_ = Part::kPages;
    if (enter_page_) page_ = icon;  // LB or RB
    if (arrow == kUp && i > 0) focus = i - 1;
    if (arrow == kDown && i + 1 < int(pages.size())) focus = i + 1;
    if (arrow == kDown && i + 1 == int(pages.size())) focus_play_ = true;
    if (arrow == kRight) page_ = icon, enter_page_ = true;
  }
  if (focus >= 0) focus_button_ = focus;  // in the next frame

  const ImVec2 who = ui_.At(kBoxX + 12, kBoxY + kBoxHeight - kFooter / 2 - 21);
  const auto beside = [&](float dx, float dy) { return ImVec2(who.x + ui_.S(dx), who.y + ui_.S(dy)); };
  const bool in = account_.SignedIn();
  draw.AddRectFilled(who, beside(42, 42), color::kTile, ui_.S(9));
  ui_.Text(beside(21, 11), 15, color::kText, in ? Initials(account_.Name()) : "?", true, Ui::Align::kCenter);
  ui_.Text(beside(54, 3), 13.5f, color::kText, in ? account_.Name() : "Not signed in");
  if (in) draw.AddCircleFilled(beside(58, 32), ui_.S(4), color::kOnline);
  ui_.Text(beside(in ? 69 : 54, 22), in ? 13.5f : 12.5f, color::kDim, in ? "Signed in" : "Scores stay on this PC");

  DrawFooter(arrow);
  if (open_) DrawPage();
  if (open_ && ui_.CloseButton(ui_.At(kBoxX + kBoxWidth - 42, kBoxY + 12))) {
    if (place_ == Place::kGame) Close(); else host_.quit();
  }

  if (open_) DrawConfirm();
  ui_.End();
  return true;
}

// What the buttons of a controller do.
void GameMenu::DrawHints(ImVec2 at) {
  ImDrawList& draw = *ImGui::GetWindowDrawList();
  struct Hint { const char *key, *text; };
  constexpr Hint kHints[] = {{"A", "Select"}, {"B", "Back"}, {"LB", nullptr}, {"RB", "Switch area"}};
  for (const Hint& hint : kHints) {
    const float key = ui_.Measure(12, hint.key, true).x + ui_.S(14);
    draw.AddRect(at, {at.x + key, at.y + ui_.S(19)}, IM_COL32(0x8a, 0x90, 0x9c, 255), ui_.S(9));
    ui_.Text({at.x + key / 2, at.y + ui_.S(1.5f)}, 12, IM_COL32(0xcf, 0xd3, 0xda, 255), hint.key, true, Ui::Align::kCenter);
    at.x += key + ui_.S(5);
    if (!hint.text) continue;
    ui_.Text({at.x, at.y}, 13.5f, IM_COL32(0xcf, 0xd3, 0xda, 255), hint.text);
    at.x += ui_.Measure(13.5f, hint.text).x + ui_.S(19);
  }
}

void GameMenu::DrawFooter(int arrow) {
  const float top = kBoxY + kBoxHeight - kFooter, right = kBoxX + kBoxWidth - 22;
  const bool in_game = place_ == Place::kGame;
  if (focus_play_) ImGui::SetKeyboardFocusHere(), ImGui::SetNavCursorVisible(true), focus_play_ = false;
  bool play = ui_.Button(in_game ? "Resume" : "Play", ui_.At(right - 220, top + 17), {220, 46}, true, 17, !game_.preparing);
  play |= std::exchange(start_, false);
  if (ImGui::IsItemFocused()) {
    part_ = Part::kFooter;
    if (arrow == kUp) enter_page_ = true;
    if (arrow == kLeft) focus_quit_ = true;
  }
  float free = right - 220 - 14;
  {
    const char* const quit = in_game ? "Quit game" : "Quit";
    const float width = std::ceil(ui_.Measure(15, quit).x / ui_.scale()) + 30;
    free -= width;
    if (std::exchange(focus_quit_, false)) ImGui::SetKeyboardFocusHere(), ImGui::SetNavCursorVisible(true);
    if (ui_.Button(quit, ui_.At(free, top + 21), {width, 38}, false)) {
      if (in_game) AskQuit(); else host_.quit();
    }
    if (ImGui::IsItemFocused()) {
      part_ = Part::kFooter;
      if (arrow == kUp) enter_page_ = true;
      if (arrow == kLeft) focus_page_button_ = true;
      if (arrow == kRight) focus_play_ = true;
    }
    free -= 14;
  }
  // The free part of the line tells what is going on.
  const float left = kBoxX + kNavWidth + 22;
  std::string text;
  ImU32 shade = color::kDim;
  if (game_.preparing) {
    ui_.Text(ui_.At(left, top + 17), 15, color::kText, "Preparing the game");
    const ImVec2 bar = ui_.At(left, top + 49), bar_end = ui_.At(free, top + 53);
    ImGui::GetWindowDrawList()->AddRectFilled(bar, bar_end, IM_COL32(0x56, 0x5c, 0x68, 255), ui_.S(2));
    ImGui::GetWindowDrawList()->AddRectFilled(bar, {bar.x + (bar_end.x - bar.x) * std::clamp(game_.progress, 0.01f, 1.0f), bar_end.y}, color::kAccent, ui_.S(2));
  } else if (game_.failed) {
    text = "The game could not be prepared. Try again, or open the log for details.", shade = color::kBad;
  } else if ((page_ == Icon::kOnline || page_ == Icon::kPlayer) && !account_.Said().text.empty()) {
    text = account_.Said().text, shade = account_.Said().good ? color::kText : color::kBad;
  } else if (restart_ && in_game) {
    text = "Some changes apply after a restart.";
  }
  if (!text.empty()) {
    const float wrap = ui_.S(free - left), height = ui_.Measure(13, text, false, wrap).y;
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ui_.S(13) * 1.33f, {ui_.At(left, 0).x, ui_.At(0, top + kFooter / 2).y - height / 2},
                                        shade, text.c_str(), nullptr, wrap);
  }
  if (text.empty() && !game_.preparing) DrawHints(ui_.At(left, top + kFooter / 2 - 9.5f));
  if (play && !game_.preparing) {
    if (in_game) Close(); else if (game_.problem.empty()) host_.play(); else page_ = Icon::kSystem;
  }
}

void GameMenu::DrawPage() {
  const float left = kBoxX + kNavWidth + 30;
  ui_.Text(ui_.At(left, kBoxY + 23), 23, color::kText, PageName(page_), true);
  // Wider than its content, so the frame around a focused control is not cut off.
  constexpr float kEdge = 10;
  const float top = kBoxY + 62, height = kBoxHeight - kFooter - 62 - 4;
  ImGui::SetCursorScreenPos(ui_.At(left - kEdge, top));
  const std::string id = std::string("##page") + PageName(page_);
  ImGui::BeginChild(id.c_str(), {ui_.S(kPageWidth + 2 * kEdge + 8), ui_.S(height)}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  ui_.BeginColumn({ui_.At(left, 0).x, ImGui::GetCursorScreenPos().y + ui_.S(8)}, page_ == Icon::kHome || page_ == Icon::kAchievements ? kPageWidth : kNarrow);
  // Left goes back to the pages when there is nothing further left, down goes on to the button below the page.
  ImGuiContext& gui = *ImGui::GetCurrentContext();
  if (left_from_ && gui.NavId == left_from_ && in_page_) focus_page_button_ = true;
  if (down_from_ && gui.NavId == down_from_ && in_page_) {
    if (ImGui::GetScrollY() < ImGui::GetScrollMaxY()) ImGui::SetScrollY(ImGui::GetScrollY() + ui_.S(81)); else focus_play_ = true;
  }
  enter_side_ = right_from_ && gui.NavId == right_from_ && in_page_ && page_ == Icon::kHome;
  left_from_ = right_from_ = down_from_ = 0;
  if (std::exchange(enter_page_, false)) ImGui::SetKeyboardFocusHere(), ImGui::SetNavCursorVisible(true);
  switch (page_) {
    case Icon::kHome: Home(); break;
    case Icon::kOnline: Online(); break;
    case Icon::kBoards: Boards(); break;
    case Icon::kPlayer: Player(); break;
    case Icon::kAchievements: Achievements(); break;
    case Icon::kDisplay: Display(); break;
    case Icon::kSound: Sound(); break;
    case Icon::kControls: Controls(); break;
    default: System(); break;
  }
  in_page_ = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);
  if (in_page_) part_ = Part::kPage, entered_empty_ = false;
  if (in_page_ && !Typing() && ImGui::IsKeyPressed(ImGuiKey_DownArrow)) down_from_ = gui.NavId;
  if (in_page_ && !ui_.Stepped() && !Typing() && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) left_from_ = gui.NavId;
  if (in_page_ && !ui_.Stepped() && !Typing() && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) right_from_ = gui.NavId;
  ImGui::EndChild();
}

void GameMenu::DrawConfirm() {
  if (std::exchange(ask_, false)) ImGui::OpenPopup("##question");
  ImGui::SetNextWindowPos(ui_.At(640, 340), ImGuiCond_Always, {0.5f, 0.5f});
  ImGui::SetNextWindowSize({ui_.S(420), ui_.S(168)});
  ImGui::PushStyleColor(ImGuiCol_PopupBg, color::kCard);
  ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 120));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, ui_.S(14)), ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
  if (ImGui::BeginPopupModal("##question", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
    const ImVec2 at = ImGui::GetWindowPos();
    const auto inside = [&](float x, float y) { return ImVec2(at.x + ui_.S(x), at.y + ui_.S(y)); };
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ui_.S(16) * 1.33f, inside(24, 26), color::kText, question_.text.c_str(), nullptr, ui_.S(372));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(), ImGui::SetNavCursorVisible(true);
    const float width = (372.0f - 12.0f * float(question_.answers.size())) / float(question_.answers.size() + 1);
    const bool no = ui_.Button("Cancel", inside(24, 106), {width, 40}, false);
    int pressed = -1;
    for (size_t i = 0; i < question_.answers.size(); ++i) {
      if (ui_.Button(question_.answers[i].button.c_str(), inside(24 + (width + 12) * float(i + 1), 106), {width, 40}, true)) pressed = int(i);
    }
    if (no || pressed >= 0 || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    if (pressed >= 0) std::exchange(question_, {}).answers[size_t(pressed)].action();
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(2);
}

}  // namespace gw2::menu
