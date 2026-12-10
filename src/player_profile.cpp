#include "player_profile.h"

#include <algorithm>
#include <ctime>
#include <utility>

#include "online_board.h"

namespace gw2::online {
namespace {

const JsonValue* Member(const JsonValue& object, const char* key, JsonValue::Type type) {
  const JsonValue* value = object.Find(key);
  return value && value->type == type ? value : nullptr;
}

}  // namespace

std::optional<PlayerProfile> ParseProfile(std::string_view json) {
  const std::optional<JsonValue> root = ParseJson(json);
  if (!root || root->type != JsonValue::Type::kObject) return std::nullopt;
  const JsonValue* xuid = Member(*root, "xuid", JsonValue::Type::kString);
  const JsonValue* name = Member(*root, "name", JsonValue::Type::kString);
  const JsonValue* since = Member(*root, "member_since", JsonValue::Type::kNumber);
  const JsonValue* relation = Member(*root, "relation", JsonValue::Type::kString);
  const JsonValue* records = Member(*root, "records", JsonValue::Type::kArray);
  if (!xuid || !name || !since || !relation || !records || !XuidFromHex(xuid->text)) return std::nullopt;

  PlayerProfile profile;
  profile.xuid = xuid->text;
  profile.name = name->text;
  profile.member_since = since->number;
  if (relation->text == "self") profile.relation = Relation::kSelf;
  else if (relation->text == "friends") profile.relation = Relation::kFriends;
  else if (relation->text == "sent") profile.relation = Relation::kSent;
  if (const JsonValue* overall = Member(*root, "overall_rank", JsonValue::Type::kNumber); overall && overall->number > 0) {
    profile.overall_rank = static_cast<uint32_t>(std::min<int64_t>(overall->number, UINT32_MAX));
  }
  for (const JsonValue& item : records->items) {
    if (item.type != JsonValue::Type::kObject) return std::nullopt;
    const JsonValue* view = Member(item, "view", JsonValue::Type::kNumber);
    const JsonValue* score = Member(item, "score", JsonValue::Type::kNumber);
    const JsonValue* rank = Member(item, "rank", JsonValue::Type::kNumber);
    if (!view || !score || !rank) return std::nullopt;
    if (view->number < 0 || view->number >= kProfileModes || score->number <= 0 || rank->number <= 0) continue;
    const JsonValue* replay = Member(item, "replay", JsonValue::Type::kBool);
    profile.records[static_cast<size_t>(view->number)] = ProfileRecord{
        score->number, static_cast<uint32_t>(std::min<int64_t>(rank->number, UINT32_MAX)), replay && replay->boolean};
  }
  return profile;
}

std::optional<PlayerProfile> FetchProfile(HttpTransport& transport, const std::string& base_url,
                                          const std::string& token, std::string_view xuid) {
  if (!XuidFromHex(xuid)) return std::nullopt;
  HttpRequest request;
  request.method = "GET";
  request.url = base_url + "/v1/profile/" + std::string(xuid);
  request.bearer = token;
  const HttpResponse response = transport.Send(request);
  if (response.status != 200) return std::nullopt;
  return ParseProfile(response.body);
}

std::string MemberSinceText(int64_t unix_seconds) {
  static const char* const kMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                                        "July",    "August",   "September", "October", "November", "December"};
  const time_t time = static_cast<time_t>(unix_seconds);
  std::tm utc{};
#if defined(_WIN32)
  if (gmtime_s(&utc, &time) != 0) return {};
#else
  if (!gmtime_r(&time, &utc)) return {};
#endif
  return std::string(kMonths[utc.tm_mon]) + " " + std::to_string(utc.tm_year + 1900);
}

std::string ScoreText(int64_t score) {
  std::string text = std::to_string(score);
  for (int i = static_cast<int>(text.size()) - 3; i > (score < 0 ? 1 : 0); i -= 3) text.insert(static_cast<size_t>(i), ",");
  return text;
}

void ProfileCard::Open() {
  view_ = {};
  view_.state = State::kLoading;
}

void ProfileCard::Loaded(std::optional<PlayerProfile> profile) {
  if (!open()) return;
  view_.busy = false;
  if (!profile) {
    // A reload that fails leaves what is shown.
    if (view_.state != State::kReady) view_.state = State::kFailed;
    return;
  }
  view_.profile = std::move(*profile);
  view_.state = State::kReady;
  view_.confirming = false;
  if (view_.profile.relation == Relation::kSelf && view_.cursor == kFriendButton) view_.cursor = 0;
}

void ProfileCard::FriendChangeFailed(std::string why) {
  if (!open()) return;
  view_.busy = false;
  view_.message = std::move(why);
}

ProfileCard::Action ProfileCard::Press(uint16_t pressed) {
  if (!open()) return Action::kNone;
  if (view_.confirming) {
    if (pressed & kCardB) {
      view_.confirming = false;
    } else if (pressed & (kCardLeft | kCardRight)) {
      view_.confirm_remove = !view_.confirm_remove;
    } else if (pressed & kCardA) {
      view_.confirming = false;
      if (view_.confirm_remove) {
        view_.busy = true;
        return Action::kRemoveFriend;
      }
    }
    return Action::kNone;
  }
  if (pressed & kCardB) return Action::kClose;
  if (view_.state != State::kReady) return Action::kNone;

  const int first = view_.profile.relation == Relation::kSelf ? 0 : kFriendButton;
  if (pressed & kCardUp) view_.cursor = std::max(first, view_.cursor - 1);
  if (pressed & kCardDown) view_.cursor = std::min(kProfileModes - 1, view_.cursor + 1);
  if (!(pressed & kCardA)) return Action::kNone;

  if (view_.cursor != kFriendButton) {
    const auto& record = view_.profile.records[static_cast<size_t>(view_.cursor)];
    return record && record->replay ? Action::kWatch : Action::kNone;
  }
  if (view_.busy) return Action::kNone;
  view_.message.clear();
  if (view_.profile.relation == Relation::kNone) {
    view_.busy = true;
    return Action::kAddFriend;
  }
  if (view_.profile.relation == Relation::kFriends) {
    view_.confirming = true;
    view_.confirm_remove = false;
  }
  return Action::kNone;
}

}  // namespace gw2::online
