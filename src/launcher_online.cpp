#include "launcher_online.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <utility>

#include <imgui.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <SDL3/SDL.h>
#endif

#include <rex/logging.h>

#include "launcher.h"
#include "launcher_settings.h"

namespace gw2 {
namespace {

constexpr double kCheckDelaySeconds = 0.4;
constexpr double kReloadFriendsSeconds = 20.0;

const ImVec4 kGood(0.35f, 0.85f, 0.45f, 1.0f);
const ImVec4 kBad(0.95f, 0.40f, 0.35f, 1.0f);

constexpr double kReloadBoardsSeconds = 30.0;
constexpr double kReloadLoginSeconds = 30.0;
constexpr double kReloadPendingLoginSeconds = 5.0;  // while a link waits to be opened
constexpr const char* kWebsite = "https://gw2.rauwman.org";
constexpr const char* kPrivacyPage = "https://gw2.rauwman.org/privacy";
constexpr const char* kNoValue = "\xE2\x80\x94";  // an em dash

// The modes in the order of the game's menu, with the server's view number of each.
struct Mode {
  const char* name;
  uint32_t view;
};
constexpr Mode kModes[] = {{"Deadline", 0}, {"King", 5},  {"Evolved", 1},
                           {"Pacifism", 4}, {"Waves", 3}, {"Sequence", 2}};

// Buttons side by side, the chosen one in the accent colour. `width` is that of the whole switch; 0 takes the row.
void Switch(trg::Ui& ui, const char* id, const std::vector<std::string>& labels, int& selected, float width = 0.0f) {
  if (width > 0.0f) ImGui::BeginChild(id, ImVec2(width, ImGui::GetFrameHeight()), ImGuiChildFlags_NavFlattened);
  if (const int clicked = ui.Segmented(id, labels, selected); clicked >= 0) selected = clicked;
  if (width > 0.0f) ImGui::EndChild();
}

// A small caption in the accent colour above a group of rows.
void Caption(trg::Ui& ui, const char* text) {
  ui.EndRows();
  ui.Spacer(10);
  ImGui::PushFont(ui.fonts().semibold, 0.0f);
  ImGui::TextColored(ui.theme().accent_hot, "%s", text);
  ImGui::PopFont();
}

// The rank, the mode or player, and the score. False when the table cannot be drawn.
bool BeginBoardTable(trg::Ui& ui, const char* id, const char* middle) {
  if (!ImGui::BeginTable(id, 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) return false;
  ImGui::TableSetupColumn("RANK", ImGuiTableColumnFlags_WidthFixed, 80.0f * ui.scale());
  ImGui::TableSetupColumn(middle, ImGuiTableColumnFlags_WidthStretch, 1.0f);
  ImGui::TableSetupColumn("SCORE", ImGuiTableColumnFlags_WidthFixed, 160.0f * ui.scale());
  ImGui::PushStyleColor(ImGuiCol_Text, ui.theme().dim);
  ImGui::TableNextRow();
  const char* titles[] = {"RANK", middle, "SCORE"};
  for (int column = 0; column < 3; ++column) {
    ImGui::TableSetColumnIndex(column);
    if (column == 2) {
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("SCORE").x);
    }
    ImGui::TextUnformatted(titles[column]);
  }
  ImGui::PopStyleColor();
  return true;
}

// One line of a board. It is selectable, so a controller can walk down a long list.
void BoardLine(trg::Ui& ui, int id, uint32_t rank, const char* text, const std::optional<int64_t>& score, bool own) {
  ImGui::TableNextRow();
  if (own) {
    const ImVec4& accent = ui.theme().accent;
    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                           ImGui::GetColorU32(ImVec4(accent.x, accent.y, accent.z, 0.35f)));
  }
  ImGui::TableSetColumnIndex(0);
  ImGui::PushID(id);
  ImGui::Selectable("##line", false, ImGuiSelectableFlags_SpanAllColumns);
  ImGui::PopID();
  ImGui::SameLine(0.0f, 0.0f);
  if (rank) {
    ImGui::Text("#%u", rank);
  } else {
    ImGui::TextUnformatted(kNoValue);
  }
  ImGui::TableSetColumnIndex(1);
  ImGui::TextUnformatted(text);
  ImGui::TableSetColumnIndex(2);
  const std::string value = score ? online::ScoreText(*score) : std::string(kNoValue);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x -
                       ImGui::CalcTextSize(value.c_str()).x);
  ImGui::TextUnformatted(value.c_str());
}

void CopyInto(char* out, size_t size, const std::string& text) {
  std::snprintf(out, size, "%s", text.c_str());
}

// The clipboard's text as one trimmed line of UTF-8, or an empty string. The launcher's text fields do not always
// receive Ctrl+V, so the page has Paste buttons that read the clipboard themselves.
std::string ClipboardLine() {
  std::string text;
#if defined(_WIN32)
  if (OpenClipboard(nullptr)) {
    if (const HANDLE handle = GetClipboardData(CF_UNICODETEXT)) {
      if (const auto* wide = static_cast<const wchar_t*>(GlobalLock(handle))) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
        if (size > 1) {
          text.resize(static_cast<size_t>(size));
          WideCharToMultiByte(CP_UTF8, 0, wide, -1, text.data(), size, nullptr, nullptr);
          text.resize(static_cast<size_t>(size) - 1);
        }
        GlobalUnlock(handle);
      }
    }
    CloseClipboard();
  }
#else
  if (char* clip = SDL_GetClipboardText()) {
    text = clip;
    SDL_free(clip);
  }
#endif
  const size_t end_of_line = text.find_first_of("\r\n");
  if (end_of_line != std::string::npos) text.resize(end_of_line);
  constexpr const char* kSpace = " \t\"'";
  const size_t first = text.find_first_not_of(kSpace);
  if (first == std::string::npos) return {};
  return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

// Puts text on the system clipboard. False when that fails.
bool SetClipboardText(const std::string& text) {
#if defined(_WIN32)
  const int wide_size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  if (wide_size <= 0) return false;
  bool done = false;
  if (OpenClipboard(nullptr)) {
    if (const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, static_cast<SIZE_T>(wide_size) * sizeof(wchar_t))) {
      if (auto* wide = static_cast<wchar_t*>(GlobalLock(memory))) {
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide, wide_size);
        GlobalUnlock(memory);
        EmptyClipboard();
        done = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
      }
      if (!done) GlobalFree(memory);
    }
    CloseClipboard();
  }
  return done;
#else
  return SDL_SetClipboardText(text.c_str());
#endif
}

// A text field with a Paste button beside it. Returns 1 when the field was edited, 2 when text was pasted.
int PasteField(const char* id, const char* hint, char* buffer, size_t size, bool disabled, int flags = 0) {
  const ImGuiStyle& style = ImGui::GetStyle();
  const float button_width = ImGui::CalcTextSize("Paste").x + style.FramePadding.x * 2.0f;
  int result = 0;
  ImGui::PushID(id);
  ImGui::SetNextItemWidth(-(button_width + style.ItemSpacing.x));
  if (ImGui::InputTextWithHint("##field", hint, buffer, size, flags)) result = 1;
  if (ImGui::IsItemDeactivatedAfterEdit()) result = 1;
  ImGui::SameLine();
  ImGui::BeginDisabled(disabled);
  if (ImGui::Button("Paste", ImVec2(button_width, 0.0f))) {
    const std::string text = ClipboardLine();
    if (!text.empty()) {
      CopyInto(buffer, size, text);
      result = 2;
    }
  }
  ImGui::EndDisabled();
  ImGui::PopID();
  return result;
}

}  // namespace

void OnlinePage::LoadBuffers() {
  if (loaded_) return;
  loaded_ = true;
  CopyInto(name_, sizeof name_, settings_.Get(kOnlineNameKey));
}

// The server comes with the game. A different one can be set in the player settings (gw2_online_url) for testing.
std::string OnlinePage::ServerUrl() const {
  return online::NormalizeBaseUrl(settings_.Get(kOnlineUrlKey, kDefaultOnlineUrl));
}

void OnlinePage::Say(std::string text, bool good, bool email) {
  message_ = std::move(text);
  message_email_ = email;
  message_good_ = good;
}

void OnlinePage::StartCheck() {
  const std::string url = ServerUrl();
  const std::string name = name_;
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kCheck;
  outcome->name = name;
  outcome->url = url;
  const bool started = task_.Start("Checking name...", [outcome, url, name](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    outcome->check = online::CheckName(*transport, url, name);
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

void OnlinePage::StartRegister() {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kRegister;
  outcome->name = name_;
  outcome->url = ServerUrl();
  Say("Creating your name...", true);
  const bool started = task_.Start("Creating online name...", [outcome](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::RegisterResult result = online::Register(*transport, outcome->url, outcome->name);
    outcome->error = result.error;
    outcome->message = result.message;
    outcome->account = result.account;
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

void OnlinePage::StartRestore() {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kRestore;
  outcome->url = ServerUrl();
  const std::string key = key_;
  Say("Restoring your account...", true);
  const bool started = task_.Start("Restoring online account...", [outcome, key](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::RegisterResult result = online::Restore(*transport, outcome->url, key);
    outcome->error = result.error;
    outcome->message = result.message;
    outcome->account = result.account;
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

void OnlinePage::StartFriends() {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kFriends;
  outcome->url = ServerUrl();
  const std::string token = settings_.Get(kOnlineTokenKey);
  const bool started = task_.Start("Loading friends...", [outcome, token](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::FriendsResult result = online::FetchFriends(*transport, outcome->url, token);
    outcome->error = result.error;
    outcome->message = result.message;
    outcome->overview = result.overview;
    return std::string();
  });
  if (started) {
    outcome_ = std::move(outcome);
    overview_stale_ = false;
    overview_asked_at_ = ImGui::GetTime();
  }
}

void OnlinePage::StartSendRequest() {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kSendRequest;
  outcome->url = ServerUrl();
  outcome->name = friend_name_;
  const std::string token = settings_.Get(kOnlineTokenKey);
  Say("Sending the request...", true);
  const bool started = task_.Start("Sending friend request...", [outcome, token](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::FriendRequestResult result =
        online::SendFriendRequest(*transport, outcome->url, token, outcome->name);
    outcome->error = result.error;
    outcome->message = result.message;
    outcome->name = result.person.name;
    outcome->friends_now = result.friends;
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

void OnlinePage::StartAnswer(online::FriendAction action, const online::Person& person) {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kAnswer;
  outcome->url = ServerUrl();
  outcome->action = action;
  outcome->xuid = person.xuid;
  outcome->name = person.name;
  const std::string token = settings_.Get(kOnlineTokenKey);
  confirm_remove_.clear();
  const bool started = task_.Start("Updating friends...", [outcome, token](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::ActionResult result =
        online::AnswerFriend(*transport, outcome->url, token, outcome->action, outcome->xuid);
    outcome->error = result.error;
    outcome->message = result.message;
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

void OnlinePage::StartDelete() {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kDelete;
  outcome->url = ServerUrl();
  const std::string token = settings_.Get(kOnlineTokenKey);
  Say("Deleting your account...", true);
  const bool started = task_.Start("Deleting online account...", [outcome, token](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::ActionResult result = online::DeleteAccount(*transport, outcome->url, token);
    outcome->error = result.error;
    outcome->message = result.message;
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

void OnlinePage::StartSignIn() {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kSignIn;
  outcome->url = ServerUrl();
  const std::string email = email_;
  const std::string password = password_;
  Say("Signing in...", true);
  const bool started = task_.Start("Signing in...", [outcome, email, password](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::RegisterResult result = online::SignIn(*transport, outcome->url, email, password);
    outcome->error = result.error;
    outcome->message = result.message;
    outcome->account = result.account;
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

void OnlinePage::StartAction(Kind kind, const char* label,
                             std::function<online::ActionResult(online::HttpTransport&, const std::string&)> call) {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = kind;
  outcome->url = ServerUrl();
  Say(label, true, kind != Kind::kReset);
  const bool started = task_.Start(label, [outcome, call = std::move(call)](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::ActionResult result = call(*transport, outcome->url);
    outcome->error = result.error;
    outcome->message = result.message;
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

// Asks now and then while the page is open, more often while a link waits to be opened.
void OnlinePage::StartLogin(const std::string& token) {
  if (login_task_.running()) return;
  if (login_token_ != token) ForgetLogin();
  const double wait = login_.pending ? kReloadPendingLoginSeconds : kReloadLoginSeconds;
  if (ImGui::GetTime() - login_asked_at_ < wait) return;
  auto answer = std::make_shared<LoginAnswer>();
  answer->token = token;
  const std::string url = ServerUrl();
  const bool started = login_task_.Start("Loading account...", [answer, url](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    answer->info = online::FetchLogin(*transport, url, answer->token);
    return std::string();
  });
  if (started) {
    login_answer_ = std::move(answer);
    login_token_ = token;
    login_asked_at_ = ImGui::GetTime();
  }
}

void OnlinePage::ForgetLogin() {
  login_ = {};
  login_loaded_ = false;
  login_asked_at_ = -1e9;
}

void OnlinePage::FinishSignIn(const Outcome& outcome) {
  if (settings_.SaveNow({{kOnlineNameKey, outcome.account.name}, {kOnlineTokenKey, outcome.account.token}})) {
    CopyInto(name_, sizeof name_, outcome.account.name);
    key_[0] = '\0';
    email_[0] = '\0';
    password_[0] = '\0';
    Say("Welcome back, " + outcome.account.name + "! Your scores go to the leaderboard again.", true);
    REXLOG_INFO("Online: signed in as \"{}\"", outcome.account.name);
  } else {
    Say("The account was found but could not be saved here. Check that the data folder is writable.", false);
  }
  checked_name_.clear();
  overview_stale_ = true;
  ForgetBoards();
}

void OnlinePage::StartRestoreSave() {
  auto outcome = std::make_shared<Outcome>();
  outcome->kind = Kind::kRestoreSave;
  outcome->url = ServerUrl();
  const std::string token = settings_.Get(kOnlineTokenKey);
  message_.clear();
  const auto local = saves_.open();
  if (!local) return;
  const bool started = task_.Start("Restore from server", [outcome, token, mine = local->progress](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    outcome->download = DownloadAccount(*transport, outcome->url, token, mine, true);
    return std::string();
  });
  if (started) outcome_ = std::move(outcome);
}

// Opens the save of the account that is signed in now and adds what the server knows about it. Once per account: while
// the game runs, the upload keeps the server up to date.
void OnlinePage::SyncSaves() {
  std::string error;
  if (sync_task_.Finish(&error) != trg::Task::State::kIdle) {
    const std::shared_ptr<Sync> sync = std::move(syncing_);
    if (sync && sync->token == settings_.Get(kOnlineTokenKey)) {
      if (sync->download.complete || sync->download.boards) {
        saves_.add(sync->download);
        if (saves_changed_) saves_changed_();
      }
    }
  }
  if (!saves_.open || !saves_.add || sync_task_.running()) return;
  const std::string token = settings_.Get(kOnlineTokenKey);
  if (saves_token_ == token) return;
  saves_token_ = token;
  const auto local = saves_.open();
  if (saves_changed_) saves_changed_();
  const std::string url = ServerUrl();
  if (!local || url.empty()) return;
  auto sync = std::make_shared<Sync>();
  sync->token = token;
  const bool started = sync_task_.Start("Loading your save...", [sync, url, local = *local](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    sync->download = DownloadAccount(*transport, url, sync->token, local.progress, local.first_time);
    return std::string();
  });
  if (started) syncing_ = std::move(sync);
}

void OnlinePage::StartBoards() {
  auto loaded = std::make_shared<Loaded>();
  loaded->token = settings_.Get(kOnlineTokenKey);
  const std::string url = ServerUrl();
  const bool started = board_task_.Start("Loading leaderboard...", [loaded, url](trg::Task&) {
    const auto transport = online::MakeSystemTransport();
    const online::FetchResult result = online::FetchBoards(*transport, url, loaded->token, {});
    loaded->message = result.message;
    if (result.kind == online::FetchKind::kUpdated && result.snapshot) {
      loaded->boards = result.snapshot;
      loaded->profile = online::FetchProfile(*transport, url, loaded->token, result.snapshot->me);
    }
    return std::string();
  });
  if (started) {
    loading_ = std::move(loaded);
    boards_stale_ = false;
    boards_asked_at_ = ImGui::GetTime();
  }
}

void OnlinePage::ForgetBoards() {
  boards_.reset();
  profile_.reset();
  boards_error_.clear();
  boards_stale_ = true;
}

void OnlinePage::SignOut() {
  if (settings_.SaveNow({{kOnlineNameKey, ""}, {kOnlineTokenKey, ""}})) {
    name_[0] = '\0';
    checked_name_.clear();
    overview_ = {};
    overview_loaded_ = false;
    overview_stale_ = true;
    overview_error_.clear();
    ForgetBoards();
    tab_ = 0;
    Say("Signed out. Your scores stay on this PC.", true);
  } else {
    Say("Could not save the settings.", false);
  }
}

void OnlinePage::Poll() {
  SyncSaves();
  std::string error;
  if (board_task_.Finish(&error) != trg::Task::State::kIdle) {
    const std::shared_ptr<Loaded> loaded = std::move(loading_);
    // An answer for an account that has signed out in the meantime is dropped.
    if (loaded && loaded->token == settings_.Get(kOnlineTokenKey)) {
      if (loaded->boards) {
        boards_ = loaded->boards;
        if (loaded->profile) profile_ = loaded->profile;
        boards_token_ = loaded->token;
        boards_error_.clear();
      } else {
        boards_error_ = loaded->message.empty() ? "Could not reach the server." : loaded->message;
      }
    }
  }
  if (login_task_.Finish(&error) != trg::Task::State::kIdle) {
    const std::shared_ptr<LoginAnswer> answer = std::move(login_answer_);
    if (answer && answer->token == settings_.Get(kOnlineTokenKey) && answer->info.ok()) {
      if (login_.pending && !answer->info.pending && !answer->info.email.empty()) {
        Say("Your e-mail address is confirmed.", true, true);
      }
      login_ = answer->info;
      login_loaded_ = true;
    }
  }
  if (task_.Finish(&error) == trg::Task::State::kIdle) return;
  const std::shared_ptr<Outcome> outcome = std::move(outcome_);
  if (!outcome) return;

  const auto failure = [&] {
    const bool email = outcome->kind == Kind::kSetEmail || outcome->kind == Kind::kSetPassword ||
                       outcome->kind == Kind::kRemoveEmail;
    Say(outcome->message.empty() ? online::DescribeError(outcome->error) : outcome->message, false, email);
  };
  const bool failed = outcome->error != online::AccountError::kNone;

  switch (outcome->kind) {
    case Kind::kRestoreSave:
      if (!outcome->download.boards) {
        Say(outcome->download.message.empty() ? "Could not reach the server." : outcome->download.message, false);
      } else if (outcome->download.scores.empty() && outcome->download.progress == AccountProgress{}) {
        Say("The server has no scores for this account.", false);
      } else if (saves_.restore && saves_.restore(outcome->download)) {
        if (saves_changed_) saves_changed_();
        Say("Restored. The old files are saved as backup.", true);
      } else {
        Say("Could not save the settings.", false);
      }
      break;
    case Kind::kCheck:
      checked_name_ = outcome->name;
      checked_url_ = outcome->url;
      check_ = outcome->check;
      break;
    case Kind::kRegister:
      if (failed) {
        failure();
        break;
      }
      // The address is not saved: it comes with the game unless the player settings name another one.
      if (settings_.SaveNow({{kOnlineNameKey, outcome->account.name}, {kOnlineTokenKey, outcome->account.token}})) {
        CopyInto(name_, sizeof name_, outcome->account.name);
        Say("Welcome, " + outcome->account.name + "! Copy your account key on the Account tab and keep it safe: it is the only way to get this name back.", true);
        REXLOG_INFO("Online: created the name \"{}\"", outcome->account.name);
      } else {
        Say("The name was created but could not be saved here. Check that the data folder is writable.", false);
      }
      checked_name_.clear();
      overview_stale_ = true;
      ForgetBoards();
      break;
    case Kind::kRestore:
    case Kind::kSignIn:
      if (failed) {
        failure();
        break;
      }
      FinishSignIn(*outcome);
      break;
    case Kind::kReset:
      if (failed) {
        failure();
        break;
      }
      Say("If this address belongs to an account, a mail with a link is on its way.", true);
      break;
    case Kind::kSetEmail:
      if (failed) {
        failure();
        break;
      }
      email_[0] = '\0';
      password_[0] = '\0';
      login_.pending = true;
      login_asked_at_ = -1e9;
      Say("Mail sent. Open the link in it to confirm the address.", true, true);
      break;
    case Kind::kSetPassword:
      if (failed) {
        failure();
        break;
      }
      password_[0] = '\0';
      login_asked_at_ = -1e9;
      Say("Password saved.", true, true);
      break;
    case Kind::kRemoveEmail:
      if (failed) {
        failure();
        break;
      }
      ForgetLogin();
      Say("E-mail address and password removed.", true, true);
      break;
    case Kind::kFriends:
      if (failed) {
        overview_error_ = outcome->message.empty() ? online::DescribeError(outcome->error) : outcome->message;
        break;
      }
      overview_ = outcome->overview;
      overview_loaded_ = true;
      overview_error_.clear();
      break;
    case Kind::kSendRequest:
      if (failed) {
        failure();
        break;
      }
      friend_name_[0] = '\0';
      if (outcome->friends_now) {
        Say("You and " + outcome->name + " are friends now.", true);
      } else {
        Say("Request sent to " + outcome->name + ". It counts as soon as they accept it.", true);
      }
      overview_stale_ = true;
      break;
    case Kind::kAnswer:
      if (failed) {
        failure();
        overview_stale_ = true;  // the list may be out of date: that is often why it failed
        break;
      }
      switch (outcome->action) {
        case online::FriendAction::kAccept: Say("You and " + outcome->name + " are friends now.", true); break;
        case online::FriendAction::kDecline: Say("Request declined. " + outcome->name + " is not told.", true); break;
        case online::FriendAction::kCancel: Say("Request to " + outcome->name + " taken back.", true); break;
        case online::FriendAction::kRemove: Say(outcome->name + " is no longer your friend.", true); break;
      }
      overview_stale_ = true;
      boards_stale_ = true;  // the friends board changes with the friends
      break;
    case Kind::kDelete:
      if (failed) {
        failure();
        break;
      }
      if (settings_.SaveNow({{kOnlineNameKey, ""}, {kOnlineTokenKey, ""}})) {
        name_[0] = '\0';
        overview_ = {};
        overview_loaded_ = false;
        overview_stale_ = true;
        ForgetBoards();
        tab_ = 0;
        Say("Your online account is deleted. Your scores stay on this PC.", true);
        REXLOG_INFO("Online: the account was deleted");
      } else {
        Say("The account was deleted on the server, but this PC could not forget the key. Use Sign out.", false);
      }
      checked_name_.clear();
      break;
  }
}

void OnlinePage::DrawMessage() {
  if (message_.empty()) return;
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextColored(message_good_ ? kGood : kBad, "%s", message_.c_str());
  ImGui::PopTextWrapPos();
}

void OnlinePage::DrawCard(trg::Ui& ui, const std::string& account_name) {
  const float s = ui.scale();
  const float base = ui.fonts().size;
  const trg::Theme& theme = ui.theme();

  ImDrawList* draw = ImGui::GetWindowDrawList();
  const ImVec2 top = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = 68.0f * s;
  const ImVec2 end(top.x + width, top.y + height);
  const ImVec4& a = theme.accent;
  const ImU32 left = ImGui::GetColorU32(ImVec4(a.x, a.y, a.z, 0.55f));
  const ImU32 right = ImGui::GetColorU32(theme.frame);
  // A gradient cannot be rounded, so the two ends are rounded strips in the colour the gradient has there.
  const float round = 8.0f * s;  // like the buttons below
  const float strip = round + 1.0f;
  draw->AddRectFilled(top, ImVec2(top.x + strip, end.y), left, round, ImDrawFlags_RoundCornersLeft);
  draw->AddRectFilledMultiColor(ImVec2(top.x + strip, top.y), ImVec2(end.x - strip, end.y), left, right, right, left);
  draw->AddRectFilled(ImVec2(end.x - strip, top.y), end, right, round, ImDrawFlags_RoundCornersRight);

  const float radius = 24.0f * s;
  const ImVec2 centre(top.x + 12.0f * s + radius, top.y + height * 0.5f);
  draw->AddCircleFilled(centre, radius, ImGui::GetColorU32(ImVec4(a.x * 0.45f, a.y * 0.45f, a.z * 0.45f, 1.0f)), 48);
  draw->AddCircle(centre, radius, ImGui::GetColorU32(theme.accent_hot), 48, 2.0f * s);

  // The first character of the name, which may take several bytes.
  size_t length = 1;
  while (length < account_name.size() && (static_cast<unsigned char>(account_name[length]) & 0xC0) == 0x80) ++length;
  std::string initial = account_name.substr(0, length);
  if (initial.size() == 1 && initial[0] >= 'a' && initial[0] <= 'z') initial[0] = static_cast<char>(initial[0] - 32);

  ImFont* bold = ui.fonts().semibold ? ui.fonts().semibold : ImGui::GetFont();
  ImFont* regular = ui.fonts().regular ? ui.fonts().regular : ImGui::GetFont();
  const ImU32 text = ImGui::GetColorU32(theme.text);
  const ImU32 dim = ImGui::GetColorU32(theme.dim);
  const auto put = [&](ImFont* font, float size, float x, float y, ImU32 color, const std::string& value) {
    draw->AddText(font, size, ImVec2(x, y), color, value.c_str());
  };
  const auto measure = [&](ImFont* font, float size, const std::string& value) {
    return font->CalcTextSizeA(size, FLT_MAX, 0.0f, value.c_str()).x;
  };

  const float big = base;  // the only size the fonts are loaded in, so the sharp one
  ImFont* large = LauncherCardNameFont() ? LauncherCardNameFont() : bold;
  const float name_size = kCardNameFontSize;
  put(large, name_size, centre.x - measure(large, name_size, initial) * 0.5f, centre.y - name_size * 0.52f, text, initial);

  const bool dated = profile_ && profile_->member_since > 0;
  const float name_x = centre.x + radius + 12.0f * s;
  const float name_y = top.y + (height - name_size - (dated ? base * 1.15f : 0.0f)) * 0.5f;
  put(large, name_size, name_x, name_y, text, account_name);
  if (dated) {
    // Brighter than the help texts: it stands on the coloured card.
    put(regular, base, name_x, name_y + name_size * 1.1f, IM_COL32(222, 214, 246, 255),
        "Member since " + online::MemberSinceText(profile_->member_since));
  }

  const std::string caption = "OVERALL RANK";
  const std::string rank = profile_ && profile_->overall_rank ? "#" + std::to_string(*profile_->overall_rank)
                                                              : std::string(kNoValue);
  // The rank in its box at the right: the caption, then the number.
  const float small = base;
  const float number_width = measure(bold, big, rank);
  const float caption_width = measure(regular, small, caption);
  const ImVec2 max(end.x - 10.0f * s, end.y - 11.0f * s);
  const ImVec2 min(max.x - caption_width - number_width - 30.0f * s, top.y + 11.0f * s);
  draw->AddRectFilled(min, max, ImGui::GetColorU32(theme.bg), 6.0f * s);
  draw->AddRect(min, max, ImGui::GetColorU32(theme.accent), 6.0f * s);
  const float mid = (min.y + max.y) * 0.5f;
  put(regular, small, min.x + 10.0f * s, mid - small * 0.5f, dim, caption);
  put(bold, big, max.x - 10.0f * s - number_width, mid - big * 0.5f, text, rank);

  // The website, left of the rank.
  const char* shown = "gw2.rauwman.org";
  const ImVec2 link = ImGui::CalcTextSize(shown);
  ImGui::SetCursorScreenPos(ImVec2(min.x - link.x - 18.0f * s, mid - link.y * 0.5f));
  ImGui::PushStyleColor(ImGuiCol_TextLink, theme.text);
  if (ImGui::TextLink(shown)) trg::OpenUrl(kWebsite);
  ImGui::PopStyleColor();
  ImGui::SetCursorScreenPos(top);

  ImGui::Dummy(ImVec2(width, height));
}

void OnlinePage::DrawLeaderboard(trg::Ui& ui) {
  const float switch_width = ImGui::GetContentRegionAvail().x * 0.34f;
  Switch(ui, "boardview", {"My records", "Friends", "Global"}, board_view_, switch_width);
  if (board_view_ != 0) {
    std::vector<std::string> names;
    for (const Mode& mode : kModes) names.emplace_back(mode.name);
    ImGui::SameLine(0.0f, 16.0f * ui.scale());
    Switch(ui, "boardmode", names, board_mode_, ImGui::GetContentRegionAvail().x);
  }

  if (!boards_) {
    ImGui::TextDisabled("%s", boards_error_.empty() ? "..." : boards_error_.c_str());
    return;
  }

  if (board_view_ == 0) {
    if (!BeginBoardTable(ui, "##records", "MODE")) return;
    int line = 0;
    for (const Mode& mode : kModes) {
      const auto found = boards_->views.find(mode.view);
      const online::OwnRank* mine =
          found != boards_->views.end() && found->second.mine ? &*found->second.mine : nullptr;
      BoardLine(ui, line++, mine ? mine->rank : 0, mode.name,
                mine ? std::optional<int64_t>(mine->score) : std::nullopt, false);
    }
    ImGui::EndTable();
    return;
  }

  const auto found = boards_->views.find(kModes[board_mode_].view);
  const bool friends = board_view_ == 1;
  const std::vector<online::BoardRow>* rows = nullptr;
  if (found != boards_->views.end()) rows = friends ? &found->second.friends : &found->second.rows;
  if (!rows || rows->empty()) {
    ImGui::TextDisabled("No scores yet.");
    return;
  }
  if (!BeginBoardTable(ui, friends ? "##friendsboard" : "##globalboard", "PLAYER")) return;
  int line = 0;
  uint32_t position = 0;
  for (const online::BoardRow& row : *rows) {
    ++position;
    BoardLine(ui, line++, row.rank ? row.rank : position, row.name.c_str(), row.score, row.xuid == boards_->me);
  }
  // A player below the top of the global board: their neighbourhood follows after a gap.
  if (!friends && !found->second.around.empty()) {
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(1);
    ImGui::TextDisabled("...");
    for (const online::BoardRow& row : found->second.around) {
      BoardLine(ui, line++, row.rank, row.name.c_str(), row.score, row.xuid == boards_->me);
    }
  }
  ImGui::EndTable();
}

void OnlinePage::DrawFriends(trg::Ui& ui, bool busy) {
  ui.Row("Add a friend", "Enter the name of a player. They get a request and have to accept it.");
  PasteField("friendname", "player name", friend_name_, sizeof friend_name_, false);
  ui.Row("", nullptr);
  const bool can_send = !busy && !online::FriendTarget(friend_name_).empty();
  ImGui::BeginDisabled(!can_send);
  if (ui.AccentButton("Send request")) StartSendRequest();
  ImGui::EndDisabled();

  // Row() comes before PushID(): the first row opens the table, and ImGui wants the ID stack at the end of a table
  // as it was at its start.

  // Two buttons that share the control column.
  const auto half = [] { return ImVec2((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f, 0.0f); };

  if (!overview_.incoming.empty()) {
    Caption(ui, "REQUESTS");
    for (const online::Person& person : overview_.incoming) {
      ui.Row(person.name.c_str(), nullptr);
      ImGui::PushID(person.xuid.c_str());
      ImGui::BeginDisabled(busy);
      const ImVec2 size = half();
      if (ui.AccentButton("Accept", size)) StartAnswer(online::FriendAction::kAccept, person);
      ImGui::SameLine();
      if (ImGui::Button("Decline", size)) StartAnswer(online::FriendAction::kDecline, person);
      ImGui::EndDisabled();
      ImGui::PopID();
    }
  }
  if (!overview_.outgoing.empty()) {
    Caption(ui, "SENT REQUESTS");
    for (const online::Person& person : overview_.outgoing) {
      ui.Row(person.name.c_str(), nullptr);
      ImGui::PushID(person.xuid.c_str());
      ImGui::BeginDisabled(busy);
      if (ImGui::Button("Take back", ImVec2(-FLT_MIN, 0.0f))) StartAnswer(online::FriendAction::kCancel, person);
      ImGui::EndDisabled();
      ImGui::PopID();
    }
  }

  Caption(ui, "FRIENDS");
  if (overview_.friends.empty() && overview_loaded_) ImGui::TextDisabled("No friends yet.");
  for (const online::Person& person : overview_.friends) {
    ui.Row(person.name.c_str(), nullptr);
    ImGui::PushID(person.xuid.c_str());
    ImGui::BeginDisabled(busy);
    if (confirm_remove_ == person.xuid) {
      const ImVec2 size = half();
      if (ui.AccentButton("Remove?", size)) StartAnswer(online::FriendAction::kRemove, person);
      ImGui::SameLine();
      if (ImGui::Button("No", size)) confirm_remove_.clear();
    } else if (ImGui::Button("Remove", ImVec2(-FLT_MIN, 0.0f))) {
      confirm_remove_ = person.xuid;
    }
    ImGui::EndDisabled();
    ImGui::PopID();
  }
  ui.EndRows();
  if (!overview_error_.empty()) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextColored(kBad, "Could not refresh the friends: %s", overview_error_.c_str());
    ImGui::PopTextWrapPos();
  }
}

bool OnlinePage::DrawNameField(trg::Ui& ui, const char* label, const char* help, bool busy) {
  const std::string url = ServerUrl();
  ui.Row(label, help);
  if (PasteField("name", "your name", name_, sizeof name_, false) != 0) {
    edited_at_ = ImGui::GetTime();
    message_.clear();
  }

  const std::string typed = name_;
  std::string status;
  ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
  bool name_ok = false;
  if (typed.empty()) {
    status = "Type the name you want.";
  } else if (const std::string problem = online::NameProblem(typed); !problem.empty()) {
    status = problem;
    color = kBad;
  } else if (url.empty()) {
    status = "The server address is not usable. Check gw2_online_url in the player settings.";
  } else if (checked_name_ == typed && checked_url_ == url) {
    switch (check_.state) {
      case online::NameState::kAvailable:
        status = "Free: " + typed + " is yours to take.";
        color = kGood;
        name_ok = true;
        break;
      case online::NameState::kTaken:
        status = typed + " is already taken.";
        color = kBad;
        break;
      case online::NameState::kInvalid:
        status = check_.message;
        color = kBad;
        break;
      case online::NameState::kUnreachable:
        status = check_.message.empty() ? "Could not reach the server." : check_.message;
        color = kBad;
        break;
    }
  } else {
    status = "Checking...";
  }
  // Ask the server once the typing has paused, and again when an answer is about a name no longer typed.
  if (!typed.empty() && !url.empty() && online::NameProblem(typed).empty() &&
      (checked_name_ != typed || checked_url_ != url) && !busy && ImGui::GetTime() - edited_at_ >= kCheckDelaySeconds) {
    StartCheck();
  }
  if (!status.empty()) {
    ui.Row("", nullptr);
    ImGui::TextColored(color, "%s", status.c_str());
  }
  return name_ok;
}

void OnlinePage::DrawSignedOut(trg::Ui& ui, bool busy) {
  ui.Help("Pick a name for the global leaderboard. It is shown in the game and on the website.");
  StartLogin({});
  ui.Spacer(8);
  const bool name_ok = DrawNameField(ui, "Online name", "Up to 15 characters. Choose carefully: it cannot be changed.", busy);
  ui.Row("", nullptr);
  ImGui::BeginDisabled(!name_ok || busy);
  if (ui.AccentButton("Create online name")) StartRegister();
  ImGui::EndDisabled();

  ui.Row("", nullptr);
  ui.Row("Restore", "Name from before a reinstall? Paste your account key.");
  PasteField("key", "account key", key_, sizeof key_, false, ImGuiInputTextFlags_Password);
  ui.Row("", nullptr);
  ImGui::BeginDisabled(busy || ServerUrl().empty() || key_[0] == '\0');
  if (ui.AccentButton("Restore account")) StartRestore();
  ImGui::EndDisabled();

  if (login_loaded_ && login_.available) {
    ui.Row("", nullptr);
    ui.Row("Sign in by e-mail", "If you added an e-mail address to your account.");
    PasteField("email", "e-mail address", email_, sizeof email_, false);
    ui.Row("", nullptr);
    PasteField("password", "password", password_, sizeof password_, false, ImGuiInputTextFlags_Password);
    ui.Row("", nullptr);
    const ImVec2 half((ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f, 0.0f);
    const bool has_email = email_[0] != '\0';
    ImGui::BeginDisabled(busy || !has_email || password_[0] == '\0');
    if (ui.AccentButton("Sign in", half)) StartSignIn();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(busy || !has_email);
    if (ImGui::Button("Forgot password", half)) {
      StartAction(Kind::kReset, "Sending the mail...",
                  [email = std::string(email_)](online::HttpTransport& transport, const std::string& url) {
                    return online::RequestPasswordReset(transport, url, email);
                  });
    }
    ImGui::EndDisabled();
  }
  ui.EndRows();
  DrawMessage();
}

// Optional: an address and a password, to get the account on another device or after losing the key.
void OnlinePage::DrawEmail(trg::Ui& ui, bool busy) {
  const std::string token = settings_.Get(kOnlineTokenKey);
  StartLogin(token);
  if (!login_loaded_ || !login_.available) return;

  Caption(ui, "E-MAIL SIGN-IN");
  const bool has_email = !login_.email.empty();
  if (has_email) {
    ImGui::BeginDisabled(busy);
    if (ui.ConfirmRow(login_.email.c_str(), "Signs you in on other devices. Never shown to other players.",
                      "Remove e-mail", "Remove the e-mail address and the password\nfrom your account?", "Remove")) {
      StartAction(Kind::kRemoveEmail, "Removing...",
                  [token](online::HttpTransport& transport, const std::string& url) {
                    return online::RemoveEmail(transport, url, token);
                  });
    }
    ImGui::EndDisabled();
    ui.Row(login_.has_password ? "New password" : "Password", "At least 10 characters.");
  } else {
    ui.Row("E-mail address", "Optional. Signs you in on other devices and helps if you lose the key.");
    PasteField("email", "e-mail address", email_, sizeof email_, false);
    ui.Row("Password", "At least 10 characters.");
  }
  PasteField("password", "password", password_, sizeof password_, false, ImGuiInputTextFlags_Password);
  ui.Row("", login_.pending ? "Waiting for you to open the link in the mail." : nullptr);
  ImGui::BeginDisabled(busy || password_[0] == '\0' || (!has_email && email_[0] == '\0'));
  if (has_email) {
    if (ui.AccentButton("Save password")) {
      StartAction(Kind::kSetPassword, "Saving...",
                  [token, password = std::string(password_)](online::HttpTransport& transport, const std::string& url) {
                    return online::SetPassword(transport, url, token, password);
                  });
    }
  } else if (ui.AccentButton(login_.pending ? "Send again" : "Send confirmation mail")) {
    StartAction(Kind::kSetEmail, "Sending the mail...",
                [token, email = std::string(email_), password = std::string(password_)](
                    online::HttpTransport& transport, const std::string& url) {
                  return online::SetEmail(transport, url, token, email, password);
                });
  }
  ImGui::EndDisabled();
  if (message_email_ && !message_.empty()) {
    ui.Row("", nullptr);
    DrawMessage();
  }
  if (ui.ButtonRow("Privacy", "What the server stores, why and for how long.", "Open privacy notice")) {
    trg::OpenUrl(kPrivacyPage);
  }
}

void OnlinePage::DrawAccount(trg::Ui& ui, const std::string& account_name, bool busy) {
  Caption(ui, "BACKUP");
  if (ui.ButtonRow("Account key", "Private. Keep it: with it a reinstalled game gets this name back.",
                   "Copy account key")) {
    Say(SetClipboardText(settings_.Get(kOnlineTokenKey)) ? "Account key copied. Keep it somewhere safe and private."
                                                          : "Could not use the clipboard.",
        true);
  }
  if (saves_.restore) {
    ImGui::BeginDisabled(busy);
    if (ui.ConfirmRow("Restore from server", "Brings back your scores, unlocked modes and achievements.", "Restore from server",
                      "Replace the saved scores on this PC with the ones\nfrom the server? Modes and achievements are\nonly added. A backup is kept.",
                      "Restore")) {
      StartRestoreSave();
    }
    ImGui::EndDisabled();
  }

  DrawEmail(ui, busy);

  Caption(ui, "ACCOUNT");
  if (ui.ConfirmRow("Sign out", "Stops uploading scores. Your name stays reserved on the server.", "Sign out",
                    "Sign out of the leaderboard on this PC?")) {
    SignOut();
  }
  ImGui::BeginDisabled(busy);
  if (ui.ConfirmRow("Delete account",
                    "Removes your name, scores, achievements and friendships from the server for good. Scores on this PC stay.",
                    "Delete account", "Delete your online account for good?")) {
    StartDelete();
  }
  ImGui::EndDisabled();
  ui.EndRows();
}

void OnlinePage::Draw(trg::Ui& ui) {
  LoadBuffers();
  const std::string account_name = settings_.Get(kOnlineNameKey);
  const std::string token = settings_.Get(kOnlineTokenKey);
  const bool busy = task_.running();

  if (account_name.empty() || token.empty()) {
    overview_stale_ = true;  // load right away after signing in
    boards_stale_ = true;
    DrawSignedOut(ui, busy);
    return;
  }

  if (boards_ && boards_token_ != token) ForgetBoards();
  // Ask when the page opens, after every change, and now and then while it stays open.
  if (!busy && (overview_stale_ || ImGui::GetTime() - overview_asked_at_ >= kReloadFriendsSeconds)) StartFriends();
  if (!board_task_.running() && (boards_stale_ || ImGui::GetTime() - boards_asked_at_ >= kReloadBoardsSeconds)) {
    StartBoards();
  }

  // The signed-in page holds more than the others, so it is set tighter than the rest of the launcher.
  const ImGuiStyle& style = ImGui::GetStyle();
  const ImVec2 frame(style.FramePadding.x * 0.7f, style.FramePadding.y * 0.6f);
  const ImVec2 cell(style.CellPadding.x, style.CellPadding.y * 0.55f);
  const ImVec2 spacing(style.ItemSpacing.x * 0.7f, style.ItemSpacing.y * 0.65f);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, frame);
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, cell);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, spacing);

  DrawCard(ui, account_name);
  ui.Spacer(2);
  // An open request shows as a number on its tab.
  const std::string friends_tab =
      overview_.incoming.empty() ? "Friends" : "Friends (" + std::to_string(overview_.incoming.size()) + ")";
  const int before = tab_;
  Switch(ui, "onlinetabs", {"Leaderboard", friends_tab, "Account"}, tab_);
  if (tab_ != before) {
    message_.clear();
    confirm_remove_.clear();
  }
  if (!message_email_) DrawMessage();
  ui.Spacer(2);

  if (tab_ == 0) {
    DrawLeaderboard(ui);
  } else if (tab_ == 1) {
    DrawFriends(ui, busy);
  } else {
    DrawAccount(ui, account_name, busy);
  }
  ui.EndRows();
  ImGui::PopStyleVar(3);
}

}  // namespace gw2
