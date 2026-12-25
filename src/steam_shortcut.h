#pragma once
// The game as an entry of its own in the player's Steam library.
#include <filesystem>
#include <string>

#include "steam_pictures.h"

namespace gw2::steam {

// What Steam starts: the program or the AppImage.
std::filesystem::path Program();
// There is a Steam with a library of a player on this computer.
bool Found();
// The library has an entry for this program.
bool InLibrary();
// Steam has to end for a moment, because it writes its list of entries itself while it runs.
bool MustRestart();
// Adds the entry. Takes up to half a minute when Steam has to end first, so not on the UI thread. Returns what went
// wrong, or nothing. `data`: where the picture for the Linux entry goes; `read`: gives the game's files for Steam's pictures.
std::string Add(const std::filesystem::path& data, const ReadFile& read);

}  // namespace gw2::steam
