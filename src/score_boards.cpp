#include "score_boards.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <sstream>
#include <system_error>

namespace gw2 {
namespace fs = std::filesystem;
namespace {
constexpr char kFirstLine[] = "vector-evolved-scores 1";
}

// After the first line one per score: the player in hex, the board, the score.
bool ScoreFile::Read() {
  std::lock_guard lock(mutex_);
  scores_.clear();
  std::error_code ec;
  if (file_.empty() || !fs::exists(file_, ec)) return !ec;
  const bool usable = [&] {
    std::ifstream in(file_);
    std::string text;
    if (!std::getline(in, text) || text != kFirstLine) return false;
    while (std::getline(in, text)) {
      std::istringstream line(text);
      Key key;
      int64_t score = 0;
      if (!(line >> std::hex >> key.first >> std::dec >> key.second >> score) || line.peek() != EOF) return false;
      if (key.second >= kBoards || score <= 0) return false;
      scores_[key] = score;
    }
    return in.eof();
  }();
  if (usable) return true;
  scores_.clear();
  fs::path aside = file_;
  fs::rename(file_, aside += ".damaged", ec);
  return false;
}

bool ScoreFile::Offer(uint64_t player, uint32_t board, int64_t score) {
  if (board >= kBoards || score <= 0) return false;
  std::lock_guard lock(mutex_);
  int64_t& best = scores_[{player, board}];
  const bool better = score > best;
  if (better) best = score, Write();
  return better;
}

int64_t ScoreFile::Best(uint64_t player, uint32_t board) const {
  std::lock_guard lock(mutex_);
  const auto found = scores_.find({player, board});
  return found != scores_.end() ? found->second : 0;
}

std::map<uint32_t, int64_t> ScoreFile::AllOf(uint64_t player) const {
  std::lock_guard lock(mutex_);
  std::map<uint32_t, int64_t> all;
  for (auto it = scores_.lower_bound({player, 0}); it != scores_.end() && it->first.first == player; ++it) all[it->first.second] = it->second;
  return all;
}

// Into a second file that then takes the place of the first, so a crash does not leave half of one.
void ScoreFile::Write() const {
  if (file_.empty()) return;
  std::error_code ec;
  fs::create_directories(file_.parent_path(), ec);
  fs::path next = file_;
  next += ".new";
  std::ofstream out(next, std::ios::trunc);
  out << kFirstLine << '\n';
  for (const auto& [key, score] : scores_) out << std::format("{:016X} {} {}\n", key.first, key.second, score);
  out.close();
  if (out) fs::rename(next, file_, ec);
}

namespace live {
bool Question::Names(uint64_t player) const { return std::ranges::find(players, player) != players.end(); }

Page BoardsHere::Ask(uint32_t board, const Question& question) const {
  Page page{.board = board};
  const bool named = question.kind != Question::Kind::kFromPlace;
  if (named && !question.Names(me_.id)) return page;
  const int64_t score = scores_.Best(me_.id, board);
  page.players = score ? 1 : 0;
  // The game looks for the line of the player on its own screens, so somebody it asks for by name always gets one.
  const bool listed = named || question.place <= 1, by_name = question.kind == Question::Kind::kThesePlayers;
  if (listed && question.most && (score || by_name)) page.lines.push_back({me_, score, page.players});
  return page;
}
}  // namespace live
}  // namespace gw2
