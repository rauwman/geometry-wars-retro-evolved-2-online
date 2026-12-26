// What is on the pages of the menu.
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <thread>

#include <imgui_internal.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include <rex/app/app.h>
#include <rex/logging/log_category.h>
#include <rex/settings_registry.h>

#include "game_copy.h"
#include "game_menu.h"
#include "graphics_cards.h"
#include "menu_parts.h"
#include "overlays.h"
#include "pads.h"
#include "picture.h"
#include "pictures.h"
#include "steam_shortcut.h"
#include "updater.h"

namespace gw2::menu {
namespace {
constexpr const char* kPrivacyPage = "https://gw2.rauwman.org/privacy";

// The modes in the order of the game's menu, with the number of each one's leaderboard.
struct Mode {
  const char* name;
  uint32_t view;
};
constexpr Mode kModes[] = {{"Deadline", 0}, {"King", 5}, {"Evolved", 1}, {"Pacifism", 4}, {"Waves", 3}, {"Sequence", 2}};

std::string WithCommas(int64_t value) {
  std::string text = std::to_string(value);
  for (int at = int(text.size()) - 3; at > (value < 0 ? 1 : 0); at -= 3) text.insert(size_t(at), ",");
  return text;
}

std::string Date(uint64_t seconds) {
  const auto time = std::time_t(seconds);
  std::tm local{};
#ifdef _WIN32
  if (localtime_s(&local, &time) != 0) return "Unlocked";
#else
  if (!localtime_r(&time, &local)) return "Unlocked";
#endif
  constexpr const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  return std::string(kMonths[local.tm_mon]) + " " + std::to_string(local.tm_mday) + ", " + std::to_string(local.tm_year + 1900);
}

// Opens a folder or a web page with the program the player uses for it.
void OpenOutside(const std::filesystem::path& what) {
#ifdef _WIN32
  ShellExecuteW(nullptr, L"open", what.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
  std::thread([text = what.string()] {
    if (text.find('\'') == text.npos && std::system(("xdg-open '" + text + "' >/dev/null 2>&1").c_str())) {}
  }).detach();
#endif
}
void OpenFolder(const std::filesystem::path& folder) {
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  OpenOutside(folder);
}

template <size_t N>
void Clear(std::array<char, N>& text) { text.fill(0); }
}  // namespace

void GameMenu::Volume() {
  int volume = int(std::lround(Number("apu.gain") * 100));
  if (ui_.Slider("Volume", volume)) Set("apu.gain", std::to_string(volume / 100.0));
}
void GameMenu::Fullscreen() {
  bool on = Switched("ui.fullscreen");
  if (ui_.Switch("Fullscreen", nullptr, on)) Set("ui.fullscreen", on ? "true" : "false");
}
void GameMenu::Vibration() {
  bool on = Switched("hid.vibration");
  if (ui_.Switch("Vibration", "The original game never vibrates.", on)) Set("hid.vibration", on ? "true" : "false");
}
void GameMenu::FrameRateShown() {
  bool on = Switched("game.show_frame_rate");
  if (!ui_.Switch("Show frame rate", nullptr, on)) return;
  Set("game.show_frame_rate", on ? "true" : "false");
  if (place_ == Place::kGame) ShowFrameRate(*host_.ui, Font(), on);
}
void GameMenu::Glow() {
  static const std::vector<std::string> kGlows = {"original", "reduced", "off"};
  int glow = int(std::ranges::find(kGlows, Setting("game.glow")) - kGlows.begin());
  if (ui_.Picker("Glow", nullptr, {"Original", "Reduced", "Off"}, glow)) {
    Set("game.glow", kGlows[size_t(glow)]), picture::SetGlow(kGlows[size_t(glow)]);
  }
}
void GameMenu::HdrSwitch(const char* hint) {
  const bool possible = picture::HdrPossible();
  bool on = possible && Switched("gpu.xenos.hdr");
  if (ui_.Switch("HDR", possible ? hint : "Not available on this display or desktop.", on, possible)) Set("gpu.xenos.hdr", on ? "true" : "false");
}
void GameMenu::ModePicker() {
  std::vector<std::string> names;
  for (const Mode& mode : kModes) names.emplace_back(mode.name);
  ui_.Picker("Mode", nullptr, names, mode_);
}

void GameMenu::Rows(bool friends, size_t most, bool reachable) {
  const online::BoardsSnapshot* boards = account_.Boards();
  if (!boards) return ui_.Paragraph(account_.BoardsFailed() || !account_.HasServer() ? "Could not reach the server." : "Loading...");
  const auto found = boards->views.find(kModes[mode_].view);
  const online::ServerBoard* board = found == boards->views.end() ? nullptr : &found->second;
  if (!board || (friends ? board->friends : board->rows).empty()) return ui_.Paragraph("No scores yet.");
  const auto& rows = friends ? board->friends : board->rows;
  int id = 0;
  bool own_seen = false;
  const auto line = [&](const online::BoardRow& row, uint32_t rank) {
    const bool own = !boards->me.empty() && row.xuid == boards->me;
    own_seen |= own;
    ui_.BoardRow(id++, std::to_string(rank), row.name, WithCommas(row.score), own, reachable);
  };
  // In a short list the player's own row takes the last place when it would be further down.
  const auto own = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return !boards->me.empty() && row.xuid == boards->me; });
  const bool below = size_t(own - rows.begin()) >= most && own != rows.end();
  for (size_t i = 0; i < std::min(rows.size(), below ? most - 1 : most); ++i) line(rows[i], rows[i].rank ? rows[i].rank : uint32_t(i + 1));
  if (below) line(*own, own->rank ? own->rank : uint32_t(own - rows.begin() + 1));
  if (friends || own_seen || rows.size() > most) return;
  if (!board->around.empty()) ui_.BoardRow(id++, "", "...", "", false, false);
  for (const auto& row : board->around) line(row, row.rank);
}

void GameMenu::Home() {
  const ImVec2 top = ImGui::GetCursorScreenPos();
  const float x = ui_.At(kBoxX + kNavWidth + 30, 0).x, y = top.y + ui_.S(8);
  ui_.BeginColumn({x, y}, 326);
  ui_.Caption("Quick settings");
  Volume(), Fullscreen(), FrameRateShown();
  if (place_ == Place::kLauncher) HdrSwitch(nullptr);  // the game takes it when it starts
  Vibration();
  const float left_bottom = ImGui::GetCursorScreenPos().y;
  const ImGuiWindow& window = *ImGui::GetCurrentWindow();
  const bool first_column = window.Pos.x + window.NavRectRel[0].Max.x < x + ui_.S(360);
  ui_.BeginColumn({x + ui_.S(394), y}, kPageWidth - 394);
  if (std::exchange(enter_side_, false) && first_column) ImGui::SetKeyboardFocusHere(), ImGui::SetNavCursorVisible(true);
  ui_.Caption("Leaderboard");
  if (account_.SignedIn()) {  // the server shows its boards to accounts only
    ModePicker();
    ui_.Space(4);
    Rows(true, 5, false);
  } else if (place_ == Place::kGame) {
    ui_.Paragraph("Sign in to see the leaderboard.");
  }
  const auto* friends = account_.Friends();
  const size_t requests = account_.SignedIn() && friends ? friends->incoming.size() : 0;
  if (requests) {
    ui_.Divider(18);
    const std::string text = std::to_string(requests) + (requests == 1 ? " friend request" : " friend requests");
    if (ui_.ActionRow(text.c_str(), nullptr, "Show")) page_ = Icon::kOnline, online_tab_ = 0;
  } else if (!account_.SignedIn() && place_ == Place::kLauncher) {
    if (ui_.ActionRow("Play for the leaderboard", "Create a name or sign in.", "Online")) page_ = Icon::kOnline;
  }
  if (place_ == Place::kLauncher && host_.updater) {
    if (const auto update = host_.updater->Get(); !update.version.empty() && update.stage != Updater::Stage::kNewest) ui_.Divider(18), Update(false);
  }
  const float bottom = std::max(left_bottom, ImGui::GetCursorScreenPos().y);
  ImGui::GetWindowDrawList()->AddLine({x + ui_.S(360), y}, {x + ui_.S(360), bottom}, color::kDivider);
}

void GameMenu::Online() {
  if (std::exchange(was_signed_in_, account_.SignedIn()) != account_.SignedIn()) focus_page_button_ = true;
  if (!account_.SignedIn()) {
    if (place_ == Place::kGame) return ui_.Paragraph("Not signed in. You can sign in from the launcher, before the game starts.");
    return SignedOut();
  }
  if (ui_.Tabs("account", {"Friends", "Account"}, online_tab_)) account_.Say({});
  online_tab_ == 0 ? Friends() : Account();
}

void GameMenu::SignedOut() {
  const online::LoginInfo* login = account_.Login();
  const bool mail = login && login->available, busy = account_.Busy();
  std::vector<std::string> tabs = {"New name", "Account key"};
  if (mail) tabs.insert(tabs.begin() + 1, "E-mail");
  sign_tab_ = std::min(sign_tab_, int(tabs.size()) - 1);
  if (ui_.Tabs("sign", tabs, sign_tab_)) account_.Say({}), Clear(password_);
  bool go = false;
  if (sign_tab_ == 0) {
    ui_.Paragraph("Pick a name for the global leaderboard. It is shown in the game and on the website.");
    ui_.Field("##name", "Online name", name_.data(), 16, false, nullptr, &go);
    using Kind = online::OnlineAccount::NameStatus::Kind;
    const auto status = account_.HasServer() ? account_.CheckedName(name_.data(), ImGui::GetTime())
                                             : online::OnlineAccount::NameStatus{"Could not reach the server.", Kind::kBad};
    ui_.Paragraph(status.text, status.kind == Kind::kFree ? color::kAccent : status.kind == Kind::kBad ? color::kBad : color::kDim, 13);
    const bool can = status.kind == Kind::kFree && !busy;
    if ((ui_.WideButton("Create online name", true, can) || go) && can) account_.CreateName(name_.data());
    ui_.Paragraph("Up to 15 characters. Choose carefully: it cannot be changed.", color::kDim, 12.5f);
  } else if (mail && sign_tab_ == 1) {
    ui_.Paragraph("If you added an e-mail address to your account.");
    ui_.Field("##email", "E-mail address", email_.data(), email_.size());
    ui_.Field("##password", "Password", password_.data(), password_.size(), true, nullptr, &go);
    const bool address = email_[0] != 0;
    if ((ui_.WideButton("Sign in", true, address && password_[0] && !busy) || go) && address && password_[0] && !busy) {
      account_.SignIn(email_.data(), password_.data()), Clear(password_);
    }
    if (ui_.WideButton("Forgot password", false, address && !busy)) account_.ForgotPassword(email_.data());
  } else {
    ui_.Paragraph("Name from before a reinstall? Paste your account key.");
    ui_.Field("##key", "Account key", key_.data(), key_.size(), true, nullptr, &go);
    const bool can = key_[0] && !busy && account_.HasServer();
    if ((ui_.WideButton("Restore account", true, can) || go) && can) account_.Restore(key_.data()), Clear(key_);
  }
}

void GameMenu::Friends() {
  const bool busy = account_.Busy();
  bool send = false;
  ui_.Field("##friend", "Player name", friend_.data(), friend_.size(), false, "Send request", &send, friend_[0] && !busy);
  if (send) account_.SendRequest(friend_.data()), Clear(friend_);
  const online::FriendsOverview* friends = account_.Friends();
  if (!friends) return ui_.Paragraph("Loading...");
  using enum online::FriendAction;
  // The id keeps two lists with the same player apart.
  const auto label = [](const online::Person& person, const char* list) { return person.name + "##" + list + person.xuid; };
  if (!friends->incoming.empty()) ui_.Space(8), ui_.Caption("Requests");
  for (const auto& person : friends->incoming) {
    const int pressed = ui_.ActionRow(label(person, "in").c_str(), nullptr, {"Accept", "Decline"}, !busy);
    if (pressed >= 0) account_.Answer(pressed == 0 ? kAccept : kDecline, person);
  }
  if (!friends->outgoing.empty()) ui_.Space(8), ui_.Caption("Sent requests");
  for (const auto& person : friends->outgoing) {
    if (ui_.ActionRow(label(person, "out").c_str(), nullptr, "Cancel request", !busy)) account_.Answer(kCancel, person);
  }
  ui_.Space(8), ui_.Caption("Friends");
  if (friends->friends.empty()) ui_.Paragraph("No friends yet.");
  for (const auto& person : friends->friends) {
    if (ui_.ActionRow(label(person, "friend").c_str(), nullptr, "Remove", !busy)) {
      Ask("Remove " + person.name + " from your friends?", "Remove", [this, person] { account_.Answer(kRemove, person); });
    }
  }
}

void GameMenu::Account() {
  const bool busy = account_.Busy();
  if (ui_.ActionRow("Account key", "Private. Keep it: with it a reinstalled game gets this name back.", "Copy key")) {
    ImGui::SetClipboardText(account_.Key().c_str());
    account_.Say("Account key copied. Keep it somewhere safe and private.");
  }
  if (const online::LoginInfo* login = account_.Login(); login && login->available) {
    if (login->email.empty()) {
      if (ui_.ActionRow("E-mail sign-in", login->pending ? "Waiting for you to open the link in the mail." : "Optional. Signs you in on other devices.", "Set up")) {
        email_open_ = !email_open_;
      }
      if (email_open_) {
        bool go = false;
        const bool can = email_[0] && password_[0] && !busy;
        ui_.Field("##new-email", "E-mail address", email_.data(), email_.size());
        ui_.Field("##new-password", "Password, at least 10 characters", password_.data(), password_.size(), true,
                  login->pending ? "Send again" : "Send confirmation mail", &go, can);
        if (go) account_.SetEmail(email_.data(), password_.data()), Clear(password_);
      }
    } else {
      if (ui_.ActionRow(login->email.c_str(), "Signs you in on other devices. Never shown to other players.", "Remove e-mail", !busy)) {
        Ask("Remove the e-mail address and the password from your account?", "Remove", [this] { account_.RemoveEmail(); });
      }
      bool go = false;
      ui_.Field("##password", "New password, at least 10 characters", password_.data(), password_.size(), true, "Save password", &go, password_[0] && !busy);
      if (go) account_.SetPassword(password_.data()), Clear(password_);
    }
  }
  // The server has this page only together with the e-mail sign-in.
  if (const online::LoginInfo* login = account_.Login(); login && login->available &&
      ui_.ActionRow("Privacy", "What the server stores, why and for how long.", "Open")) OpenOutside(kPrivacyPage);
  if (place_ == Place::kGame) return;  // the saves of the account are in use
  ui_.Divider();
  if (ui_.ActionRow("Sign out", "Your name stays reserved on the server.", "Sign out", !busy)) {
    Ask("Sign out of the leaderboard on this PC?", "Sign out", [this] { account_.SignOut(); });
  }
  if (ui_.ActionRow("Delete account", "Removes your name, scores, achievements and friends from the server for good.", "Delete", !busy)) {
    Ask("Delete your online account for good?", "Delete account", [this] { account_.Delete(); });
  }
}

void GameMenu::Boards() {
  ModePicker();
  ui_.Space(6);
  ui_.Tabs("who", {"Friends", "Global"}, who_);
  if (!account_.SignedIn()) return ui_.Paragraph(who_ == 0 ? "Sign in to see your friends." : "Sign in to see the leaderboard.");
  Rows(who_ == 0, 1000, true);
}

// The card of a player, opened from a row of the game's leaderboard.
void GameMenu::Player() {
  const online::PlayerProfile* player = account_.Player();
  if (!player) return ui_.Paragraph(account_.PlayerFailed() ? "This player could not be loaded." : "Loading...");
  if (std::exchange(enter_player_, false)) enter_page_ = true;  // in the next picture, the button below the page has the focus now
  const online::Person person{player->xuid, player->name};
  const std::string since = "Member since " + online::MonthAndYear(player->member_since);
  const bool busy = account_.Busy();
  switch (player->relation) {
    case online::Relation::kSelf: ui_.ValueRow(player->name.c_str(), since.c_str(), "You"); break;
    case online::Relation::kSent: ui_.ValueRow(player->name.c_str(), since.c_str(), "Request sent"); break;
    case online::Relation::kFriends:
      if (ui_.ActionRow(player->name.c_str(), since.c_str(), "Remove friend", !busy)) {
        Ask("Remove " + person.name + " from your friends?", "Remove", [this, person] { account_.Answer(online::FriendAction::kRemove, person); });
      }
      break;
    case online::Relation::kNone:
      if (ui_.ActionRow(player->name.c_str(), since.c_str(), "Add friend", !busy)) account_.SendRequest(person.name);
      break;
  }
  if (player->overall_rank) ui_.ValueRow("Overall rank", nullptr, ("#" + std::to_string(*player->overall_rank)).c_str());
  ui_.Space(8), ui_.Caption("Records");
  for (const Mode& mode : kModes) {
    const auto& record = player->records[mode.view];
    const std::string score = record ? WithCommas(record->score) + "   #" + std::to_string(record->rank) : "No score yet";
    if (!record || !record->replay) {
      ui_.ValueRow(mode.name, score.c_str(), "");
    } else if (ui_.ActionRow(mode.name, score.c_str(), (std::string("Watch replay##") + mode.name).c_str())) {
      Close();
      if (host_.watch) host_.watch(mode.view);
      return;
    }
  }
}

void GameMenu::Achievements() {
  if (achievements_.empty()) {
    return ui_.Paragraph("Press Play to start the game. Achievements are listed here the next time the launcher opens.");
  }
  const auto unlocked = std::count_if(achievements_.begin(), achievements_.end(), [](const auto& a) { return a.unlocked_at != 0; });
  ui_.Progress((std::to_string(unlocked) + " of " + std::to_string(achievements_.size()) + " unlocked").c_str(), float(unlocked) / float(achievements_.size()));
  for (size_t i = 0; i < achievements_.size(); ++i) {
    const AchievementLine& line = achievements_[i];
    const bool open = line.unlocked_at != 0;
    ui_.Card(int(i), Picture(line.picture, !open), line.name.c_str(), line.hint.c_str(), open ? Date(line.unlocked_at).c_str() : "", !open);
  }
}

int GameMenu::Pick(const char* label, const char* hint, std::vector<std::string> names, const std::vector<int>& values, int now, const char* other) {
  int at = int(std::find(values.begin(), values.end(), now) - values.begin());
  if (at == int(values.size())) names.push_back(std::to_string(now) + other);  // set by hand in the file
  return ui_.Picker(label, hint, names, at) && at < int(values.size()) ? values[size_t(at)] : -1;
}

// The displays by number and name. The setting is 0 for the main one, whichever number it has.
void GameMenu::Monitor() {
  const auto displays = host_.ui->GetDisplays();
  if (displays.size() < 2) return;
  const auto first = std::ranges::find_if(displays, [](const auto& display) { return display.x == 0 && display.y == 0; });
  const int main = first == displays.end() ? 0 : int(first - displays.begin()), set = int(Number("ui.monitor"));
  std::vector<std::string> names;
  for (size_t i = 0; i < displays.size(); ++i) {
    names.push_back(std::to_string(i + 1) + (displays[i].name.empty() ? "" : "  " + displays[i].name) + (int(i) == main ? " (main)" : ""));
  }
  int at = set > 0 && set <= int(displays.size()) ? set - 1 : main;
  if (!ui_.Picker("Monitor", nullptr, names, at)) return;
  Set("ui.monitor", std::to_string(at == main ? 0 : at + 1));
  if (host_.frame_rate_changed) host_.frame_rate_changed();
}

// The size of the picture, up to the one of the display, and how much larger it is drawn before it is made smaller.
// The renderer knows only the product, in quarters of 720p; Direct3D 12 takes whole steps.
void GameMenu::Resolution() {
  constexpr int kQuarter = 180, kMostQuarters = 24;
  constexpr int kHeights[] = {720, 900, 1080, 1440, 1800, 2160, 2880, 4320};
  const auto displays = host_.ui->GetDisplays();
  const auto monitor = size_t(Number("ui.monitor"));
  int most = 1080;
  if (!displays.empty()) most = int(displays[monitor && monitor <= displays.size() ? monitor - 1 : 0].height);
  int quarters = int(Number("gpu.xenos.native_scale_quarters"));
  if (!quarters) quarters = 4 * int(Number("gpu.resolution_scale_x"));
  int height = int(Number("game.resolution")), percent = int(Number("game.supersampling"));
  if ((height * percent + 50 * kQuarter) / (100 * kQuarter) != quarters) height = quarters * kQuarter, percent = 100;  // set by hand

  unsigned x = 16, y = 9;
  std::sscanf(Setting("game.aspect_ratio").c_str(), "%u:%u", &x, &y);
  std::vector<int> heights;
  std::vector<std::string> names;
  for (const int one : kHeights) {
    if (one > std::max(most, 720) && one != height) continue;
    heights.push_back(one), names.push_back(std::to_string(y ? one * int(x) / int(y) : one * 16 / 9) + " x " + std::to_string(one));
  }
  bool changed = false;
  if (const int chosen = Pick("Resolution", "Up to the size of your display.", names, heights, height, "p"); chosen >= 0) height = chosen, changed = true;
  std::vector<int> factors = {100};
  names = {"Off"};
  if (height * 3 / 2 <= kMostQuarters * kQuarter) factors.push_back(150), names.push_back("x 1.5");
  if (height * 2 <= kMostQuarters * kQuarter) factors.push_back(200), names.push_back("x 2");
  if (std::ranges::find(factors, percent) == factors.end()) percent = 100;
  if (const int chosen = Pick("Supersampling", "Draws the picture larger, then shrinks it. Smoother edges, but needs a much faster graphics card.", names, factors, percent, " %"); chosen >= 0) percent = chosen, changed = true;
  if (!changed) return;
  quarters = (height * percent + 50 * kQuarter) / (100 * kQuarter);
  const std::string whole = std::to_string(std::min((quarters + 3) / 4, 7));
  Set("game.resolution", std::to_string(height)), Set("game.supersampling", std::to_string(percent));
  Set("gpu.resolution_scale_x", whole), Set("gpu.resolution_scale_y", whole);
  Set("gpu.xenos.native_scale_quarters", std::to_string(quarters));
  restart_ = NeedsRestart();
}

void GameMenu::Display() {
  const bool in_game = place_ == Place::kGame;
  Fullscreen();
  if (!in_game) Monitor();
  Resolution();
  if (!in_game) {
    static const std::vector<std::string> kShapes = {"16:9", "16:10", "21:9", "32:9", "4:3", "5:4"};
    std::vector<std::string> shapes = kShapes;
    int at = int(std::ranges::find(shapes, Setting("game.aspect_ratio")) - shapes.begin());
    if (at == int(shapes.size())) shapes.push_back(Setting("game.aspect_ratio"));
    if (ui_.Picker("Aspect ratio", "Rounds play the same in every shape.", shapes, at)) Set("game.aspect_ratio", shapes[size_t(at)]);
  }
  if (const int rate = Pick("Frame rate", "The game itself always runs at the same speed.",
                            {"Same as display", "60 FPS", "120 FPS", "144 FPS", "240 FPS", "No limit"}, {0, 60, 120, 144, 240, 1000},
                            int(Number("game.frame_rate")), " FPS"); rate >= 0) {
    Set("game.frame_rate", std::to_string(rate));
    if (host_.frame_rate_changed) host_.frame_rate_changed();
  }
#ifdef _WIN32  // Linux always waits, see main.cpp
  if (bool on = Switched("gpu.vsync"); !in_game && ui_.Switch("V-sync", "With G-Sync or FreeSync, turn this off and set Frame rate to Same as display. Otherwise leave it on.", on)) {
    Set("gpu.vsync", on ? "true" : "false");
    if (host_.frame_rate_changed) host_.frame_rate_changed();
  }
#endif
  FrameRateShown();
  Glow();
  if (!in_game) {
    bool smooth = Setting("gpu.xenos.swap_post_effect") != "none";
    if (ui_.Switch("Smooth edges", "Slightly softer picture.", smooth)) Set("gpu.xenos.swap_post_effect", smooth ? "fxaa" : "none");
#ifdef _WIN32
    const std::vector<std::string> drivers = {"any", "vulkan", "d3d12"};
    int at = int(std::ranges::find(drivers, Later("gpu.driver")) - drivers.begin());
    if (ui_.Picker("Graphics API", "Try the other one if the picture is wrong or the game does not start.", {"Automatic", "Vulkan", "Direct3D 12"}, at)) {
      ChooseDriver(drivers[size_t(at)]);
    }
#endif
    GraphicsCard();
  }
  Hdr();
}

// Only where there is a choice.
void GameMenu::GraphicsCard() {
  const size_t api = Later("gpu.driver") == "d3d12" ? 1 : 0;
  const char* setting = api ? "gpu.d3d12.adapter" : "gpu.vulkan.device";
  auto& found = cards_[api];
  auto& looking = looking_for_cards_[api];
  if (found.empty() && !looking.valid()) looking = std::async(std::launch::async, ListGraphicsCards, api == 1);
  if (found.empty() && looking.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    found = looking.get();
    if (found.empty()) found = {""};
  }
  if (found.size() < 2) return;
  std::vector<std::string> names = {"Automatic"};
  names.insert(names.end(), found.begin(), found.end());
  int at = std::clamp(std::atoi(Later(setting).c_str()) + 1, 0, int(names.size()) - 1);
  if (ui_.Picker("Graphics card", nullptr, names, at)) SetLater(setting, std::to_string(at - 1));
}

void GameMenu::Hdr() {
  const bool in_game = place_ == Place::kGame;
  const bool on = picture::HdrPossible() && Switched("gpu.xenos.hdr");
  if (in_game && !on) return;
  ui_.Divider(), ui_.Caption("HDR");
  if (!in_game) HdrSwitch("Needs an HDR display with HDR turned on in the system settings.");
  if (!picture::HdrPossible() || !Switched("gpu.xenos.hdr")) return;
  static const std::vector<std::string> kBlendings = {"smooth", "vivid", "shadowed", "original"};
  int blending = int(std::ranges::find(kBlendings, Setting("game.hdr_blending")) - kBlendings.begin());
  if (ui_.Picker("Blending", "How enemies stand out from bright explosions.", {"Smooth", "Vivid", "Shadowed", "Original"}, blending)) {
    Set("game.hdr_blending", kBlendings[size_t(blending)]);
    if (in_game) picture::SetHdrBlending(kBlendings[size_t(blending)]);
  }
  if (in_game) return;
  const auto nits = [this](const char* label, const char* hint, const char* automatic, std::vector<int> values, const char* setting) {
    std::vector<std::string> names = {automatic};
    for (const int value : values) names.push_back(std::to_string(value) + " nits");
    values.insert(values.begin(), 0);
    if (const int value = Pick(label, hint, names, values, int(Number(setting)), " nits"); value >= 0) Set(setting, std::to_string(value));
  };
  nits("White", "Brightness of normal white.", "Same as Windows", {100, 150, 200, 250, 300, 350, 400, 450, 500}, "gpu.xenos.hdr_white");
  nits("Peak", "Brightest light your display can show.", "Same as display", {400, 600, 800, 1000, 1200, 1500, 2000, 3000, 4000}, "gpu.xenos.hdr_peak");
  const auto percent = [this](const char* label, int most, const char* setting) {
    int value = int(std::lround(Number(setting) * 100));
    if (ui_.Slider(label, value, most)) Set(setting, std::to_string(value / 100.0));
  };
  percent("Strength", 200, "gpu.xenos.hdr_strength");
  percent("Color in bright light", 100, "gpu.xenos.hdr_saturation");
}

void GameMenu::Sound() {
  Volume();
  bool mute = Switched("apu.mute_unfocused");
  if (ui_.Switch("Mute in background", nullptr, mute)) Set("apu.mute_unfocused", mute ? "true" : "false");
}

void GameMenu::Players() {
  pads::Order order = pads::kConnected;
  bool automatic = !pads::ParseOrder(Setting("game.player_order"), order);
  if (automatic) {  // shows who plays with what now
    for (uint32_t player = 0; player < order.size(); ++player) order[player] = uint8_t(pads::ControllerOf(player));
  }
  const auto save = [&] {
    Set("game.player_order", automatic ? "" : pads::OrderText(order));
    pads::Configure(Setting("game.player_order"), Setting("game.buttons"));
  };
  ui_.Divider(), ui_.Caption("Controllers");
  if (ui_.Switch("Choose player 1 automatically", "The first controller to press a button is player 1.", automatic)) save();
  std::vector<std::string> names;
  for (uint32_t i = 0; i < order.size(); ++i) {
    const std::string_view name = pads::ControllerName(i);
    names.push_back(std::to_string(i + 1) + "  " + std::string(name.empty() ? "Not connected" : name));
  }
  for (size_t player = 0; player < order.size(); ++player) {
    int controller = order[player];
    const std::string label = "Player " + std::to_string(player + 1);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (ui_.Picker(label.c_str(), nullptr, names, controller)) {  // a choice ends the automatic order
      automatic = false, pads::Swap(order, player, uint8_t(controller)), save();
    }
    const float middle = (at.y + ImGui::GetCursorScreenPos().y) / 2;
    if (pressing_[order[player]]) {
      ImGui::GetWindowDrawList()->AddCircleFilled({at.x + ui_.Measure(15, label).x + ui_.S(14), middle}, ui_.S(4.5f), color::kAccent);
    }
  }
  ui_.Paragraph("Press a button on a controller. The dot shows which player it belongs to.", color::kDim, 13);
}

void GameMenu::Buttons() {
  static const std::vector<std::string> kNames = {"A", "B", "X", "Y", "LB", "RB", "LT", "RT", "Back", "Start", "Left stick press", "Right stick press"};
  pads::Buttons buttons = pads::kNormal;
  pads::ParseButtons(Setting("game.buttons"), buttons);
  const auto save = [&] {
    Set("game.buttons", buttons == pads::kNormal ? "" : pads::ButtonsText(buttons));
    pads::Configure(Setting("game.player_order"), Setting("game.buttons"));
  };
  ui_.Caption("Buttons");
  ui_.Paragraph("Left: the button in the game. Right: the button you press. This menu always uses the standard buttons.", color::kDim, 13);
  for (size_t i = 0; i < buttons.size(); ++i) {
    int pressed = buttons[i];
    if (ui_.Picker(kNames[i].c_str(), nullptr, kNames, pressed)) pads::Swap(buttons, i, uint8_t(pressed)), save();
  }
  if (ui_.WideButton("Reset buttons", false, buttons != pads::kNormal)) buttons = pads::kNormal, save();
}

void GameMenu::Controls() {
  Vibration();
  Players();
  ui_.Divider();
  if (place_ == Place::kLauncher) {  // the game reads them when it starts
    for (int i = 0; i < int(names_.size()); ++i) {
      const std::string player = std::to_string(i + 1);
      if (i == 0 && account_.SignedIn()) {
        ui_.ValueRow("Player 1 name", "Your online name.", account_.Name().c_str());
        continue;
      }
      ui_.Paragraph("Player " + player + " name", color::kText);
      if (ui_.Field(("##player" + player).c_str(), i ? "Shown in local multiplayer." : "Shown in the game.", names_[size_t(i)].data(), names_[size_t(i)].size())) {
        Set(("game.player_" + player + "_name").c_str(), names_[size_t(i)].data());
      }
    }
    ui_.Divider();
  }
  Buttons();
  ui_.Divider();
  ui_.Caption("Menus with keyboard and mouse");
  ui_.ValueRow("Arrows or WASD", nullptr, "Move");
  ui_.ValueRow("Enter or left click", nullptr, "Select");
  ui_.ValueRow("Escape or right click", nullptr, "Back");
  ui_.Paragraph("Rounds are played with a controller.", color::kDim, 13);
}

// The entry in the player's Steam library.
void GameMenu::Steam() {
  if (adding_.valid() && adding_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    steam_problem_ = adding_.get(), steam_added_ = steam_problem_.empty();
  }
  if (!steam_found_) return;
#ifdef _WIN32
  constexpr const char* kAdded = nullptr;
#else
  constexpr const char* kAdded = "Restart Steam once to see the pictures.";
#endif
  if (in_steam_ || steam_added_) return ui_.ValueRow("Steam", steam_added_ ? kAdded : nullptr, "In your library");
  const bool busy = adding_.valid();
  if (!ui_.ActionRow("Steam", steam_problem_.empty() ? "Adds the game to your Steam library." : steam_problem_.c_str(), busy ? "Adding..." : "Add to Steam", !busy)) return;
  const auto add = [this] { adding_ = std::async(std::launch::async, steam::Add, host_.saves, [copy = host_.game_copy()](const char* name) { return copy.empty() ? std::string() : ReadGameFile(copy, name); }); };
  if (steam::MustRestart()) Ask("Steam will restart to add the game.", "Add", add); else add();
}

void GameMenu::System() {
  if (ui_.ActionRow("Game", game_.problem.empty() ? "Checked and ready" : game_.problem.c_str(), "Change", !game_.preparing)) host_.change_game();
  bool shown = Switched("game.show_launcher");
#ifdef _WIN32
  constexpr const char* kDirect = "Off: the game starts right away. Hold Shift to open the launcher.";
#else
  constexpr const char* kDirect = "Off: the game starts right away. Quit game brings the launcher back.";
#endif
  if (ui_.Switch("Show this launcher", kDirect, shown)) Set("game.show_launcher", shown ? "true" : "false");
  Steam();
  ui_.Divider();
  if (ui_.ActionRow("Saves and settings", nullptr, "Open folder##saves")) OpenFolder(host_.saves);
  if (ui_.ActionRow("Logs", nullptr, "Open folder##logs")) OpenFolder(host_.logs);
  if (ui_.ActionRow("Reset settings", "Your saves and your account stay.", "Reset")) {
    Ask("Reset all settings to their defaults?", "Reset", [this] {
      for (const char* name : {"apu.gain", "apu.mute_unfocused", "ui.fullscreen", "hid.vibration", "gpu.resolution_scale_x",
                               "gpu.resolution_scale_y", "gpu.xenos.native_scale_quarters", "game.resolution", "game.supersampling", "game.frame_rate", "game.player_order", "game.buttons", "ui.monitor", "game.aspect_ratio", "gpu.vsync",
                               "game.show_launcher", "game.show_frame_rate", "game.glow", "gpu.xenos.swap_post_effect", "gpu.xenos.hdr", "game.hdr_blending",
                               "gpu.xenos.hdr_white", "gpu.xenos.hdr_peak", "gpu.xenos.hdr_strength", "gpu.xenos.hdr_saturation"}) {
        if (const auto reset = REX_SETTINGS().Reset(name); !reset) REXLOG_WARN("Menu: {} was not reset: {}", name, reset.error().message);
      }
      pads::Configure({}, {});
      picture::SetGlow(Setting("game.glow"));
      ChooseDriver("any"), SetLater("gpu.vulkan.device", "-1"), SetLater("gpu.d3d12.adapter", "-1");
      if (host_.frame_rate_changed) host_.frame_rate_changed();
    });
  }
  ui_.Divider();
  Update(true);
}

// The new version: on the first page only when there is one, on the system page always.
void GameMenu::Update(bool always) {
  using enum Updater::Stage;
  const Updater::State state = host_.updater ? host_.updater->Get() : Updater::State();
  if (always && ui_.ActionRow("Version", GW2_PORT_VERSION, "GitHub")) OpenOutside("https://github.com/rauwman/vector-evolved");
  if (state.stage == kOff || (!always && state.version.empty()) || (!always && state.stage == kNewest)) return;
  const std::string version = "Version " + state.version;
  if (state.stage == kFound) {
    if (ui_.ActionRow((version + " is available").c_str(), "Restarts when it is done.", "Update")) host_.updater->Install();
  } else if (state.stage == kLoading || state.stage == kInstalled) {
    ui_.ValueRow(("Downloading version " + state.version).c_str(), nullptr, (std::to_string(int(state.progress * 100)) + " %").c_str());
  } else if (ui_.ActionRow("Updates", state.stage == kLooking ? "Looking for a new version." : state.stage == kNewest ? "You have the newest version." : state.problem.c_str(),
                           "Check", state.stage != kLooking)) {
    host_.updater->Look();
  }
}

}  // namespace gw2::menu
