#include "old_version.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string_view>
#include <system_error>
#include <utility>

#include "score_boards.h"

namespace gw2 {
namespace {
namespace fs = std::filesystem;

std::string_view Trim(std::string_view text) {
  const size_t first = text.find_first_not_of(" \t\r");
  return first == text.npos ? std::string_view() : text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
}

// The texts of a flat settings file: key = "value".
std::map<std::string, std::string> ReadTexts(const fs::path& file) {
  std::map<std::string, std::string> out;
  std::ifstream in(file, std::ios::binary);
  for (std::string line; std::getline(in, line);) {
    const std::string_view text = line;
    const size_t equals = text.find('=');
    if (equals == text.npos) continue;
    const std::string_view value = Trim(text.substr(equals + 1));
    if (value.size() < 2 || value.front() != '"' || value.back() != '"') continue;
    out[std::string(Trim(text.substr(0, equals)))] = value.substr(1, value.size() - 2);
  }
  return out;
}

template <typename T>
bool Parse(std::string_view text, T& value, int base = 10) {
  const auto result = std::from_chars(text.data(), text.data() + text.size(), value, base);
  return result.ec == std::errc() && result.ptr == text.data() + text.size();
}

// [users.<player id>] with lines "view_<leaderboard> = <score>". A line that is something else is left out.
bool CopyScores(const fs::path& from, const fs::path& to) {
  constexpr std::string_view kUser = "[users.", kView = "view_";
  std::error_code ec;
  if (!fs::exists(from, ec)) return !ec;
  std::ifstream in(from, std::ios::binary);
  if (!in) return false;
  ScoreFile scores(to);
  uint64_t player = 0;
  size_t expected = 0;
  for (std::string line; std::getline(in, line);) {
    const std::string_view text = Trim(line);
    if (text.starts_with(kUser) && text.ends_with(']')) {
      if (!Parse(text.substr(kUser.size(), text.size() - kUser.size() - 1), player, 16)) player = 0;
      continue;
    }
    const size_t equals = text.find('=');
    if (!player || !text.starts_with(kView) || equals == text.npos) continue;
    uint32_t view = 0;
    int64_t score = 0;
    if (!Parse(Trim(text.substr(kView.size(), equals - kView.size())), view) ||
        !Parse(Trim(text.substr(equals + 1)), score)) {
      continue;
    }
    if (scores.Offer(player, view, score)) ++expected;
  }
  if (in.bad()) return false;
  ScoreFile written(to);
  return !expected || (written.Read() && fs::exists(to, ec));
}

bool CopyIfThere(const fs::path& from, const fs::path& to) {
  std::error_code ec;
  if (!fs::exists(from, ec)) return !ec;
  fs::copy(from, to, fs::copy_options::recursive, ec);
  return !ec;
}

}  // namespace

SignedInAccount ReadSignedInAccount(const fs::path& user) {
  auto settings = ReadTexts(user / "launcher/settings.toml");
  SignedInAccount account{{}, settings["gw2_online_name"], settings["gw2_online_url"]};
  std::ifstream(user / "launcher/online_account.key") >> account.key;
  if (account.key.empty()) account.key = settings["gw2_online_token"];  // before 1.5 the key was in the settings
  return account;
}

bool WriteSignedInAccount(const fs::path& user, const std::string& key, const std::string& name) {
  const fs::path folder = user / "launcher", settings = folder / "settings.toml", key_file = folder / "online_account.key";
  std::error_code ec;
  fs::create_directories(folder, ec);
  if (ec) return false;
  // Through a file beside it, so a failed write leaves the old one.
  const auto replace = [&](const fs::path& file, const std::string& text) {
    fs::path part = file;
    part += ".new";
    std::ofstream(part, std::ios::binary | std::ios::trunc).flush();
    fs::permissions(part, fs::perms::owner_read | fs::perms::owner_write, ec);  // before the key is in it
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out) return false;
    fs::rename(part, file, ec);
    return !ec;
  };
  std::string text;
  std::ifstream in(settings, std::ios::binary);
  for (std::string line; std::getline(in, line);) {
    const std::string_view setting = Trim(std::string_view(line).substr(0, line.find('=')));
    if (setting != "gw2_online_name" && setting != "gw2_online_token") text += line + '\n';
  }
  in.close();
  if (!key.empty()) text += "gw2_online_name = \"" + name + "\"\n";
  if (key.empty()) {
    fs::remove(key_file, ec);
    if (ec) return false;
  } else if (!replace(key_file, key + '\n')) {
    return false;
  }
  return replace(settings, text);
}

std::map<std::string, std::string> ReadOldSettings(const fs::path& user) {
  std::map<std::string, std::string> old, out;
  std::ifstream in(user / "launcher/settings.toml", std::ios::binary);
  for (std::string line; std::getline(in, line);) {
    const std::string_view text = line;
    const size_t equals = text.find('=');
    if (equals == text.npos) continue;
    std::string_view value = Trim(text.substr(equals + 1));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') value = value.substr(1, value.size() - 2);
    old[std::string(Trim(text.substr(0, equals)))] = value;
  }
  for (const auto& [before, now] : {std::pair{"fullscreen", "ui.fullscreen"}, {"gw2_vibration", "hid.vibration"}}) {
    if (old[before] == "true" || old[before] == "false") out[now] = old[before];
  }
  if (old["hdr_output"] == "true") out["gpu.xenos.hdr"] = "true";
  if (old["gw2_show_frame_counter"] == "true") out["game.show_frame_rate"] = "true";
  // The old name of V-Sync said the opposite, and another thing on each system.
  if (old["d3d12_allow_variable_refresh_rate_and_tearing"] == "true" || old["vulkan_allow_present_mode_immediate"] == "true") out["gpu.vsync"] = "false";
  for (const auto& [before, now] : {std::pair{"gw2_bloom", "game.glow"}, {"gw2_aspect_ratio", "game.aspect_ratio"},
                                    {"gw2_hdr_glow_blending", "game.hdr_blending"}, {"swap_post_effect", "gpu.xenos.swap_post_effect"},
                                    {"hdr_highlight_strength", "gpu.xenos.hdr_strength"}, {"hdr_highlight_saturation", "gpu.xenos.hdr_saturation"}}) {
    if (!old[before].empty()) out[now] = old[before];
  }
  // Some versions wrote the brightness with decimals.
  for (const auto& [before, now] : {std::pair{"hdr_paper_white_nits", "gpu.xenos.hdr_white"}, {"hdr_peak_nits", "gpu.xenos.hdr_peak"},
                                    {"window_width", "ui.window_width"}, {"window_height", "ui.window_height"},
                                    {"monitor", "ui.monitor"}}) {
    int value = 0;
    if (Parse(std::string_view(old[before]).substr(0, old[before].find('.')), value) && value >= 0) out[now] = std::to_string(value);
  }
  for (const char player : {'1', '2', '3', '4'}) {
    const std::string name = old[std::string("gw2_player_") + player + "_name"];
    if (!name.empty() && name.size() <= 15) out[std::string("game.player_") + player + "_name"] = name;
  }
  int number = 0;
  if (Parse(old["resolution_scale"], number) && number >= 1 && number <= 3) {
    out["gpu.resolution_scale_x"] = out["gpu.resolution_scale_y"] = std::to_string(number);
  }
  // 60 meant the rate of the display and -60 exactly 60; 0 no limit, which is 1000 now.
  if (Parse(old["gw2_frame_rate"], number) && (number == -60 || (number > 60 && number <= 360))) {
    out["game.frame_rate"] = std::to_string(std::abs(number));
  }
  if (old["gw2_frame_rate"] == "0") out["game.frame_rate"] = "1000";
  if (old["gw2_graphics_api"] == "d3d12") out["gpu.driver"] = "d3d12";
  return out;
}

std::string AccountFolder(const std::string& name) {
  const auto letter_or_digit = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
  };
  if (name.empty() || !letter_or_digit(name.front()) || name.back() == ' ') return {};
  if (!std::all_of(name.begin(), name.end(),
                   [&](char c) { return letter_or_digit(c) || c == ' ' || c == '_' || c == '.' || c == '-'; })) {
    return {};
  }
  // Windows has reserved names such as "con" and drops a dot at the end.
  return "player-" + name + (name.back() == '.' ? "!" : "");
}

bool ImportOldSaves(const fs::path& user, const SaveFiles& files) {
  const fs::path game = user / "584108FF", live = game / "live";
  std::error_code ec;
  if (fs::exists(files.accounts, ec) || ec) return !ec;
  if (!fs::exists(live, ec)) return !ec;

  // Playing without an account: progress and achievements are in the same place, only the scores have a new file.
  if (!fs::exists(files.scores, ec) && !CopyScores(live / "stats.toml", files.scores)) return false;

  // Everything goes to a folder on the side first, so a start that is cut short leaves nothing half done.
  fs::path fresh = files.accounts;
  fresh += ".new";
  fs::remove_all(fresh, ec);
  fs::create_directories(fresh, ec);
  if (ec) return false;
  if (fs::exists(live / "accounts", ec)) {
    // The first account owns what was here before it. Its achievements got their own file only in later versions.
    std::string first;
    std::getline(std::ifstream(live / "accounts/.first_account"), first);
    fs::directory_iterator it(live / "accounts", ec);
    for (const fs::directory_iterator end; !ec && it != end; it.increment(ec)) {
      if (!it->is_directory(ec)) continue;
      const fs::path from = it->path();
      const auto utf8 = from.filename().u8string();
      const std::string name(utf8.begin(), utf8.end()), folder = AccountFolder(name);
      if (folder.empty()) continue;
      const fs::path to = fresh / folder;
      fs::create_directories(to, ec);
      if (ec || !CopyScores(from / "stats.toml", to / "scores.txt") ||
          !CopyIfThere(game / "profile" / from.filename() / "63E83FFF", to / "profile") ||
          !CopyIfThere(name != first || fs::exists(from / "achievements.toml", ec) ? from / "achievements.toml" : files.achievements,
                       to / "achievements.toml") ||
          !CopyIfThere(from / "progress.json", to / "progress.json") ||
          !CopyIfThere(from / "replays", to / "replays")) {
        return false;
      }
    }
  }
  if (ec) return false;
  fs::rename(fresh, files.accounts, ec);
  return !ec;
}

}  // namespace gw2
