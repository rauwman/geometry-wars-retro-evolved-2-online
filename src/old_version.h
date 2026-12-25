#pragma once

#include <filesystem>
#include <map>
#include <string>

#include "account_saves.h"

// What versions up to 1.6 left in the user folder. Their files stay as they are, so a player can go back.
namespace gw2 {

// The signed in account. Key and name are where the launcher of 1.6 keeps them: <user>/launcher/online_account.key and
// <user>/launcher/settings.toml.
struct SignedInAccount {
  std::string key;   // empty: not signed in
  std::string name;
  std::string url;   // empty: the server of the game
};
SignedInAccount ReadSignedInAccount(const std::filesystem::path& user);
// Signs in, or out with an empty key. The other lines of settings.toml stay as they are.
bool WriteSignedInAccount(const std::filesystem::path& user, const std::string& key, const std::string& name);

// The settings of 1.6 that this version has too, by their new names. Empty when there are none.
std::map<std::string, std::string> ReadOldSettings(const std::filesystem::path& user);

// The folder of an account in SaveFiles::accounts. Empty when the name is not one the server gives out.
std::string AccountFolder(const std::string& name);

// Copies the scores, progress, achievements and replays of every account, and the scores from playing without one. Does
// nothing once there are accounts of this version. Call it before UseAccount. False when something could not be copied;
// the next start tries again as long as UseAccount is not called.
bool ImportOldSaves(const std::filesystem::path& user, const SaveFiles& files);

}  // namespace gw2
