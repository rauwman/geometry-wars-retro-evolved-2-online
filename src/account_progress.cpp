#include "account_progress.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <system_error>

namespace gw2 {
namespace {

constexpr uint32_t kFull = 400;
constexpr uint32_t kMaxAchievementId = 1000;
constexpr uint64_t kFileTimePerSecond = 10'000'000;
constexpr uint64_t kFileTimeEpoch = 116'444'736'000'000'000;  // 1970 as a file time

template <typename T>
bool ParseWhole(std::string_view text, T& out) {
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
  return error == std::errc() && end == text.data() + text.size() && !text.empty();
}

// Calls `each` with every comma-separated part; stops at the first false.
template <typename Each>
bool ForEachPart(std::string_view text, Each each) {
  while (true) {
    const size_t comma = text.find(',');
    if (!each(text.substr(0, comma))) return false;
    if (comma == std::string_view::npos) return true;
    text.remove_prefix(comma + 1);
  }
}

// Written beside the file and then moved over it, so a crash leaves the old one.
bool WriteWhole(const std::filesystem::path& file, const std::string& text) {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  if (ec) return false;
  std::filesystem::path temporary = file;
  temporary += ".tmp";
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out) {
      std::filesystem::remove(temporary, ec);
      return false;
    }
  }
  std::filesystem::rename(temporary, file, ec);
  if (!ec) return true;
  std::filesystem::remove(temporary, ec);
  return false;
}

}  // namespace

bool MergeProgress(AccountProgress& into, const AccountProgress& from) {
  const AccountProgress before = into;
  into.modes |= from.modes;
  into.million |= from.million;
  for (size_t i = 0; i < into.progress.size(); ++i) into.progress[i] = std::max(into.progress[i], from.progress[i]);
  for (const auto& [id, at] : from.achievements) {
    const auto [it, added] = into.achievements.try_emplace(id, at);
    if (!added) it->second = std::min(it->second, at);
  }
  return !(into == before);
}

std::string ProgressToJson(const AccountProgress& progress) {
  std::string json = "{\"modes\":" + std::to_string(progress.modes) +
                     ",\"million\":" + std::to_string(progress.million) + ",\"progress\":\"";
  for (size_t i = 0; i < progress.progress.size(); ++i) {
    if (i) json += ',';
    json += std::to_string(std::min(progress.progress[i], kFull));
  }
  json += "\",\"achievements\":\"";
  bool first = true;
  for (const auto& [id, at] : progress.achievements) {
    if (!first) json += ',';
    first = false;
    json += std::to_string(id) + ":" + std::to_string(at);
  }
  return json + "\"}";
}

std::optional<AccountProgress> ProgressFromJson(std::string_view json) {
  const auto fields = online::ParseFlatJson(json);
  const auto modes = fields.find("modes");
  const auto million = fields.find("million");
  const auto list = fields.find("progress");
  const auto achievements = fields.find("achievements");
  if (modes == fields.end() || million == fields.end() || list == fields.end() || achievements == fields.end()) return {};

  AccountProgress out;
  constexpr uint32_t kModeLimit = 1u << AccountProgress::kModes;
  if (!ParseWhole(modes->second, out.modes) || out.modes >= kModeLimit) return {};
  if (!ParseWhole(million->second, out.million) || out.million >= kModeLimit) return {};
  size_t count = 0;
  const bool numbers = ForEachPart(list->second, [&](std::string_view part) {
    return count < out.progress.size() && ParseWhole(part, out.progress[count]) && out.progress[count++] <= kFull;
  });
  if (!numbers || count != out.progress.size()) return {};
  if (achievements->second.empty()) return out;
  const bool unlocks = ForEachPart(achievements->second, [&](std::string_view part) {
    const size_t colon = part.find(':');
    uint32_t id = 0;
    uint64_t at = 0;
    if (colon == std::string_view::npos || !ParseWhole(part.substr(0, colon), id) ||
        !ParseWhole(part.substr(colon + 1), at) || id == 0 || id > kMaxAchievementId || at == 0 ||
        at > 99'999'999'999) {
      return false;
    }
    out.achievements[id] = at;
    return true;
  });
  if (!unlocks) return {};
  return out;
}

std::string AchievementsToToml(const std::map<uint32_t, uint64_t>& achievements) {
  std::string text = "# Achievement unlock state - managed by ReXGlue runtime\n\n";
  for (const auto& [id, at] : achievements) {
    text += "[unlocked." + std::to_string(id) + "]\nfiletime = " +
            std::to_string(at * kFileTimePerSecond + kFileTimeEpoch) + "\n\n";
  }
  return text;
}

bool WriteAchievements(const std::filesystem::path& file, const std::map<uint32_t, uint64_t>& achievements) {
  return WriteWhole(file, AchievementsToToml(achievements));
}

uint64_t UnixFromFileTime(uint64_t filetime) {
  return filetime > kFileTimeEpoch ? (filetime - kFileTimeEpoch) / kFileTimePerSecond : 0;
}

std::filesystem::path PrepareAccountAchievements(const std::filesystem::path& file, const std::filesystem::path& shared,
                                                 bool first_account) {
  std::error_code ec;
  if (std::filesystem::exists(file, ec)) return file;
  if (ec) return {};
  std::string text = AchievementsToToml({});
  if (first_account && std::filesystem::exists(shared, ec)) {
    std::ifstream in(shared, std::ios::binary);
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (in.bad() || text.empty()) return {};  // tried again at the next start
  }
  return WriteWhole(file, text) ? file : std::filesystem::path();
}

std::optional<AccountProgress> ReadProgressFile(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return {};
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return ProgressFromJson(text);
}

bool WriteProgressFile(const std::filesystem::path& file, const AccountProgress& progress) {
  return WriteWhole(file, ProgressToJson(progress));
}

namespace online {

ProgressResult SyncProgress(HttpTransport& transport, const std::string& base_url, const std::string& token,
                            const AccountProgress& progress) {
  HttpRequest request;
  request.method = "POST";
  request.url = base_url + "/v1/progress";
  request.bearer = token;
  request.body = ProgressToJson(progress);
  const HttpResponse response = transport.Send(request);

  ProgressResult result;
  if (response.status == 200) {
    if (auto merged = ProgressFromJson(response.body)) {
      result.error = AccountError::kNone;
      result.progress = std::move(*merged);
      return result;
    }
    result.error = AccountError::kRefused;
    result.message = "the answer was not an account's progress";
    return result;
  }
  if (response.status == 0) result.error = AccountError::kUnreachable;
  else if (response.status == 401) result.error = AccountError::kBadToken;
  else if (response.status == 429) result.error = AccountError::kRateLimited;
  else if (response.status >= 500) result.error = AccountError::kServer;
  else result.error = AccountError::kRefused;  // 404: a server without this call
  result.message = response.status == 0 ? (response.error.empty() ? "no connection" : response.error)
                                        : "server answered " + std::to_string(response.status);
  return result;
}

}  // namespace online
}  // namespace gw2
