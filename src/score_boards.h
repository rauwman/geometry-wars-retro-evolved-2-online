#pragma once
// The best scores on this PC, and what the game wants to know about a leaderboard.
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace gw2 {
constexpr uint32_t kBoards = 64;  // the numbers a leaderboard can have

class ScoreFile {
 public:
  ScoreFile() = default;  // only in memory
  explicit ScoreFile(std::filesystem::path file) : file_(std::move(file)) {}

  // False when the file is there but not usable; it is then kept as <file>.damaged.
  bool Read();
  // Whether the score is a new best. It is then in the file, too.
  bool Offer(uint64_t player, uint32_t board, int64_t score);
  int64_t Best(uint64_t player, uint32_t board) const;  // 0: none
  std::map<uint32_t, int64_t> AllOf(uint64_t player) const;

 private:
  using Key = std::pair<uint64_t, uint32_t>;  // player, board
  void Write() const;

  std::filesystem::path file_;
  mutable std::mutex mutex_;
  std::map<Key, int64_t> scores_;
};

namespace live {
constexpr uint32_t kMostLines = 100;  // in one answer

struct Player {
  uint64_t id = 0;
  std::string name;
};

struct Line {
  Player player;
  int64_t score = 0;
  uint32_t place = 0;  // from 1; 0 without a score
};

struct Page {
  uint32_t board = 0;
  uint32_t players = 0;  // on the whole board
  std::vector<Line> lines;
};

struct Question {
  enum class Kind { kFromPlace, kAroundPlayer, kThesePlayers };
  Kind kind = Kind::kFromPlace;
  uint32_t place = 1;
  std::vector<uint64_t> players;
  uint32_t most = kMostLines;

  bool Names(uint64_t player) const;
};

// Who answers the game: this PC, or the server.
class Boards {
 public:
  virtual ~Boards() = default;
  virtual Page Ask(uint32_t board, const Question& question) const = 0;
  virtual std::vector<Player> Friends() const { return {}; }
};

// A board with one player, the one at this PC.
class BoardsHere final : public Boards {
 public:
  BoardsHere(const ScoreFile& scores, const Player& me) : scores_(scores), me_(me) {}
  Page Ask(uint32_t board, const Question& question) const override;

 private:
  const ScoreFile& scores_;
  const Player& me_;
};
}  // namespace live
}  // namespace gw2
