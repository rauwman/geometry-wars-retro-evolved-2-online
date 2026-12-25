#pragma once
// Small PNG files as pictures for the menu and the notices.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

#include <imgui.h>

namespace gw2 {
struct Pixels {
  uint32_t width = 0, height = 0;
  std::vector<uint8_t> rgba;
};
// PNG with 8 bits per channel, not interlaced: grey, RGB, palette, each also with alpha. The pictures of the game are.
std::optional<Pixels> DecodePng(const std::vector<uint8_t>& file);
// The picture of the file, in shades of grey if wanted, or null when there is none. Loaded once, on the UI thread.
ImTextureData* Picture(const std::filesystem::path& file, bool grey = false);
// The sign of the program, `size` pixels large. Made once for each size, so it is as sharp as it can be.
ImTextureData* LogoPicture(int size);
}  // namespace gw2
