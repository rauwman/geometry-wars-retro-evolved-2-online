#pragma once
#include <string>
#include <vector>

namespace gw2 {
// The names of the graphics cards, in the order in which the settings gpu.vulkan.device and gpu.d3d12.adapter count them.
// Takes some time, because it starts the graphics API.
std::vector<std::string> ListGraphicsCards(bool direct3d);
}  // namespace gw2
