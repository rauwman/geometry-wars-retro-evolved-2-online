#pragma once
// The names the game shows for the four players. The SDK knows only one, "User", for all of them.
#include <array>
#include <string>

namespace gw2::names {
// Any thread. An empty name leaves what the game shows.
void Configure(const std::array<std::string, 4>& names);
// The name of a player, 0 to 3; at most 15 bytes.
std::string Of(size_t player);
}  // namespace gw2::names
