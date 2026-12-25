#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace gw2 {

// Every value of a JSON text by its path, such as "assets.0.name". Empty when the text is damaged.
std::map<std::string, std::string> ReadJson(std::string_view text);

// True when `offered` ("1.8.1" or "v1.8.1") is newer. "1.8.0-dev" is older than "1.8.0".
bool IsNewerVersion(std::string_view offered, std::string_view current);

struct Release {
  std::string version, url, sha256;
  uint64_t size = 0;
};
// The package for this system in GitHub's answer about the newest release. Empty url: there is none.
Release FindPackage(std::string_view answer, bool linux_package);

// Puts the files of a ZIP in place of the ones in `folder`, also while they are in use: Windows lets a running program be
// renamed. The old files wait in <folder>/update-old for RemoveOldFiles. Returns what went wrong; then nothing changed.
std::string InstallZip(const std::string& zip, const std::filesystem::path& folder, const std::string& program);
void RemoveOldFiles(const std::filesystem::path& folder);

// Looks for a newer release and installs it: the unpacked ZIP on Windows, the AppImage on Linux. Works on its own thread.
class Updater {
 public:
  enum class Stage { kOff, kLooking, kNewest, kFound, kLoading, kInstalled, kFailed };
  struct State {
    Stage stage = Stage::kOff;
    std::string version, problem;
    float progress = 0;
  };

  // `releases` is the address of GitHub's answer, `current` the version of this program.
  Updater(std::string releases, std::string current);
  ~Updater();

  void Look();
  void Install();  // after kFound
  State Get() const;
  // The AppImage this program runs from, else empty.
  static std::filesystem::path AppImage();

 private:
  void Start(std::function<void()> work);
  void Set(State state);
  bool Allowed(const std::string& url) const;

  const std::string releases_, current_;
  mutable std::mutex mutex_;
  State state_;
  Release release_;
  std::thread thread_;
  std::atomic<bool> stop_{false};
};

}  // namespace gw2
