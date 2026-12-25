#include "steam_shortcut.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <system_error>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>

#include "miniz/miniz.h"
#include "updater.h"

namespace gw2::steam {
namespace {
namespace fs = std::filesystem;

constexpr std::string_view kName = "Vector Evolved";

std::string Utf8(const fs::path& path) {
  const std::u8string text = path.u8string();
  return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::string ReadAll(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

bool WriteAll(const fs::path& file, std::string_view text) {
  std::ofstream out(file, std::ios::binary);
  out.write(text.data(), std::streamsize(text.size()));
  out.close();
  return bool(out);
}

// Tests: GW2_TEST_STEAM is a folder that takes the place of Steam's; no program is started or ended then.
const char* TestFolder() { return std::getenv("GW2_TEST_STEAM"); }

#ifdef _WIN32
std::wstring RegistryText(const wchar_t* key, const wchar_t* name) {
  wchar_t text[MAX_PATH] = {};
  DWORD size = sizeof text;
  return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS ? text : L"";
}
DWORD RegistryNumber(const wchar_t* name) {
  DWORD number = 0, size = sizeof number;
  RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", name, RRF_RT_REG_DWORD, nullptr, &number, &size);
  return number;
}

// The Steam that runs, or nothing. Windows may have given an old number to another program.
HANDLE RunningSteam() {
  const DWORD id = TestFolder() ? 0 : RegistryNumber(L"pid");
  const HANDLE process = id ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id) : nullptr;
  if (!process) return nullptr;
  wchar_t name[MAX_PATH] = {};
  DWORD size = MAX_PATH;
  if (QueryFullProcessImageNameW(process, 0, name, &size) && _wcsicmp(fs::path(name).filename().c_str(), L"steam.exe") == 0 &&
      WaitForSingleObject(process, 0) == WAIT_TIMEOUT) {
    return process;
  }
  CloseHandle(process);
  return nullptr;
}
#endif

fs::path Root() {
  if (const char* folder = TestFolder()) return folder;
#ifdef _WIN32
  return RegistryText(L"Software\\Valve\\Steam", L"SteamPath");
#else
  const char* home = std::getenv("HOME");
  return home ? fs::path(home) / ".local/share/Steam" : fs::path();
#endif
}

// The config folder of the player who is signed in, or who was the last one.
fs::path Config() {
  const fs::path users = Root() / "userdata";
  std::error_code ec;
#ifdef _WIN32
  if (const DWORD user = TestFolder() ? 0 : RegistryNumber(L"ActiveUser")) {
    if (const fs::path config = users / std::to_string(user) / "config"; fs::is_directory(config, ec)) return config;
  }
#endif
  fs::path newest;
  fs::file_time_type changed{};
  for (fs::directory_iterator user(users, ec), end; !ec && user != end; user.increment(ec)) {
    if (user->path().filename() == "0") continue;
    std::error_code none;
    const auto time = fs::last_write_time(user->path() / "config/localconfig.vdf", none);
    if (!none && (newest.empty() || time > changed)) newest = user->path() / "config", changed = time;
  }
  return newest;
}

fs::path List() {
  const fs::path config = Config();
  return config.empty() ? fs::path() : config / "shortcuts.vdf";
}

// Walks over one group of Steam's binary format: a type, a name that ends with 0, and the value; 8 ends the group.
// Counts the groups inside. False when anything is not as expected, and then the file stays as it is.
bool SkipGroup(std::string_view text, size_t& at, int depth, int& groups) {
  constexpr char kGroup = 0, kText = 1, kNumber = 2, kEnd = 8;
  while (at < text.size()) {
    const char type = text[at++];
    if (type == kEnd) return true;
    at = text.find('\0', at);
    if (at == text.npos) return false;
    ++at;
    if (type == kGroup) {
      int inside = 0;
      if (depth > 8 || !SkipGroup(text, at, depth + 1, inside)) return false;
      ++groups;
    } else if (type == kText) {
      at = text.find('\0', at);
      if (at == text.npos) return false;
      ++at;
    } else if (type == kNumber) {
      at += 4;
    } else {
      return false;
    }
  }
  return false;
}

// The list with one more entry at its end, or nothing when the file is not understood.
[[maybe_unused]] std::optional<std::string> WithEntry(std::string list, const fs::path& program) {
  using namespace std::string_literals;
  const std::string head = "\0shortcuts\0"s;
  if (list.empty()) list = head + "\x08\x08";
  std::string lower = list.substr(0, head.size());
  std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  size_t at = head.size();
  int entries = 0;
  if (lower != head || !SkipGroup(list, at, 0, entries) || at + 1 != list.size() || list[at] != 8) return {};

  const std::string exe = '"' + Utf8(program) + '"', key = exe + std::string(kName);
  const uint32_t id = uint32_t(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(key.data()), key.size())) | 0x80000000u;
  std::string entry = '\0' + std::to_string(entries) + '\0';
  const auto number = [&](std::string_view name, uint32_t value) {
    (entry += '\x02') += name, entry += '\0';
    for (int i = 0; i < 4; ++i) entry += char(value >> (8 * i));
  };
  const auto text = [&](std::string_view name, std::string_view value) { (((entry += '\x01') += name) += '\0') += value, entry += '\0'; };
  number("appid", id);
  text("AppName", kName), text("Exe", exe), text("StartDir", Utf8(program.parent_path())), text("icon", Utf8(program));
  text("ShortcutPath", ""), text("LaunchOptions", "");
  number("IsHidden", 0), number("AllowDesktopConfig", 1), number("AllowOverlay", 1), number("OpenVR", 0), number("Devkit", 0);
  text("DevkitGameID", "");
  number("DevkitOverrideAppID", 0), number("LastPlayTime", 0);
  text("FlatpakAppID", ""), text("sortas", "");
  entry += "\0tags\0\x08\x08"s;
  list.insert(at - 1, entry);
  return list;
}

#ifdef _WIN32
std::string WriteEntry() {
  const fs::path file = List();
  if (file.empty()) return "Steam was not found.";
  std::error_code ec;
  const std::string old = ReadAll(file);
  if (old.empty() && fs::exists(file, ec) && fs::file_size(file, ec) != 0) return "Steam's list could not be read.";
  const auto list = WithEntry(old, Program());
  if (!list) return "Steam's list could not be read.";
  fs::path before = file, fresh = file;
  before += ".before-vector-evolved", fresh += ".new";
  if (!old.empty() && !WriteAll(before, old)) return "Steam's list could not be saved.";
  if (WriteAll(fresh, *list)) fs::rename(fresh, file, ec);
  return !ec && ReadAll(file) == *list ? "" : "Steam's list could not be saved.";
}
#else
// The entry of the desktop's start menu. Steam takes the name and the picture from it.
std::string WriteDesktopEntry(const fs::path& data, fs::path& file) {
  const std::string program = Utf8(Program());
  if (program.find_first_of("\"\\`$%\n") != program.npos) return "The game's folder path has a character Steam cannot use.";
  const char* home = std::getenv("HOME");
  if (!home) return "Steam was not found.";
  std::error_code ec;
  const fs::path icon = data / "launcher/icon.png";
  fs::create_directories(icon.parent_path(), ec);
  fs::copy_file(rex::platform::GetExecutableFolder().parent_path() / "vector-evolved.png", icon, fs::copy_options::overwrite_existing, ec);
  if (ec) REXLOG_WARN("Steam: no picture for the entry: {}", ec.message());
  file = fs::path(home) / ".local/share/applications/vector-evolved.desktop";
  fs::create_directories(file.parent_path(), ec);
  const std::string text = "[Desktop Entry]\nType=Application\nName=" + std::string(kName) + "\nExec=\"" + program + "\"\nPath=" +
                           Utf8(Program().parent_path()) + "\nIcon=" + Utf8(icon) + "\nCategories=Game;\nStartupWMClass=vector_evolved\n";
  if (!WriteAll(file, text)) return "The entry could not be written.";
  fs::permissions(file, fs::perms::owner_exec, fs::perm_options::add, ec);
  return {};
}

std::string Escaped(std::string_view text) {
  constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  for (const char c : text) {
    const auto byte = static_cast<unsigned char>(c);
    if (byte < 0x80 && (std::isalnum(byte) || c == '-' || c == '_' || c == '.')) out += c;
    else (((out += '%') += kHex[byte >> 4]) += kHex[byte & 15]);
  }
  return out;
}
#endif
}  // namespace

fs::path Program() {
#ifdef _WIN32
  wchar_t name[MAX_PATH * 4] = {};
  GetModuleFileNameW(nullptr, name, DWORD(std::size(name)));
  return name;
#else
  if (const fs::path image = Updater::AppImage(); !image.empty()) return image;
  const fs::path folder = rex::platform::GetExecutableFolder(), start = folder.parent_path() / "AppRun";
  std::error_code ec;
  return fs::exists(start, ec) ? start : folder / "vector_evolved";
#endif
}

bool Found() { return !Config().empty(); }

namespace {
// The number of our entry, by which Steam also names its pictures, or 0 without an entry.
uint32_t Entry() {
  using namespace std::string_literals;
  const fs::path file = List();
  if (file.empty()) return 0;
  const auto lower = [](std::string text) {
#ifdef _WIN32
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return c == '/' ? '\\' : c < 0x80 ? char(std::tolower(c)) : char(c); });
#endif
    return text;
  };
  // The letters are only made small for the comparison: the number is made of any bytes.
  const std::string list = ReadAll(file), key = "\x02" "appid\0"s;
  const size_t at = lower(list).find(lower('"' + Utf8(Program()) + '"'));
  const size_t id = at == list.npos ? at : list.rfind(key, at);
  if (id == list.npos || id + key.size() + 4 > list.size()) return at == list.npos ? 0 : 1;
  uint32_t number = 0;
  for (int i = 0; i < 4; ++i) number |= uint32_t(uint8_t(list[id + key.size() + size_t(i)])) << (8 * i);
  return number ? number : 1;
}
}  // namespace

bool InLibrary() { return Entry() != 0; }

bool MustRestart() {
#ifdef _WIN32
  const HANDLE process = RunningSteam();
  if (process) CloseHandle(process);
  return process != nullptr;
#else
  return false;
#endif
}

std::string Add([[maybe_unused]] const fs::path& data, const ReadFile& read) {
  if (InLibrary()) return {};
#ifdef _WIN32
  const HANDLE steam = RunningSteam();
  const fs::path program = Root() / "steam.exe";
  const auto start = [&](const wchar_t* with) {
    return INT_PTR(ShellExecuteW(nullptr, L"open", program.c_str(), with, nullptr, SW_SHOWNORMAL)) > 32;
  };
  if (steam) {
    const bool ended = start(L"-shutdown") && WaitForSingleObject(steam, 30000) == WAIT_OBJECT_0;
    CloseHandle(steam);
    if (!ended) return "Steam did not close. Close it and try again.";
  }
  const std::string error = WriteEntry();
  if (error.empty()) WritePictures(Config() / "grid", Entry(), read);
  if (steam) start(nullptr);
#else
  fs::path file;
  std::string error = WriteDesktopEntry(data, file);
  // What the "Add to Steam" of SteamOS does. Steam takes the request only when this file is there.
  if (error.empty() && !TestFolder()) {
    WriteAll("/tmp/addnonsteamgamefile", "");
    const std::string url = "steam://addnonsteamgame/" + Escaped(Utf8(file));
    if (std::system(("(command -v steam >/dev/null && steam '" + url + "' || xdg-open '" + url + "') >/dev/null 2>&1 &").c_str()) != 0) error = "Steam could not be started.";
    // Steam gives the entry its number itself, a moment later.
    for (int i = 0; i < 40 && error.empty() && !InLibrary(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(500));
  }
  if (const uint32_t entry = Entry(); entry > 1) WritePictures(Config() / "grid", entry, read);
#endif
  if (error.empty()) REXLOG_INFO("Steam: the game was added to the library");
  else REXLOG_WARN("Steam: {}", error);
  return error;
}

}  // namespace gw2::steam
