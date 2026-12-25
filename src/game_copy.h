#pragma once

#include <filesystem>
#include <string>

namespace gw2 {

// The bytes of a file in the player's copy: the folder of an extracted game, or the package from the console as it is.
// Empty when there is none.
std::string ReadGameFile(const std::filesystem::path& copy, const std::string& name);
inline std::string ReadGameExecutable(const std::filesystem::path& copy) { return ReadGameFile(copy, "default.xex"); }

}  // namespace gw2
