#include "updater.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <set>
#include <sstream>
#include <system_error>
#include <utility>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>

#include "miniz/miniz.h"
#include "online_client.h"
#include "sha256.h"

namespace gw2 {
namespace {
namespace fs = std::filesystem;

constexpr uint64_t kMostBytes = 512u << 20;
#if defined(_WIN32)
constexpr bool kLinux = false;
constexpr const char* kProgram = "vector_evolved.exe";
#else
constexpr bool kLinux = true;
constexpr const char* kProgram = "vector_evolved";
#endif

class JsonWalker {
 public:
  explicit JsonWalker(std::string_view text) : text_(text) {}
  bool Run(std::map<std::string, std::string>& out) {
    if (!Value("", out, 0)) return false;
    Space();
    return at_ == text_.size();
  }

 private:
  void Space() {
    while (at_ < text_.size() && std::string_view(" \t\r\n").find(text_[at_]) != std::string_view::npos) ++at_;
  }
  bool Take(char c) {
    Space();
    if (at_ >= text_.size() || text_[at_] != c) return false;
    ++at_;
    return true;
  }
  bool Text(std::string& out) {
    if (!Take('"')) return false;
    while (at_ < text_.size()) {
      const char c = text_[at_++];
      if (c == '"') return true;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (at_ >= text_.size()) return false;
      const char escaped = text_[at_++];
      if (escaped == 'u') {  // names and addresses here are plain ASCII, so anything else only needs a stand-in
        unsigned code = 0;
        if (at_ + 4 > text_.size() || std::from_chars(&text_[at_], &text_[at_] + 4, code, 16).ptr != &text_[at_] + 4) return false;
        at_ += 4, out += code < 0x80 ? char(code) : '?';
      } else {
        out += escaped == 'n' ? '\n' : escaped == 't' ? '\t' : escaped == 'r' ? '\r' : escaped;
      }
    }
    return false;
  }
  bool Value(const std::string& path, std::map<std::string, std::string>& out, int depth) {
    if (depth > 32) return false;
    const auto below = [&](const std::string& name) { return path.empty() ? name : path + '.' + name; };
    Space();
    if (at_ >= text_.size()) return false;
    if (text_[at_] == '"') return Text(out[path]);
    if (Take('{')) {
      if (Take('}')) return true;
      do {
        std::string name;
        if (!Text(name) || !Take(':') || !Value(below(name), out, depth + 1)) return false;
      } while (Take(','));
      return Take('}');
    }
    if (Take('[')) {
      if (Take(']')) return true;
      size_t index = 0;
      do {
        if (!Value(below(std::to_string(index++)), out, depth + 1)) return false;
      } while (Take(','));
      return Take(']');
    }
    const size_t from = at_;
    while (at_ < text_.size() && std::string_view(",]} \t\r\n").find(text_[at_]) == std::string_view::npos) ++at_;
    out[path] = text_.substr(from, at_ - from);
    return at_ > from;
  }

  std::string_view text_;
  size_t at_ = 0;
};

// The name of a file in a package as a path below the program's folder. Empty when it leads anywhere else, or to what
// belongs to the player.
fs::path PackagePath(std::string_view name) {
  if (name.empty() || name.front() == '/' || name.find_first_of("\\:") != name.npos) return {};
  fs::path path;
  bool first = true;
  std::istringstream parts{std::string(name)};
  for (std::string part; std::getline(parts, part, '/'); first = false) {
    if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') return {};
    if (first) {
      std::string lower = part;
      std::ranges::transform(lower, lower.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
      static const std::set<std::string> kPlayers = {"user_data", "game", "logs", "cache", "vector_evolved.toml", "update-old", "update-new"};
      if (kPlayers.contains(lower)) return {};
    }
    path /= part;
  }
  return path;
}

}  // namespace

std::map<std::string, std::string> ReadJson(std::string_view text) {
  std::map<std::string, std::string> out;
  if (!JsonWalker(text).Run(out)) out.clear();
  return out;
}

bool IsNewerVersion(std::string_view offered, std::string_view current) {
  // The three numbers, then 1 for a finished version and 0 for one with an addition such as "-dev".
  const auto read = [](std::string_view text) {
    std::vector<int> out;
    if (text.starts_with('v')) text.remove_prefix(1);
    while (out.size() < 3) {
      int number = 0;
      const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
      if (error != std::errc() || number < 0) return std::vector<int>();
      out.push_back(number);
      text.remove_prefix(size_t(end - text.data()));
      if (out.size() < 3 && !text.starts_with('.')) return std::vector<int>();
      if (out.size() < 3) text.remove_prefix(1);
    }
    out.push_back(text.empty());
    return out;
  };
  const auto a = read(offered), b = read(current);
  return !a.empty() && !b.empty() && a > b;
}

Release FindPackage(std::string_view answer, bool linux_package) {
  const auto json = ReadJson(answer);
  const auto value = [&](const std::string& path) {
    const auto found = json.find(path);
    return found == json.end() ? std::string() : found->second;
  };
  Release release;
  release.version = value("tag_name");
  if (release.version.starts_with('v')) release.version.erase(0, 1);
  if (release.version.empty() || value("draft") == "true" || value("prerelease") == "true") return release;
  const std::string wanted = "VectorEvolved-v" + release.version + (linux_package ? "-x86_64.AppImage" : "-windows-x64.zip");
  for (int i = 0; i < 200; ++i) {
    const std::string asset = "assets." + std::to_string(i) + '.';
    if (!json.contains(asset + "name")) break;
    const std::string hash = value(asset + "digest");
    if (value(asset + "name") != wanted || !hash.starts_with("sha256:") || hash.size() != 7 + 64) continue;
    release.url = value(asset + "browser_download_url"), release.sha256 = hash.substr(7);
    release.size = std::strtoull(value(asset + "size").c_str(), nullptr, 10);
  }
  return release;
}

std::string InstallZip(const std::string& zip, const fs::path& folder, const std::string& program) {
  std::error_code ec;
  const fs::path fresh = folder / "update-new", old = folder / "update-old";
  fs::remove_all(fresh, ec);
  fs::remove_all(old, ec);
  if (fs::exists(old, ec)) return "Files of the last update are still in use. Restart the computer and try again.";

  // Everything is unpacked before a single file is replaced.
  mz_zip_archive archive{};
  if (!mz_zip_reader_init_mem(&archive, zip.data(), zip.size(), 0)) return "The package is damaged.";
  const std::unique_ptr<mz_zip_archive, void (*)(mz_zip_archive*)> close(&archive, [](mz_zip_archive* a) { mz_zip_reader_end(a); });
  std::vector<fs::path> files;
  std::string problem;
  for (mz_uint i = 0; problem.empty() && i < mz_zip_reader_get_num_files(&archive); ++i) {
    if (mz_zip_reader_is_file_a_directory(&archive, i)) continue;
    mz_zip_archive_file_stat stat;
    if (!mz_zip_reader_file_stat(&archive, i, &stat)) problem = "The package is damaged.";
    else if (const fs::path file = PackagePath(stat.m_filename); file.empty() || stat.m_uncomp_size > kMostBytes) {
      problem = "The update package contains an unexpected file.";
    } else {
      size_t size = 0;
      const std::unique_ptr<void, void (*)(void*)> bytes(mz_zip_reader_extract_to_heap(&archive, i, &size, 0), mz_free);
      if (!bytes && stat.m_uncomp_size) {
        problem = "The package is damaged.";
        break;
      }
      fs::create_directories((fresh / file).parent_path(), ec);
      std::ofstream out(fresh / file, std::ios::binary);
      out.write(static_cast<const char*>(bytes.get()), std::streamsize(size));
      out.close();
      if (!out) problem = "The new files could not be written.";
      files.push_back(file);
    }
  }
  if (problem.empty() && std::ranges::find(files, fs::path(program)) == files.end()) problem = "The update package is incomplete.";

  size_t done = 0;
  std::vector<bool> moved;
  for (; problem.empty() && done < files.size(); ++done) {
    const fs::path target = folder / files[done], aside = old / files[done];
    fs::create_directories(target.parent_path(), ec);
    fs::create_directories(aside.parent_path(), ec);
    const bool replaces = fs::exists(target, ec);
    if (replaces) fs::rename(target, aside, ec);
    if (!ec) {
      fs::rename(fresh / files[done], target, ec);
      if (ec && replaces) {
        std::error_code back;
        fs::rename(aside, target, back);
      }
    }
    if (ec) {
      problem = "A file could not be replaced: " + ec.message();
      break;
    }
    moved.push_back(replaces);
  }
  if (!problem.empty()) {
    while (done-- > 0 && done < moved.size()) {
      fs::remove(folder / files[done], ec);
      if (ec) fs::rename(folder / files[done], fresh / files[done], ec);
      if (moved[done]) fs::rename(old / files[done], folder / files[done], ec);
    }
    fs::remove_all(old, ec);
  }
  fs::remove_all(fresh, ec);
  return problem;
}

void RemoveOldFiles(const fs::path& folder) {
  std::error_code ec;
  fs::remove_all(folder / "update-old", ec);  // what the last program still holds goes at the next start
  fs::remove_all(folder / "update-new", ec);
}

Updater::Updater(std::string releases, std::string current) : releases_(std::move(releases)), current_(std::move(current)) {
  if (!kLinux) RemoveOldFiles(rex::platform::GetExecutableFolder());
}

Updater::~Updater() {
  stop_ = true;
  if (thread_.joinable()) thread_.join();
}

fs::path Updater::AppImage() {
#if defined(_WIN32)
  return {};
#else
  const char* file = std::getenv("APPIMAGE");
  return file && rex::platform::IsPackagedApp() ? fs::path(file) : fs::path();
#endif
}

Updater::State Updater::Get() const {
  std::lock_guard lock(mutex_);
  return state_;
}

void Updater::Set(State state) {
  std::lock_guard lock(mutex_);
  state_ = std::move(state);
}

void Updater::Start(std::function<void()> work) {
  if (thread_.joinable()) thread_.join();
  thread_ = std::thread(std::move(work));
}

// Packages come over HTTPS only. A test server on this computer is the one exception, and only when it was named.
bool Updater::Allowed(const std::string& url) const {
  constexpr std::string_view kLocal = "http://127.0.0.1:";
  return url.starts_with("https://") || (url.starts_with(kLocal) && releases_.starts_with(kLocal));
}

void Updater::Look() {
  const char* launcher = std::getenv("RECOMPLAUNCHER");  // it updates its games itself
  if (releases_.empty() || !Allowed(releases_) || (launcher && std::string_view(launcher) == "1") || (kLinux && AppImage().empty())) return;
  if (const Stage stage = Get().stage; stage == Stage::kLooking || stage == Stage::kLoading || stage == Stage::kInstalled) return;
  Set({Stage::kLooking, {}, {}, 0});
  Start([this] {
    online::HttpRequest request{.method = "GET", .url = releases_, .accept = "application/vnd.github+json"};
    const auto answer = online::MakeSystemTransport()->Send(request);
    if (answer.status != 200) {
      REXLOG_WARN("Updater: no answer about the newest version ({} {})", answer.status, answer.error);
      return Set({Stage::kFailed, {}, "Could not look for a new version.", 0});
    }
    release_ = FindPackage(answer.body, kLinux);
    const bool found = !release_.url.empty() && Allowed(release_.url) && IsNewerVersion(release_.version, current_);
    REXLOG_INFO("Updater: newest version {}, this is {}", release_.version, current_);
    Set({found ? Stage::kFound : Stage::kNewest, release_.version, {}, 0});
  });
}

void Updater::Install() {
  if (Get().stage != Stage::kFound) return;
  Set({Stage::kLoading, release_.version, {}, 0});
  Start([this] {
    const auto fail = [&](const std::string& problem) {
      REXLOG_ERROR("Updater: {}", problem);
      Set({Stage::kFailed, release_.version, problem, 0});
    };
    std::string bytes;
    bool too_large = false;
    online::HttpRequest request{.method = "GET", .url = release_.url, .accept = "application/octet-stream", .timeout_ms = 20000};
    request.receive = [&](const char* data, size_t size) {
      too_large = bytes.size() + size > kMostBytes;
      if (stop_ || too_large) return false;
      bytes.append(data, size);
      if (release_.size) Set({Stage::kLoading, release_.version, {}, std::min(1.0f, float(bytes.size()) / float(release_.size))});
      return true;
    };
    const auto answer = online::MakeSystemTransport()->Send(request);
    if (stop_) return;
    if (answer.status != 200) return fail("The new version could not be loaded: " + (answer.error.empty() ? std::to_string(answer.status) : answer.error));
    if (HexText(Sha256({bytes.data(), bytes.size()})) != release_.sha256) return fail("The download is incomplete. Try again.");

    if (const fs::path image = AppImage(); !image.empty()) {
      fs::path fresh = image;
      fresh += ".new";
      std::error_code ec;
      std::ofstream out(fresh, std::ios::binary);
      out.write(bytes.data(), std::streamsize(bytes.size()));
      out.close();
      if (!out) return fail("The new file could not be written.");
      fs::permissions(fresh, fs::status(image, ec).permissions() | fs::perms::owner_exec, ec);
      if (!ec) fs::rename(fresh, image, ec);
      if (ec) return fail("The new file could not be put in place: " + ec.message());
    } else if (const std::string problem = InstallZip(bytes, rex::platform::GetExecutableFolder(), kProgram); !problem.empty()) {
      return fail(problem);
    }
    REXLOG_INFO("Updater: version {} is in place", release_.version);
    Set({Stage::kInstalled, release_.version, {}, 1});
  });
}

}  // namespace gw2
