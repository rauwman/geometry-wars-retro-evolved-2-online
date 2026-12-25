#pragma once
// The pictures Steam shows for the game. They are made on the player's computer from the pictures in the player's own copy.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace gw2::steam {

// Gives the bytes of a file of the game, or nothing.
using ReadFile = std::function<std::string(const char* name)>;
// Writes the pictures of the entry with this number into Steam's folder for them. Pictures that are there stay.
void WritePictures(const std::filesystem::path& folder, uint32_t entry, const ReadFile& read);

}  // namespace gw2::steam
