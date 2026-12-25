#pragma once

#include <filesystem>
#include <string>

namespace gw2 {

// Reads the names, texts and pictures of the achievements from the bytes of default.xex and writes them for the launcher:
// a line for each into `list`, and <number>.png into `pictures`. False when the file does not have them.
bool WriteAchievementList(const std::string& xex, const std::filesystem::path& list, const std::filesystem::path& pictures);

}  // namespace gw2
