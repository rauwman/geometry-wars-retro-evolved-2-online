#include "save_restore.h"

#include <algorithm>
#include <fstream>
#include <string>
#include <system_error>

#include "local_stats.h"

namespace gw2 {
namespace {

constexpr uint32_t kViews = 6;
// Leaderboard view (0 Deadline, 1 Evolved, 2 Sequence, 3 Waves, 4 Pacifism, 5 King) -> mode of the profile.
constexpr uint32_t kModeOfView[kViews] = {1, 0, 5, 3, 2, 4};
// Deadline, King, Evolved, Pacifism, Waves, Sequence.
constexpr uint32_t kUnlockChain[kViews] = {1, 4, 0, 2, 3, 5};
constexpr uint32_t kMaskWord = 4;
constexpr uint32_t kProgressWord = 5;
constexpr uint32_t kMillionWord = 11;
constexpr uint32_t kFullProgress = 400;
constexpr int64_t kMillion = 1'000'000;

uint32_t Word(const GameProfile& p, uint32_t index) {
  const uint8_t* b = p.data() + index * 4;
  return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | uint32_t(b[3]);
}

void SetWord(GameProfile& p, uint32_t index, uint32_t value) {
  uint8_t* b = p.data() + index * 4;
  b[0] = uint8_t(value >> 24);
  b[1] = uint8_t(value >> 16);
  b[2] = uint8_t(value >> 8);
  b[3] = uint8_t(value);
}

// Copies `file` to <backup_dir>/<name>.bak, or .bak2, .bak3, ... so an earlier backup is never overwritten.
// A file that does not exist needs no backup.
bool BackUp(const std::filesystem::path& file, const std::filesystem::path& backup_dir, const std::string& name) {
  namespace fs = std::filesystem;
  std::error_code ec;
  if (!fs::exists(file, ec)) return !ec;
  fs::create_directories(backup_dir, ec);
  if (ec) return false;
  for (int n = 1; n < 1000; ++n) {
    const fs::path target = backup_dir / (name + ".bak" + (n == 1 ? std::string() : std::to_string(n)));
    if (fs::exists(target, ec)) continue;
    return fs::copy_file(file, target, ec) && !ec;
  }
  return false;
}

bool Replace(const std::filesystem::path& temporary, const std::filesystem::path& target) {
  std::error_code ec;
  std::filesystem::rename(temporary, target, ec);
  if (!ec) return true;
  std::filesystem::remove(temporary, ec);
  return false;
}

bool WriteGameProfile(const std::filesystem::path& file, const GameProfile& profile) {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  if (ec) return false;
  std::filesystem::path temporary = file;
  temporary += ".tmp";
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(profile.data()), static_cast<std::streamsize>(profile.size()));
    out.close();
    if (!out) {
      std::filesystem::remove(temporary, ec);
      return false;
    }
  }
  return Replace(temporary, file);
}

}  // namespace

GameProfile DefaultGameProfile() {
  GameProfile p{};
  SetWord(p, 0, 2);
  SetWord(p, 1, 0x3F800000);  // 1.0
  SetWord(p, 2, 0x3F800000);  // 1.0
  SetWord(p, kMaskWord, 1u << kUnlockChain[0]);
  return p;
}

void UnlockFromScores(GameProfile& profile, const std::map<uint32_t, int64_t>& scores) {
  uint32_t scored = 0;
  uint32_t above_million = 0;
  for (const auto& [view, score] : scores) {
    if (view >= kViews || score <= 0) continue;
    const uint32_t bit = 1u << kModeOfView[view];
    scored |= bit;
    if (score > kMillion) above_million |= bit;
  }

  // A mode with a score means every mode before it in the chain was open.
  uint32_t mask = Word(profile, kMaskWord) | (1u << kUnlockChain[0]);
  bool reached = false;
  for (uint32_t i = kViews; i-- > 0;) {
    const uint32_t bit = 1u << kUnlockChain[i];
    reached = reached || (scored & bit) != 0;
    if (reached) mask |= bit;
  }
  SetWord(profile, kMaskWord, mask);

  // A mode whose successor is open has full progress.
  for (uint32_t i = 0; i + 1 < kViews; ++i) {
    if (mask & (1u << kUnlockChain[i + 1])) {
      const uint32_t word = kProgressWord + kUnlockChain[i];
      if (Word(profile, word) < kFullProgress) SetWord(profile, word, kFullProgress);
    }
  }
  SetWord(profile, kMillionWord, Word(profile, kMillionWord) | above_million);
}

AccountProgress ProgressOf(const GameProfile& profile) {
  constexpr uint32_t kAllModes = (1u << kViews) - 1;
  AccountProgress out;
  out.modes = Word(profile, kMaskWord) & kAllModes;
  out.million = Word(profile, kMillionWord) & kAllModes;
  for (uint32_t i = 0; i < kViews; ++i) out.progress[i] = std::min(Word(profile, kProgressWord + i), kFullProgress);
  return out;
}

bool AddProgress(GameProfile& profile, const AccountProgress& progress) {
  const GameProfile before = profile;
  SetWord(profile, kMaskWord, Word(profile, kMaskWord) | progress.modes);
  SetWord(profile, kMillionWord, Word(profile, kMillionWord) | progress.million);
  for (uint32_t i = 0; i < kViews; ++i) {
    SetWord(profile, kProgressWord + i, std::max(Word(profile, kProgressWord + i), progress.progress[i]));
  }
  return profile != before;
}

std::optional<GameProfile> ReadGameProfile(const std::filesystem::path& file) {
  GameProfile profile{};
  std::ifstream in(file, std::ios::binary);
  in.read(reinterpret_cast<char*>(profile.data()), static_cast<std::streamsize>(profile.size()));
  if (!in || in.peek() != std::ifstream::traits_type::eof()) return {};
  return profile;
}

bool AddProgressToFile(const std::filesystem::path& file, const AccountProgress& progress) {
  std::error_code ec;
  const bool exists = std::filesystem::exists(file, ec);
  if (ec) return false;
  std::optional<GameProfile> profile = exists ? ReadGameProfile(file) : DefaultGameProfile();
  if (!profile) return false;
  return !AddProgress(*profile, progress) || WriteGameProfile(file, *profile);
}

bool RestoreSave(const RestoreTargets& targets, uint64_t xuid, const std::map<uint32_t, int64_t>& scores,
                 const AccountProgress& progress) {
  namespace fs = std::filesystem;
  std::error_code ec;

  // Read the profile first: one that cannot be understood stops the restore before anything changes.
  GameProfile profile = DefaultGameProfile();
  if (fs::exists(targets.profile_file, ec)) {
    const auto read = ReadGameProfile(targets.profile_file);
    if (!read) return false;
    profile = *read;
  } else if (ec) {
    return false;
  }
  UnlockFromScores(profile, scores);
  AddProgress(profile, progress);

  if (!BackUp(targets.stats_file, targets.backup_dir, "stats.toml")) return false;
  if (!BackUp(targets.profile_file, targets.backup_dir, "profile")) return false;

  if (scores.empty()) return WriteGameProfile(targets.profile_file, profile);

  fs::path stats_new = targets.stats_file;
  stats_new += ".restore";
  fs::remove(stats_new, ec);
  {
    LocalStats stats(stats_new);
    for (const auto& [view, score] : scores) {
      if (stats.Record(xuid, view, score) == RecordResult::kNotSaved) return false;
    }
  }
  if (!fs::exists(stats_new, ec)) return false;  // no usable score at all

  // The profile only gains, so it can go first: when the scores fail after it, nothing is lost.
  if (!WriteGameProfile(targets.profile_file, profile)) {
    fs::remove(stats_new, ec);
    return false;
  }
  return Replace(stats_new, targets.stats_file);
}

}  // namespace gw2
