#include "online_board.h"

#include <algorithm>
#include <cctype>
#include <chrono>

namespace gw2::online {
namespace {

constexpr int kMaxDepth = 8;
constexpr uint32_t kBoardLimit = 100;

class JsonReader {
 public:
  explicit JsonReader(std::string_view text) : text_(text) {}

  std::optional<JsonValue> Parse() {
    JsonValue value;
    if (!Value(value, 0)) return std::nullopt;
    Skip();
    if (pos_ != text_.size()) return std::nullopt;
    return value;
  }

 private:
  void Skip() {
    while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) ++pos_;
  }

  bool Literal(std::string_view word) {
    if (text_.substr(pos_, word.size()) != word) return false;
    pos_ += word.size();
    return true;
  }

  bool String(std::string& out) {
    if (pos_ >= text_.size() || text_[pos_] != '"') return false;
    ++pos_;
    while (pos_ < text_.size()) {
      const char c = text_[pos_++];
      if (c == '"') return true;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (pos_ >= text_.size()) return false;
      const char escape = text_[pos_++];
      switch (escape) {
        case '"': case '\\': case '/': out += escape; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
          if (pos_ + 4 > text_.size()) return false;
          unsigned code = 0;
          for (int i = 0; i < 4; ++i) {
            const char h = text_[pos_++];
            code <<= 4;
            if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
            else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
            else return false;
          }
          if (code < 0x80) {
            out += static_cast<char>(code);
          } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
          } else {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
          }
          break;
        }
        default: return false;
      }
    }
    return false;
  }

  bool Number(JsonValue& out) {
    const size_t start = pos_;
    if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
    const size_t digits = pos_;
    int64_t value = 0;
    while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
      const int digit = text_[pos_++] - '0';
      if (value > (INT64_MAX - digit) / 10) return false;
      value = value * 10 + digit;
    }
    if (pos_ == digits) return false;
    // A fraction or exponent is read past and ignored: the server sends integers.
    if (pos_ < text_.size() && text_[pos_] == '.') {
      ++pos_;
      while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
    }
    if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
      while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
    }
    out.type = JsonValue::Type::kNumber;
    out.number = text_[start] == '-' ? -value : value;
    return true;
  }

  bool Value(JsonValue& out, int depth) {
    if (depth > kMaxDepth) return false;
    Skip();
    if (pos_ >= text_.size()) return false;
    const char c = text_[pos_];
    if (c == '{') {
      ++pos_;
      out.type = JsonValue::Type::kObject;
      Skip();
      if (pos_ < text_.size() && text_[pos_] == '}') {
        ++pos_;
        return true;
      }
      for (;;) {
        Skip();
        std::string key;
        if (!String(key)) return false;
        Skip();
        if (pos_ >= text_.size() || text_[pos_++] != ':') return false;
        JsonValue member;
        if (!Value(member, depth + 1)) return false;
        out.member_names.push_back(std::move(key));
        out.member_values.push_back(std::move(member));
        Skip();
        if (pos_ >= text_.size()) return false;
        const char next = text_[pos_++];
        if (next == '}') return true;
        if (next != ',') return false;
      }
    }
    if (c == '[') {
      ++pos_;
      out.type = JsonValue::Type::kArray;
      Skip();
      if (pos_ < text_.size() && text_[pos_] == ']') {
        ++pos_;
        return true;
      }
      for (;;) {
        JsonValue item;
        if (!Value(item, depth + 1)) return false;
        out.items.push_back(std::move(item));
        Skip();
        if (pos_ >= text_.size()) return false;
        const char next = text_[pos_++];
        if (next == ']') return true;
        if (next != ',') return false;
      }
    }
    if (c == '"') {
      out.type = JsonValue::Type::kString;
      return String(out.text);
    }
    if (c == 't') {
      out.type = JsonValue::Type::kBool;
      out.boolean = true;
      return Literal("true");
    }
    if (c == 'f') {
      out.type = JsonValue::Type::kBool;
      return Literal("false");
    }
    if (c == 'n') return Literal("null");
    return Number(out);
  }

  std::string_view text_;
  size_t pos_ = 0;
};

}  // namespace

const JsonValue* JsonValue::Find(std::string_view key) const {
  for (size_t i = 0; i < member_names.size(); ++i) {
    if (member_names[i] == key) return &member_values[i];
  }
  return nullptr;
}

std::optional<JsonValue> ParseJson(std::string_view text) {
  return JsonReader(text).Parse();
}

namespace {

uint32_t ClampRank(int64_t value) {
  return value > 0 ? static_cast<uint32_t>(std::min<int64_t>(value, UINT32_MAX)) : 0;
}

// An array of {xuid, name, score[, rank][, replay]}. False when it is not that.
bool ParseRows(const JsonValue& rows, std::vector<BoardRow>& out) {
  if (rows.type != JsonValue::Type::kArray) return false;
  for (const JsonValue& row : rows.items) {
    const JsonValue* xuid = row.Find("xuid");
    const JsonValue* name = row.Find("name");
    const JsonValue* score = row.Find("score");
    if (row.type != JsonValue::Type::kObject || !xuid || !name || !score || xuid->type != JsonValue::Type::kString ||
        name->type != JsonValue::Type::kString || score->type != JsonValue::Type::kNumber || score->number <= 0) {
      return false;
    }
    const JsonValue* rank = row.Find("rank");
    const JsonValue* replay = row.Find("replay");
    out.push_back({xuid->text, name->text, score->number,
                   rank && rank->type == JsonValue::Type::kNumber ? ClampRank(rank->number) : 0,
                   replay && replay->type == JsonValue::Type::kBool && replay->boolean});
  }
  return true;
}

// An array of {xuid, name}. False when it is not that.
bool ParsePeople(const JsonValue* list, std::vector<Person>& out) {
  if (!list || list->type != JsonValue::Type::kArray) return false;
  for (const JsonValue& item : list->items) {
    const JsonValue* xuid = item.Find("xuid");
    const JsonValue* name = item.Find("name");
    if (item.type != JsonValue::Type::kObject || !xuid || !name || xuid->type != JsonValue::Type::kString ||
        name->type != JsonValue::Type::kString) {
      return false;
    }
    out.push_back({xuid->text, name->text});
  }
  return true;
}

}  // namespace

std::optional<BoardsSnapshot> ParseBoards(std::string_view json) {
  const auto root = ParseJson(json);
  if (!root || root->type != JsonValue::Type::kObject) return std::nullopt;
  const JsonValue* views = root->Find("views");
  if (!views || views->type != JsonValue::Type::kObject) return std::nullopt;

  BoardsSnapshot out;
  if (const JsonValue* revision = root->Find("revision"); revision && revision->type == JsonValue::Type::kNumber) {
    out.revision = revision->number;
  }
  if (const JsonValue* me = root->Find("me"); me && me->type == JsonValue::Type::kString) out.me = me->text;
  if (const JsonValue* friends = root->Find("friends"); !ParsePeople(friends, out.friends)) out.friends.clear();

  for (size_t member = 0; member < views->member_names.size(); ++member) {
    const std::string& key = views->member_names[member];
    const JsonValue& board = views->member_values[member];
    if (board.type != JsonValue::Type::kObject || key.empty() || key.size() > 3) continue;
    uint32_t id = 0;
    bool numeric = true;
    for (const char c : key) {
      if (!std::isdigit(static_cast<unsigned char>(c))) numeric = false;
      id = id * 10 + static_cast<uint32_t>(c - '0');
    }
    if (!numeric || id >= kBoards) continue;

    ServerBoard parsed;
    if (const JsonValue* total = board.Find("total"); total && total->type == JsonValue::Type::kNumber && total->number >= 0) {
      parsed.total = static_cast<uint32_t>(std::min<int64_t>(total->number, UINT32_MAX));
    }
    const JsonValue* rows = board.Find("rows");
    if (!rows || !ParseRows(*rows, parsed.rows)) return std::nullopt;
    // The next three are newer than the first version of the API: absent or malformed means "none".
    if (const JsonValue* mine = board.Find("mine"); mine && mine->type == JsonValue::Type::kObject) {
      const JsonValue* rank = mine->Find("rank");
      const JsonValue* score = mine->Find("score");
      if (rank && score && rank->type == JsonValue::Type::kNumber && score->type == JsonValue::Type::kNumber &&
          rank->number > 0 && score->number > 0) {
        parsed.mine = OwnRank{static_cast<uint32_t>(std::min<int64_t>(rank->number, UINT32_MAX)), score->number};
      }
    }
    if (const JsonValue* around = board.Find("around"); around && !ParseRows(*around, parsed.around)) parsed.around.clear();
    if (const JsonValue* friends = board.Find("friends"); friends && !ParseRows(*friends, parsed.friends)) {
      parsed.friends.clear();
    }
    out.views[id] = std::move(parsed);
  }
  return out;
}

uint64_t XuidFromHex(std::string_view hex) {
  if (hex.size() != 16) return 0;
  uint64_t value = 0;
  for (const char c : hex) {
    value <<= 4;
    if (c >= '0' && c <= '9') value |= static_cast<uint64_t>(c - '0');
    else if (c >= 'a' && c <= 'f') value |= static_cast<uint64_t>(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') value |= static_cast<uint64_t>(c - 'A' + 10);
    else return 0;
  }
  return value;
}

namespace {

struct Entry {
  uint64_t xuid;
  std::string name;
  int64_t score;
  uint32_t rank;  // the server's rank, 0 when the entry is ranked here
};

// The rows of one list as the game shows them: the player's own row under the game's id, with the better of the
// server's score and the one on this PC, ranked from 1 by score.
live::Page MergeOwn(uint32_t view, const std::vector<BoardRow>& rows, uint32_t total, const OwnPlayer& own) {
  std::vector<Entry> entries;
  bool own_listed = false;
  for (const BoardRow& row : rows) {
    if (!own.server_xuid.empty() && row.xuid == own.server_xuid) {
      own_listed = true;
      const int64_t score = own.best ? std::max(*own.best, row.score) : row.score;
      entries.push_back({own.local_xuid, own.name.empty() ? row.name : own.name, score, 0});
    } else {
      entries.push_back({XuidFromHex(row.xuid), row.name, row.score, 0});
    }
  }
  if (!own_listed && own.best && *own.best > 0) {
    entries.push_back({own.local_xuid, own.name, *own.best, 0});
    ++total;
  }
  std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.score > b.score; });

  live::Page out{.board = view};
  out.players = std::max<uint32_t>(total, static_cast<uint32_t>(entries.size()));
  uint32_t rank = 1;
  for (Entry& entry : entries) out.lines.push_back({{entry.xuid, std::move(entry.name)}, entry.score, rank++});
  return out;
}

}  // namespace

live::Page CombinedView(uint32_t view, const ServerBoard* board, const OwnPlayer& own) {
  if (!board) return MergeOwn(view, {}, 0, own);
  const bool in_top = !own.server_xuid.empty() &&
                      std::any_of(board->rows.begin(), board->rows.end(),
                                  [&](const BoardRow& row) { return row.xuid == own.server_xuid; });
  if (in_top || !board->mine) return MergeOwn(view, board->rows, board->total, own);

  // Below the top rows: the server's ranks stay, the player's row sits at their place among the rows around them.
  std::vector<Entry> entries;
  for (size_t i = 0; i < board->rows.size(); ++i) {
    const BoardRow& row = board->rows[i];
    entries.push_back({XuidFromHex(row.xuid), row.name, row.score, row.rank ? row.rank : static_cast<uint32_t>(i + 1)});
  }
  uint32_t top_rank = 0;
  for (const Entry& entry : entries) top_rank = std::max(top_rank, entry.rank);
  const int64_t own_score = own.best ? std::max(*own.best, board->mine->score) : board->mine->score;
  bool own_added = false;
  for (const BoardRow& row : board->around) {
    if (row.rank == 0) continue;
    if (!own.server_xuid.empty() && row.xuid == own.server_xuid) {
      entries.push_back({own.local_xuid, own.name.empty() ? row.name : own.name, own_score, board->mine->rank});
      own_added = true;
    } else if (row.rank > top_rank) {  // not one of the top rows already
      entries.push_back({XuidFromHex(row.xuid), row.name, row.score, row.rank});
    }
  }
  if (!own_added) entries.push_back({own.local_xuid, own.name, own_score, board->mine->rank});
  std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.rank < b.rank; });

  live::Page out{.board = view};
  out.players = std::max<uint32_t>(board->total, entries.empty() ? 0 : entries.back().rank);
  for (Entry& entry : entries) out.lines.push_back({{entry.xuid, std::move(entry.name)}, entry.score, entry.rank});
  return out;
}

live::Page FriendsView(uint32_t view, const ServerBoard* board, const OwnPlayer& own) {
  const std::vector<BoardRow> none;
  const std::vector<BoardRow>& rows = board ? board->friends : none;
  return MergeOwn(view, rows, static_cast<uint32_t>(rows.size()), own);
}

live::Page LinesFrom(live::Page page, uint32_t place, uint32_t most) {
  std::erase_if(page.lines, [place](const live::Line& line) { return line.place < place; });
  page.lines.resize(std::min<size_t>({page.lines.size(), most, live::kMostLines}));
  return page;
}

live::Page LinesAround(live::Page page, uint64_t player, uint32_t most) {
  most = std::min(most, live::kMostLines);
  const auto own = std::ranges::find(page.lines, player, [](const live::Line& line) { return line.player.id; });
  if (own == page.lines.end()) return page.lines.clear(), page;
  const uint32_t place = own->place;
  return LinesFrom(std::move(page), place > most / 2 ? place - most / 2 : 1, most);
}

std::optional<FriendsOverview> ParseFriends(std::string_view json) {
  const auto root = ParseJson(json);
  if (!root || root->type != JsonValue::Type::kObject) return std::nullopt;
  FriendsOverview out;
  if (!ParsePeople(root->Find("friends"), out.friends) || !ParsePeople(root->Find("incoming"), out.incoming) ||
      !ParsePeople(root->Find("outgoing"), out.outgoing)) {
    return std::nullopt;
  }
  return out;
}

FriendsResult FetchFriends(HttpTransport& transport, const std::string& base_url, const std::string& token) {
  HttpRequest request;
  request.method = "GET";
  request.url = base_url + "/v1/friends";
  request.bearer = token;
  const HttpResponse response = transport.Send(request);

  FriendsResult result;
  switch (response.status) {
    case 200:
      if (auto parsed = ParseFriends(response.body)) {
        result.error = AccountError::kNone;
        result.overview = std::move(*parsed);
        return result;
      }
      result.error = AccountError::kServer;
      break;
    case 0: result.error = AccountError::kUnreachable; break;
    case 401: result.error = AccountError::kBadToken; break;
    case 429: result.error = AccountError::kRateLimited; break;
    default: result.error = AccountError::kServer; break;
  }
  result.message = DescribeError(result.error);
  return result;
}

FetchResult FetchBoards(HttpTransport& transport, const std::string& base_url, const std::string& token,
                        const std::string& etag) {
  HttpRequest request;
  request.method = "GET";
  request.url = base_url + "/v1/boards?limit=" + std::to_string(kBoardLimit);
  request.bearer = token;
  request.if_none_match = etag;
  const HttpResponse response = transport.Send(request);

  FetchResult result;
  result.etag = etag;
  if (response.status == 304) {
    result.kind = FetchKind::kUnchanged;
  } else if (response.status == 401 || response.status == 403) {
    result.kind = FetchKind::kRejected;
    result.message = "the server refused the account";
  } else if (response.status != 200) {
    result.message = response.status == 0 ? (response.error.empty() ? "no connection" : response.error)
                                          : "server answered " + std::to_string(response.status);
  } else if (auto parsed = ParseBoards(response.body)) {
    result.kind = FetchKind::kUpdated;
    result.snapshot = std::make_shared<const BoardsSnapshot>(std::move(*parsed));
    result.etag = response.etag;
  } else {
    result.message = "the answer was not a leaderboard";
  }
  return result;
}

BoardCache::BoardCache(ClientConfig config, std::unique_ptr<HttpTransport> transport, Log log, BoardTiming timing)
    : config_(std::move(config)), transport_(std::move(transport)), log_(std::move(log)), timing_(timing) {
  worker_ = std::thread([this] { Run(); });
}

BoardCache::~BoardCache() {
  {
    std::lock_guard lock(mutex_);
    stop_ = true;
  }
  wake_.notify_all();
  if (worker_.joinable()) worker_.join();
}

void BoardCache::Refresh() {
  {
    std::lock_guard lock(mutex_);
    wanted_ = true;
  }
  wake_.notify_all();
}

std::shared_ptr<const BoardsSnapshot> BoardCache::Snapshot() const {
  std::lock_guard lock(mutex_);
  return snapshot_;
}

bool BoardCache::WaitForFirstAnswer(int timeout_ms) const {
  std::unique_lock lock(mutex_);
  return answered_.wait_for(lock, std::chrono::milliseconds(timeout_ms), [this] { return attempts_ > 0 || stop_; }) &&
         attempts_ > 0;
}

int BoardCache::Fetches() const {
  std::lock_guard lock(mutex_);
  return fetches_;
}

bool BoardCache::Rejected() const {
  std::lock_guard lock(mutex_);
  return rejected_;
}

void BoardCache::Run() {
  std::unique_lock lock(mutex_);
  bool failed_before = false;
  while (!stop_) {
    wake_.wait(lock, [this] { return stop_ || wanted_; });
    if (stop_) break;
    wanted_ = false;
    const std::string etag = etag_;
    lock.unlock();

    const FetchResult result = FetchBoards(*transport_, config_.url, config_.token, etag);

    lock.lock();
    ++attempts_;
    answered_.notify_all();
    switch (result.kind) {
      case FetchKind::kUpdated:
        snapshot_ = result.snapshot;
        etag_ = result.etag;
        ++fetches_;
        failed_before = false;
        break;
      case FetchKind::kUnchanged:
        ++fetches_;
        failed_before = false;
        break;
      case FetchKind::kRejected:
        rejected_ = true;
        if (log_) log_("Friends' boards are off for this session: " + result.message);
        return;
      case FetchKind::kFailed:
        if (!failed_before && log_) log_("Could not load the friends' boards (" + result.message + "), will retry");
        failed_before = true;
        break;
    }
    // The next fetch comes after the poll interval, or sooner when Refresh() is called.
    wake_.wait_for(lock, std::chrono::milliseconds(timing_.poll_ms), [this] { return stop_ || wanted_; });
    wanted_ = true;
  }
}

live::Page BoardsOnline::Ask(uint32_t view, const live::Question& question) const {
  using Kind = live::Question::Kind;
  const auto boards = cache_.Snapshot();
  if (!boards) return here_.Ask(view, question);
  const auto found = boards->views.find(view);
  const ServerBoard* const board = found != boards->views.end() ? &found->second : nullptr;
  OwnPlayer own{boards->me, me_.id, me_.name, std::nullopt};
  if (const int64_t best = own_best_(view)) own.best = best;

  if (question.kind == Kind::kFromPlace) return LinesFrom(CombinedView(view, board, own), question.place, question.most);
  if (question.kind == Kind::kAroundPlayer) {
    return question.Names(me_.id) ? LinesAround(CombinedView(view, board, own), me_.id, question.most) : live::Page{.board = view};
  }
  // The Friends board. Who has no score has no line, except the player: the game looks for that one. A score from offline
  // play is not in it, only what the server knows or what was played online in this run.
  live::Page page = FriendsView(view, board, own);
  std::erase_if(page.lines, [&](const live::Line& line) { return !question.Names(line.player.id); });
  const bool listed = std::ranges::any_of(page.lines, [&](const live::Line& line) { return line.player.id == me_.id; });
  if (!listed && question.Names(me_.id)) page.lines.push_back({me_, 0, 0});
  return page;
}

// Who accepted a request, and nobody else. The ids are those of the boards, so the game finds their lines with them.
std::vector<live::Player> BoardsOnline::Friends() const {
  // The game asks once, right at the start, possibly before the first answer of the server.
  if (!cache_.Snapshot()) cache_.WaitForFirstAnswer(2500);
  const auto boards = cache_.Snapshot();
  std::vector<live::Player> friends;
  if (!boards) return friends;
  for (const Person& person : boards->friends) {
    const uint64_t id = person.xuid == boards->me ? 0 : XuidFromHex(person.xuid);
    if (id) friends.push_back({id, person.name});
  }
  std::ranges::sort(friends, {}, &live::Player::name);
  friends.resize(std::min<size_t>(friends.size(), live::kMostLines));
  return friends;
}

}  // namespace gw2::online
