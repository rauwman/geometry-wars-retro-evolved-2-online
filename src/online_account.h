#pragma once
// The online account as the launcher and the in-game menu show it: signing in, friends, the boards. Every question goes
// to the server on a thread of its own, and Poll() on the UI thread takes the answers.
#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "old_version.h"
#include "online_board.h"
#include "online_client.h"
#include "player_profile.h"

namespace gw2::online {

class OnlineAccount {
 public:
  // `signed_in.url` is the address of the server. `changed` runs after signing in or out.
  OnlineAccount(std::filesystem::path user, SignedInAccount signed_in, std::function<void()> changed);

  bool HasServer() const { return !url_.empty(); }
  bool SignedIn() const { return !account_.key.empty() && !account_.name.empty(); }
  const std::string& Name() const { return account_.name; }
  const std::string& Key() const { return account_.key; }

  // Call it once per frame while the menu shows. Loads the friends, the boards and the e-mail address now and then.
  void Poll(double now);
  // A question to the server that changes something is running; no other one starts then.
  bool Busy() const { return action_.Running(); }

  struct Message {
    std::string text;
    bool good = true;
  };
  const Message& Said() const { return message_; }
  void Say(std::string text, bool good = true) { message_ = {std::move(text), good}; }

  struct NameStatus {
    std::string text;
    enum class Kind { kNeutral, kFree, kBad } kind = Kind::kNeutral;
  };
  // What to show for a name while it is typed. Asks the server once the typing has paused.
  NameStatus CheckedName(const std::string& typed, double now);

  void CreateName(const std::string& name);
  void Restore(const std::string& key);
  void SignIn(const std::string& email, const std::string& password);
  void ForgotPassword(const std::string& email);
  void SignOut();
  void Delete();

  const LoginInfo* Login() const { return login_loaded_ ? &login_ : nullptr; }
  void SetEmail(const std::string& email, const std::string& password);
  void SetPassword(const std::string& password);
  void RemoveEmail();

  const FriendsOverview* Friends() const { return friends_loaded_ ? &friends_ : nullptr; }
  void SendRequest(const std::string& name);
  void Answer(FriendAction action, const Person& person);

  const BoardsSnapshot* Boards() const { return boards_.get(); }
  bool BoardsFailed() const { return boards_failed_; }

  // The player card: loads what the server knows about a player, and again after a change of the friends.
  void ShowPlayer(const std::string& xuid);
  const PlayerProfile* Player() const { return player_ ? &*player_ : nullptr; }
  bool PlayerFailed() const { return player_failed_; }

 private:
  // One question at a time. The work runs on a thread and returns what to do with the answer on the UI thread.
  class Lane {
   public:
    using Done = std::function<void()>;
    bool Running() const { return state_ != nullptr; }
    void Start(std::function<Done(HttpTransport&)> work);
    Done Take();

   private:
    struct State {
      std::atomic<bool> ready{false};
      Done done;
    };
    std::shared_ptr<State> state_;
  };

  void Act(std::string text, std::function<ActionResult(HttpTransport&)> call, std::function<void()> done);
  void Finish(const RegisterResult& result, bool created);
  bool Store(const std::string& key, const std::string& name);
  void Forget();

  std::filesystem::path user_;
  SignedInAccount account_;
  std::string url_;
  std::function<void()> changed_;
  Message message_;
  Lane action_, name_, login_lane_, friends_lane_, boards_lane_, player_lane_;
  int visit_ = 0;  // goes up with every sign-in and sign-out; an answer for an earlier one is dropped

  double now_ = 0, login_at_ = -1e9, friends_at_ = -1e9, boards_at_ = -1e9, edited_at_ = 0;
  std::string typed_, checked_name_;
  NameCheck check_;
  LoginInfo login_;
  bool login_loaded_ = false, friends_loaded_ = false, boards_failed_ = false;
  FriendsOverview friends_;
  std::shared_ptr<const BoardsSnapshot> boards_;
  std::string player_xuid_;
  std::optional<PlayerProfile> player_;
  bool player_wanted_ = false, player_failed_ = false;
};

}  // namespace gw2::online
