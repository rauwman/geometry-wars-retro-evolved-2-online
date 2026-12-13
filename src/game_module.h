#pragma once

#include <filesystem>
#include <string>

#include <rex/image_info.h>

#include "game_code.h"

namespace gw2 {

// The game's own code is not part of this program. It lives in a module that the player's computer makes from
// their copy of the game (game-code/, game_code.h).

// The game's image. Its function table is empty until LoadGameModule filled it, which has to happen before the
// runtime is set up.
const rex::PPCImageInfo& GameImage();

// Loads the module and connects it with this program. Empty when it worked, otherwise what went wrong.
std::string LoadGameModule(const std::filesystem::path& file);
bool GameModuleLoaded();

// Loads the module an earlier start made from the same inputs. False when there is none; one that cannot be loaded is
// removed, so it is made again.
bool LoadMadeGameCode(const GameCodePaths& paths);

}  // namespace gw2
