#pragma once

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#include "retired_settings.h"

namespace gw2 {

// The online account key lives in its own file next to the player settings, not in settings.toml, so sharing or
// uploading the settings file never gives the account away. Only the owner can read the file where the system has
// file modes (Linux); on Windows it keeps the permissions of the user's own data folder.
inline constexpr char kAccountKeyFileName[] = "online_account.key";

inline std::filesystem::path AccountKeyPath(const std::filesystem::path& player_file) {
  return player_file.parent_path() / kAccountKeyFileName;
}

inline std::string TrimAccountKey(std::string_view text) {
  const std::size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) {
    return {};
  }
  const std::size_t last = text.find_last_not_of(" \t\r\n");
  return std::string(text.substr(first, last - first + 1));
}

// The saved account key; empty when there is none.
inline std::string ReadAccountKey(const std::filesystem::path& key_file) {
  std::ifstream in(key_file, std::ios::binary);
  if (!in) {
    return {};
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return TrimAccountKey(text);
}

// Saves the account key through a temporary file; an empty key removes the file (signing out).
inline bool WriteAccountKey(const std::filesystem::path& key_file, std::string_view key) {
  std::error_code ec;
  if (key.empty()) {
    std::filesystem::remove(key_file, ec);
    return !ec;
  }
  std::filesystem::create_directories(key_file.parent_path(), ec);
  std::filesystem::path temp = key_file;
  temp += ".tmp";
  {
    std::ofstream create(temp, std::ios::binary | std::ios::trunc);
    if (!create) {
      return false;
    }
  }
  // Owner-only before the key is written, so it is never readable by others, even briefly. Windows ignores this.
  std::filesystem::permissions(temp, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                               std::filesystem::perm_options::replace, ec);
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out << key << '\n';
    if (!out.good()) {
      out.close();
      std::filesystem::remove(temp, ec);
      return false;
    }
  }
  std::filesystem::rename(temp, key_file, ec);
  if (ec) {
    std::filesystem::remove(temp, ec);
    return false;
  }
  return true;
}

enum class AccountKeyMove { kNothing, kMoved, kFailed };

// Moves an account key that an older version wrote into settings.toml into its own file and removes it from
// settings.toml. A key already in the file wins over the one in settings.toml, which is dropped either way.
inline AccountKeyMove MoveAccountKeyOutOfSettings(const std::filesystem::path& player_file,
                                                  std::string_view token_in_settings, std::string_view token_key) {
  if (token_in_settings.empty()) {
    // A blank line from an older sign-out is only tidied up.
    RemoveRetiredSetting(player_file, token_key);
    return AccountKeyMove::kNothing;
  }
  const std::filesystem::path key_file = AccountKeyPath(player_file);
  if (ReadAccountKey(key_file).empty() && !WriteAccountKey(key_file, token_in_settings)) {
    return AccountKeyMove::kFailed;
  }
  return RemoveRetiredSetting(player_file, token_key) == RetiredSettingResult::kFailed ? AccountKeyMove::kFailed
                                                                                        : AccountKeyMove::kMoved;
}

}  // namespace gw2
