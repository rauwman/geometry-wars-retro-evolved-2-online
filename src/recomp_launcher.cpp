#include "recomp_launcher.h"

#include <cstdlib>
#include <string>

namespace gw2 {
namespace {

std::string Environment(const char* name) {
#if defined(_WIN32)
  char* value = nullptr;
  size_t size = 0;
  if (_dupenv_s(&value, &size, name) != 0 || !value) {
    return {};
  }
  std::string result(value);
  std::free(value);
  return result;
#else
  const char* value = std::getenv(name);
  return value ? std::string(value) : std::string();
#endif
}

}  // namespace

bool IsRecompLauncherFlag(std::string_view value) {
  return value == "1";
}

std::filesystem::path RecompLauncherDataPath(std::string_view value) {
  if (value.empty()) {
    return {};
  }
  const std::filesystem::path path{std::string(value)};
  return path.is_absolute() ? path : std::filesystem::path{};
}

bool RunsUnderRecompLauncher() {
  return IsRecompLauncherFlag(Environment("RECOMPLAUNCHER"));
}

std::filesystem::path RecompLauncherDataFolder() {
  return RecompLauncherDataPath(Environment("RECOMPLAUNCHER_DATA"));
}

}  // namespace gw2
