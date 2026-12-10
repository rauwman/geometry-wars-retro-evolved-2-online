// Tests of the player card: the server's answer and what the controller does on the card.
#include <cstdio>
#include <string>

#include "player_profile.h"

using namespace gw2::online;

static int g_failures = 0;
static void Check(bool ok, const std::string& what) {
  std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
  if (!ok) ++g_failures;
}

static const char* kAnswer =
    R"({"xuid":"E000AAAAAAAAAAAA","name":"Anna","member_since":1796083200,"overall_rank":null,"relation":"none",)"
    R"("records":[{"view":0,"score":5000,"rank":2,"replay":true},{"view":4,"score":300,"rank":9,"replay":false},)"
    R"({"view":9,"score":1,"rank":1,"replay":false}]})";

int main() {
  using Action = ProfileCard::Action;
  using State = ProfileCard::State;

  const auto parsed = ParseProfile(kAnswer);
  Check(parsed.has_value(), "the server's answer parses");
  Check(parsed && parsed->name == "Anna" && parsed->relation == Relation::kNone && !parsed->overall_rank,
        "name, relation, no overall rank");
  Check(parsed && parsed->records[0] && parsed->records[0]->score == 5000 && parsed->records[0]->rank == 2 &&
            parsed->records[0]->replay && !parsed->records[1] && parsed->records[4] && !parsed->records[4]->replay,
        "records sit at their mode, unknown modes are skipped");
  const auto ranked = ParseProfile(
      R"({"xuid":"E000AAAAAAAAAAAA","name":"A","member_since":1,"overall_rank":4,"relation":"friends","records":[]})");
  Check(ranked && ranked->overall_rank == 4u && ranked->relation == Relation::kFriends, "overall rank and friends");
  Check(!ParseProfile("{}") && !ParseProfile("nonsense") && !ParseProfile(R"({"detail":"Not found"})"),
        "anything else is not a profile");

  Check(MemberSinceText(1796083200) == "December 2026", "month and year");
  Check(ScoreText(5) == "5" && ScoreText(1000) == "1,000" && ScoreText(18966420) == "18,966,420", "thousands");

  ProfileCard card;
  Check(card.Press(kCardA) == Action::kNone && !card.open(), "closed: nothing happens");
  card.Open();
  Check(card.view().state == State::kLoading && card.Press(kCardA) == Action::kNone, "loading: A does nothing");
  Check(card.Press(kCardB) == Action::kClose, "loading: B closes");
  card.Loaded(std::nullopt);
  Check(card.view().state == State::kFailed && card.Press(kCardB) == Action::kClose, "failed: B closes");

  card.Open();
  card.Loaded(parsed);
  Check(card.view().state == State::kReady && card.view().cursor == 0, "the cursor starts on the first record");
  Check(card.Press(kCardA) == Action::kWatch && card.watch_view() == 0, "A on a record with a replay watches it");
  card.Press(kCardDown);
  Check(card.view().cursor == 1 && card.Press(kCardA) == Action::kNone, "no score, nothing to watch");
  for (int i = 0; i < 10; ++i) card.Press(kCardDown);
  Check(card.view().cursor == 5, "down stops at the last mode");
  for (int i = 0; i < 10; ++i) card.Press(kCardUp);
  Check(card.view().cursor == ProfileCard::kFriendButton, "up reaches the friend button");
  Check(card.Press(kCardA) == Action::kAddFriend && card.view().busy, "A there asks to be friends");
  Check(card.Press(kCardA) == Action::kNone, "only once while it is on its way");
  card.FriendChangeFailed("Your friend list is full");
  Check(!card.view().busy && card.view().message == "Your friend list is full", "a refusal is shown");

  PlayerProfile sent = *parsed;
  sent.relation = Relation::kSent;
  card.Loaded(sent);
  Check(card.Press(kCardA) == Action::kNone, "a request that was sent cannot be sent again");

  PlayerProfile friends = *parsed;
  friends.relation = Relation::kFriends;
  card.Loaded(friends);
  Check(card.Press(kCardA) == Action::kNone && card.view().confirming && !card.view().confirm_remove,
        "removing asks first, with Cancel marked");
  Check(card.Press(kCardA) == Action::kNone && !card.view().confirming, "A on Cancel keeps the friend");
  card.Press(kCardA);
  Check(card.Press(kCardB) == Action::kNone && !card.view().confirming && card.open(), "B leaves the question only");
  card.Press(kCardA);
  card.Press(kCardLeft);
  Check(card.Press(kCardA) == Action::kRemoveFriend, "Remove removes");
  card.Loaded(std::nullopt);
  Check(card.view().state == State::kReady, "a reload that fails keeps the card");

  PlayerProfile self = *parsed;
  self.relation = Relation::kSelf;
  card.Open();
  card.Loaded(self);
  card.Press(kCardUp);
  Check(card.view().cursor == 0, "one's own card has no friend button");

  std::printf(g_failures ? "%d FAILED\n" : "PLAYER PROFILE TESTS OK\n", g_failures);
  return g_failures ? 1 : 0;
}
