#pragma once

#include <filesystem>
#include <string_view>

namespace gw2 {

// RecompLauncher (recomplauncher.com) starts the game with RECOMPLAUNCHER=1. For a game that ships a
// recomplauncher.json it also sets RECOMPLAUNCHER_DATA to the one folder the game may write to.

// True when the value of RECOMPLAUNCHER says RecompLauncher started the game.
bool IsRecompLauncherFlag(std::string_view value);

// The data folder named by the value of RECOMPLAUNCHER_DATA: empty when it is unset or not an absolute path.
std::filesystem::path RecompLauncherDataPath(std::string_view value);

// The same two, read from the environment.
bool RunsUnderRecompLauncher();
std::filesystem::path RecompLauncherDataFolder();

}  // namespace gw2
