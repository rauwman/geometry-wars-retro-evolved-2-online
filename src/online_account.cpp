#include "online_account.h"

#include <thread>
#include <utility>

#include <rex/logging/log_category.h>

namespace gw2::online {
namespace {
constexpr double kNamePause = 0.4, kFriendsEvery = 20.0, kBoardsEvery = 30.0, kLoginEvery = 30.0;
constexpr double kLoginPendingEvery = 5.0;  // while a link in a mail waits to be opened
constexpr double kNow = -1e9;
}  // namespace

void OnlineAccount::Lane::Start(std::function<Done(HttpTransport&)> work) {
  if (state_) return;
  state_ = std::make_shared<State>();
  std::thread([state = state_, work = std::move(work)] {
    const auto transport = MakeSystemTransport();
    state->done = work(*transport);
    state->ready.store(true, std::memory_order_release);
  }).detach();
}

OnlineAccount::Lane::Done OnlineAccount::Lane::Take() {
  if (!state_ || !state_->ready.load(std::memory_order_acquire)) return {};
  return std::move(std::exchange(state_, nullptr)->done);
}

OnlineAccount::OnlineAccount(std::filesystem::path user, SignedInAccount signed_in, std::function<void()> changed)
    : user_(std::move(user)), account_(std::move(signed_in)), url_(NormalizeBaseUrl(account_.url)),
      changed_(std::move(changed)) {}

void OnlineAccount::Poll(double now) {
  now_ = now;
  for (Lane* lane : {&action_, &name_, &login_lane_, &friends_lane_, &boards_lane_, &player_lane_}) {
    if (const auto done = lane->Take()) done();
  }
  if (!HasServer()) return;
  const int visit = visit_;
  if (!login_lane_.Running() && now - login_at_ >= (login_.pending ? kLoginPendingEvery : kLoginEvery)) {
    login_at_ = now;
    login_lane_.Start([this, visit, url = url_, key = account_.key](HttpTransport& transport) -> Lane::Done {
      return [this, visit, info = FetchLogin(transport, url, key)] {
        if (visit != visit_ || !info.ok()) return;
        if (login_.pending && !info.pending && !info.email.empty()) Say("Your e-mail address is confirmed.");
        login_ = info, login_loaded_ = true;
      };
    });
  }
  if (SignedIn() && !boards_lane_.Running() && now - boards_at_ >= kBoardsEvery) {
    boards_at_ = now;
    boards_lane_.Start([this, visit, url = url_, key = account_.key](HttpTransport& transport) -> Lane::Done {
      return [this, visit, result = FetchBoards(transport, url, key, {})] {
        if (visit != visit_) return;
        boards_failed_ = result.kind != FetchKind::kUpdated;
        if (!boards_failed_) boards_ = result.snapshot;
      };
    });
  }
  if (SignedIn() && !player_lane_.Running() && std::exchange(player_wanted_, false)) {
    player_lane_.Start([this, visit, url = url_, key = account_.key, xuid = player_xuid_](HttpTransport& transport) -> Lane::Done {
      return [this, visit, xuid, profile = FetchProfile(transport, url, key, xuid)] {
        if (visit != visit_ || xuid != player_xuid_) return;
        if (profile) player_ = profile;
        player_failed_ = !player_;  // a card that is shown stays
      };
    });
  }
  if (SignedIn() && !friends_lane_.Running() && now - friends_at_ >= kFriendsEvery) {
    friends_at_ = now;
    friends_lane_.Start([this, visit, url = url_, key = account_.key](HttpTransport& transport) -> Lane::Done {
      return [this, visit, result = FetchFriends(transport, url, key)] {
        if (visit != visit_ || !result.ok()) return;
        friends_ = result.overview, friends_loaded_ = true;
      };
    });
  }
}

void OnlineAccount::ShowPlayer(const std::string& xuid) {
  player_xuid_ = xuid, player_.reset(), player_failed_ = false, player_wanted_ = !xuid.empty();
}

OnlineAccount::NameStatus OnlineAccount::CheckedName(const std::string& typed, double now) {
  using Kind = NameStatus::Kind;
  if (typed != typed_) typed_ = typed, edited_at_ = now;
  if (typed.empty()) return {"Type the name you want."};
  if (std::string problem = NameProblem(typed); !problem.empty()) return {std::move(problem), Kind::kBad};
  if (checked_name_ == typed) {
    switch (check_.state) {
      case NameState::kAvailable: return {"Free: " + typed + " is yours to take.", Kind::kFree};
      case NameState::kTaken: return {typed + " is already taken.", Kind::kBad};
      case NameState::kInvalid: return {check_.message, Kind::kBad};
      case NameState::kUnreachable:
        return {check_.message.empty() ? "Could not reach the server." : check_.message, Kind::kBad};
    }
  }
  if (!name_.Running() && !Busy() && now - edited_at_ >= kNamePause) {
    name_.Start([this, url = url_, typed](HttpTransport& transport) -> Lane::Done {
      return [this, typed, check = CheckName(transport, url, typed)] { check_ = check, checked_name_ = typed; };
    });
  }
  return {"Checking..."};
}

// Runs a question that changes something. `done` runs when the server agreed; otherwise its reason is shown.
void OnlineAccount::Act(std::string text, std::function<ActionResult(HttpTransport&)> call, std::function<void()> done) {
  if (Busy()) return;
  Say(std::move(text));
  action_.Start([this, call = std::move(call), done = std::move(done)](HttpTransport& transport) -> Lane::Done {
    return [this, done, result = call(transport)] {
      if (result.ok()) return done();
      Say(result.message.empty() ? DescribeError(result.error) : result.message, false);
    };
  });
}

bool OnlineAccount::Store(const std::string& key, const std::string& name) {
  if (!WriteSignedInAccount(user_, key, name)) return false;
  account_.key = key, account_.name = name;
  Forget();
  if (changed_) changed_();
  return true;
}

// Drops what belongs to the account that was signed in before.
void OnlineAccount::Forget() {
  ++visit_;
  login_ = {}, friends_ = {}, boards_.reset(), checked_name_.clear();
  login_loaded_ = friends_loaded_ = boards_failed_ = false;
  login_at_ = friends_at_ = boards_at_ = kNow;
}

void OnlineAccount::Finish(const RegisterResult& result, bool created) {
  if (!result.ok()) return Say(result.message.empty() ? DescribeError(result.error) : result.message, false);
  const std::string& name = result.account.name;
  if (Store(result.account.token, name)) {
    Say(created ? "Welcome, " + name + "! Copy your account key on the Account tab and keep it safe: it is the only way to "
                                       "get this name back."
                : "Welcome back, " + name + "! Your scores go to the leaderboard again.");
    REXLOG_INFO("Online: {} \"{}\"", created ? "created the name" : "signed in as", name);
  } else {
    Say(created ? "The name was created but could not be saved here. Check that the data folder is writable."
                : "The account was found but could not be saved here. Check that the data folder is writable.", false);
  }
}

void OnlineAccount::CreateName(const std::string& name) {
  if (Busy()) return;
  Say("Creating your name...");
  action_.Start([this, url = url_, name](HttpTransport& transport) -> Lane::Done {
    return [this, result = Register(transport, url, name)] { Finish(result, true); };
  });
}

void OnlineAccount::Restore(const std::string& key) {
  if (Busy()) return;
  Say("Restoring your account...");
  action_.Start([this, url = url_, key](HttpTransport& transport) -> Lane::Done {
    return [this, result = online::Restore(transport, url, key)] { Finish(result, false); };
  });
}

void OnlineAccount::SignIn(const std::string& email, const std::string& password) {
  if (Busy()) return;
  Say("Signing in...");
  action_.Start([this, url = url_, email, password](HttpTransport& transport) -> Lane::Done {
    return [this, result = online::SignIn(transport, url, email, password)] { Finish(result, false); };
  });
}

void OnlineAccount::ForgotPassword(const std::string& email) {
  Act("Sending the mail...", [url = url_, email](HttpTransport& t) { return RequestPasswordReset(t, url, email); },
      [this] { Say("If this address belongs to an account, a mail with a link is on its way."); });
}

void OnlineAccount::SignOut() {
  if (Busy()) return;
  if (Store({}, {})) {
    Say("Signed out. Your scores stay on this PC.");
  } else {
    Say("Could not save the settings.", false);
  }
}

void OnlineAccount::Delete() {
  Act("Deleting your account...", [url = url_, key = account_.key](HttpTransport& t) { return DeleteAccount(t, url, key); },
      [this] {
        if (Store({}, {})) {
          Say("Your online account is deleted. Your scores stay on this PC.");
          REXLOG_INFO("Online: the account was deleted");
        } else {
          Say("The account was deleted on the server, but this PC could not forget the key. Use Sign out.", false);
        }
      });
}

void OnlineAccount::SetEmail(const std::string& email, const std::string& password) {
  Act("Sending the mail...",
      [url = url_, key = account_.key, email, password](HttpTransport& t) {
        return online::SetEmail(t, url, key, email, password);
      },
      [this] {
        login_.pending = true, login_at_ = kNow;
        Say("Mail sent. Open the link in it to confirm the address.");
      });
}

void OnlineAccount::SetPassword(const std::string& password) {
  Act("Saving...",
      [url = url_, key = account_.key, password](HttpTransport& t) { return online::SetPassword(t, url, key, password); },
      [this] { login_at_ = kNow, Say("Password saved."); });
}

void OnlineAccount::RemoveEmail() {
  Act("Removing...", [url = url_, key = account_.key](HttpTransport& t) { return online::RemoveEmail(t, url, key); },
      [this] { login_ = {}, login_loaded_ = false, login_at_ = kNow, Say("E-mail address and password removed."); });
}

void OnlineAccount::SendRequest(const std::string& name) {
  if (Busy()) return;
  Say("Sending the request...");
  action_.Start([this, url = url_, key = account_.key, name](HttpTransport& transport) -> Lane::Done {
    return [this, result = SendFriendRequest(transport, url, key, name)] {
      if (!result.ok()) return Say(result.message.empty() ? DescribeError(result.error) : result.message, false);
      Say(result.friends ? "You and " + result.person.name + " are friends now."
                         : "Request sent to " + result.person.name + ". It counts as soon as they accept it.");
      friends_at_ = boards_at_ = kNow, player_wanted_ = !player_xuid_.empty();
    };
  });
}

void OnlineAccount::Answer(FriendAction action, const Person& person) {
  if (Busy()) return;
  message_ = {};
  action_.Start([this, url = url_, key = account_.key, action, person](HttpTransport& transport) -> Lane::Done {
    return [this, action, name = person.name, result = AnswerFriend(transport, url, key, action, person.xuid)] {
      friends_at_ = boards_at_ = kNow, player_wanted_ = !player_xuid_.empty();  // also after a refusal: the list may be out of date
      if (!result.ok()) return Say(result.message.empty() ? DescribeError(result.error) : result.message, false);
      switch (action) {
        case FriendAction::kAccept: return Say("You and " + name + " are friends now.");
        case FriendAction::kDecline: return Say("Request declined. " + name + " is not told.");
        case FriendAction::kCancel: return Say("Request to " + name + " canceled.");
        case FriendAction::kRemove: return Say(name + " is no longer your friend.");
      }
    };
  });
}

}  // namespace gw2::online
