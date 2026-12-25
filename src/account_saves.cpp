#include "account_saves.h"

#include <array>
#include <charconv>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>

#include "saved_game.h"

namespace gw2 {
namespace {
namespace fs = std::filesystem;

// <accounts>/active: the account whose files are in place. "> name" while they are being put there.
constexpr const char* kActive = "active";
constexpr std::string_view kMoving = "> ";

std::string ReadText(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool WriteText(const fs::path& file, const std::string& text) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  out << text;
  out.close();
  return bool(out);
}

std::array<std::pair<fs::path, const char*>, 3> Parts(const SaveFiles& files) {
  return {{{files.profile, "profile"}, {files.achievements, "achievements.toml"}, {files.scores, "scores.txt"}}};
}

// Makes `to` the same as `from`, also when that means there is no such file.
bool Mirror(const fs::path& from, const fs::path& to) {
  std::error_code ec;
  if (!fs::exists(from, ec)) {
    if (ec) return false;
    fs::remove(to, ec);
    return !ec;
  }
  fs::create_directories(to.parent_path(), ec);
  fs::path temporary = to;
  temporary += ".tmp";
  fs::copy_file(from, temporary, fs::copy_options::overwrite_existing, ec);
  if (!ec) fs::rename(temporary, to, ec);
  return !ec;
}

bool AnyAccount(const fs::path& accounts) {
  std::error_code ec;
  for (fs::directory_iterator it(accounts, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code ignored;
    if (it->is_directory(ignored) && it->path().filename() != kNoAccount) return true;
  }
  return bool(ec);  // unknown: nothing is taken over
}

std::map<uint32_t, uint64_t> ReadAchievements(const fs::path& file) {
  constexpr std::string_view kSection = "[unlocked.", kTime = "filetime = ";
  std::map<uint32_t, uint64_t> out;
  std::ifstream in(file);
  uint32_t id = 0;
  for (std::string line; std::getline(in, line);) {
    if (line.starts_with(kSection)) {
      id = 0;
      std::from_chars(line.data() + kSection.size(), line.data() + line.size(), id);
    } else if (id && line.starts_with(kTime)) {
      uint64_t time = 0;
      std::from_chars(line.data() + kTime.size(), line.data() + line.size(), time);
      out[id] = std::max<uint64_t>(UnixFromFileTime(time), 1);
    }
  }
  return out;
}

}  // namespace

bool UseAccount(const SaveFiles& files, const std::string& account) {
  std::error_code ec;
  fs::create_directories(files.accounts, ec);
  if (ec) return false;
  const fs::path active_file = files.accounts / kActive;
  std::string active = ReadText(active_file);
  if (active == account) return true;
  if (active.empty()) active = kNoAccount;

  // A start that was cut short here already kept the files of the account before.
  if (!active.starts_with(kMoving)) {
    if (active == account) return WriteText(active_file, account);
    const bool take_over = active == kNoAccount && !AnyAccount(files.accounts);
    for (const auto& [file, name] : Parts(files)) {
      if (!Mirror(file, files.accounts / active / name)) return false;
      if (take_over && !Mirror(file, files.accounts / account / name)) return false;
    }
    if (!WriteText(active_file, std::string(kMoving) + account)) return false;
  }
  for (const auto& [file, name] : Parts(files)) {
    if (!Mirror(files.accounts / account / name, file)) return false;
  }
  fs::create_directories(files.accounts / account, ec);
  return !ec && WriteText(active_file, account);
}

fs::path ProgressFile(const SaveFiles& files, const std::string& account) {
  return files.accounts / account / "progress.json";
}

AccountProgress ReadProgress(const SaveFiles& files) {
  AccountProgress progress;
  if (const auto profile = ReadGameProfile(files.profile)) progress = ProgressOf(*profile);
  progress.achievements = ReadAchievements(files.achievements);
  return progress;
}

bool AddToSave(const SaveFiles& files, const AccountProgress& progress, const std::map<uint32_t, int64_t>& scores) {
  AccountProgress all = progress;
  if (!scores.empty()) {
    GameProfile shown = DefaultGameProfile();
    UnlockFromScores(shown, scores);
    MergeProgress(all, ProgressOf(shown));
  }
  if (!AddProgressToFile(files.profile, all)) return false;
  AccountProgress mine{.achievements = ReadAchievements(files.achievements)};
  return !MergeProgress(mine, {.achievements = progress.achievements}) ||
         WriteAchievements(files.achievements, mine.achievements);
}

}  // namespace gw2
