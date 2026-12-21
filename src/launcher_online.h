#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include "account_sync.h"
#include "online_board.h"
#include "online_client.h"
#include "player_profile.h"
#include "trg/launcher.h"
#include "trg/platform.h"

namespace gw2 {

class GameSettings;

// The launcher's Online page. Signed in, it shows the player's card and three tabs: the leaderboards, the friends and
// the account. A free name is enough to sign up; the account key is kept in the player settings. Friends need consent: a player is asked by name and has to
// accept. Every network call runs on a worker thread; the page only draws and polls.
class OnlinePage {
 public:
  explicit OnlinePage(GameSettings& settings) : settings_(settings) {}

  // Without them the page does not offer "Restore from server". `changed` runs after another account's save was opened
  // or something was added to it.
  void SetAccountSaves(AccountSaves saves, std::function<void()> changed) {
    saves_ = std::move(saves);
    saves_changed_ = std::move(changed);
  }

  void Draw(trg::Ui& ui);
  // Once per frame, whichever page is open, so a finished call is applied and a new account's save is opened.
  void Poll();

 private:
  enum class Kind {
    kCheck,
    kRegister,
    kRestore,
    kFriends,      // load the friends and the requests
    kSendRequest,
    kAnswer,       // accept, decline, cancel or remove
    kDelete,
    kSignIn,       // with e-mail address and password
    kReset,        // a link for a new password
    kSetEmail,
    kSetPassword,
    kRemoveEmail,
    kRestoreSave,  // fetch the server's copy and write it into the save
  };

  struct Outcome {
    Kind kind = Kind::kCheck;
    std::string name;  // the name the call was about
    online::NameCheck check;
    online::AccountError error = online::AccountError::kNone;
    std::string message;
    online::Account account;
    std::string url;  // the normalized address the call used
    online::FriendsOverview overview;
    online::FriendAction action = online::FriendAction::kAccept;
    std::string xuid;  // the player an answer was about
    bool friends_now = false;
    AccountDownload download;  // kRestoreSave
  };

  // What the card and the leaderboard tab show. Loaded on its own task, so a reload never greys out the buttons.
  struct Loaded {
    std::string token;  // the account it was asked for
    std::shared_ptr<const online::BoardsSnapshot> boards;
    std::optional<online::PlayerProfile> profile;
    std::string message;
  };

  void LoadBuffers();
  std::string ServerUrl() const;
  void StartCheck();
  void StartRegister();
  void StartRestore();
  void StartFriends();
  void StartSendRequest();
  void StartAnswer(online::FriendAction action, const online::Person& person);
  void StartDelete();
  void StartSignIn();
  // One of the calls that only succeed or fail.
  void StartAction(Kind kind, const char* label,
                   std::function<online::ActionResult(online::HttpTransport&, const std::string& url)> call);
  void StartLogin(const std::string& token);
  void ForgetLogin();
  void FinishSignIn(const Outcome& outcome);
  void StartRestoreSave();
  void SyncSaves();
  void SignOut();
  // `email`: shown in the e-mail section of the Account tab, which may be scrolled away from the top.
  void Say(std::string text, bool good, bool email = false);
  void StartBoards();
  void ForgetBoards();
  // The name field with the server's word on it. True when the typed name is free to take.
  bool DrawNameField(trg::Ui& ui, const char* label, const char* help, bool busy);
  void DrawSignedOut(trg::Ui& ui, bool busy);
  void DrawCard(trg::Ui& ui, const std::string& account_name);
  void DrawLeaderboard(trg::Ui& ui);
  void DrawFriends(trg::Ui& ui, bool busy);
  void DrawEmail(trg::Ui& ui, bool busy);
  void DrawAccount(trg::Ui& ui, const std::string& account_name, bool busy);
  void DrawMessage();

  GameSettings& settings_;
  AccountSaves saves_;
  std::function<void()> saves_changed_;
  std::optional<std::string> saves_token_;  // the account whose save is open, empty when signed out
  struct Sync {
    std::string token;
    AccountDownload download;
  };
  trg::Task sync_task_;
  std::shared_ptr<Sync> syncing_;
  bool loaded_ = false;
  char name_[64] = {};
  char key_[256] = {};
  char friend_name_[64] = {};
  char email_[256] = {};
  char password_[256] = {};

  double edited_at_ = 0.0;
  std::string checked_name_;  // the name and server the last finished check was about
  std::string checked_url_;
  online::NameCheck check_;

  online::FriendsOverview overview_;
  bool overview_loaded_ = false;
  bool overview_stale_ = true;       // load again as soon as no other call runs
  double overview_asked_at_ = -1e9;  // when the page last asked, to reload now and then while it is open
  std::string overview_error_;
  std::string confirm_remove_;       // the xuid of the friend whose removal waits for a second click

  std::string message_;
  bool message_good_ = false;
  bool message_email_ = false;

  int tab_ = 0;        // 0 leaderboard, 1 friends, 2 account
  int board_view_ = 0;  // 0 my records, 1 friends, 2 global
  int board_mode_ = 0;  // index into the modes in the order of the game's menu
  std::shared_ptr<const online::BoardsSnapshot> boards_;
  std::optional<online::PlayerProfile> profile_;
  std::string boards_token_;      // the account boards_ and profile_ belong to
  std::string boards_error_;
  bool boards_stale_ = true;
  double boards_asked_at_ = -1e9;
  trg::Task board_task_;
  std::shared_ptr<Loaded> loading_;

  // What the server knows about the e-mail sign-in. Asked on its own task, like the boards.
  struct LoginAnswer {
    std::string token;  // the account it was asked for, empty when signed out
    online::LoginInfo info;
  };
  online::LoginInfo login_;
  bool login_loaded_ = false;
  std::string login_token_;         // the account login_ belongs to
  double login_asked_at_ = -1e9;
  trg::Task login_task_;
  std::shared_ptr<LoginAnswer> login_answer_;

  trg::Task task_;
  std::shared_ptr<Outcome> outcome_;
};

}  // namespace gw2
