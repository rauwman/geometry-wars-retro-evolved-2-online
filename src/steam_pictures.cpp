#include "steam_pictures.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <optional>
#include <system_error>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/platform/file.h>

#include "miniz/miniz.h"
#include "pictures.h"

namespace gw2::steam {
namespace {
namespace fs = std::filesystem;

struct Area {
  uint32_t x, y, width, height;
};

std::optional<Pixels> Load(const ReadFile& read, const char* name) {
  const std::string bytes = read(name);
  return DecodePng({bytes.begin(), bytes.end()});
}

std::optional<Pixels> Cut(const Pixels& from, const Area& area) {
  if (area.x + area.width > from.width || area.y + area.height > from.height) return {};
  Pixels out{area.width, area.height, {}};
  out.rgba.reserve(size_t(area.width) * area.height * 4);
  for (uint32_t y = 0; y < area.height; ++y) {
    const auto line = from.rgba.begin() + ptrdiff_t((size_t(area.y + y) * from.width + area.x) * 4);
    out.rgba.insert(out.rgba.end(), line, line + ptrdiff_t(area.width) * 4);
  }
  return out;
}

// Every new pixel is mixed from the four around its place in the old picture, so only for about the same size.
Pixels Stretch(const Pixels& from, uint32_t width, uint32_t height) {
  Pixels out{width, height, std::vector<uint8_t>(size_t(width) * height * 4)};
  const auto place = [](uint32_t to, uint32_t size, uint32_t old) {
    return std::clamp((float(to) + 0.5f) * float(old) / float(size) - 0.5f, 0.0f, float(old - 1));
  };
  for (uint32_t y = 0; y < height; ++y) {
    const float v = place(y, height, from.height), down = v - std::floor(v);
    const uint32_t top = uint32_t(v), bottom = std::min(top + 1, from.height - 1);
    for (uint32_t x = 0; x < width; ++x) {
      const float u = place(x, width, from.width), right = u - std::floor(u);
      const uint32_t left = uint32_t(u), next = std::min(left + 1, from.width - 1);
      for (size_t i = 0; i < 4; ++i) {
        const auto at = [&](uint32_t px, uint32_t py) { return float(from.rgba[(size_t(py) * from.width + px) * 4 + i]); };
        const float above = std::lerp(at(left, top), at(next, top), right), below = std::lerp(at(left, bottom), at(next, bottom), right);
        out.rgba[(size_t(y) * width + x) * 4 + i] = uint8_t(std::lround(std::lerp(above, below, down)));
      }
    }
  }
  return out;
}

// The name of the game glows on black in its picture. Its light becomes the color, the strength of the light how solid it is.
void ClearBlack(Pixels& name) {
  constexpr float kDark = 0.2f, kEdge = 24;  // the weak light around the name, and the soft border in pixels
  constexpr Area kShip{450, 178, 505, 57};  // the tip of a ship that reaches into the picture from below
  for (uint32_t y = 0; y < name.height; ++y) {
    for (uint32_t x = 0; x < name.width; ++x) {
      uint8_t* p = &name.rgba[(size_t(y) * name.width + x) * 4];
      const float light = float(std::max({p[0], p[1], p[2]})) / 255;
      const float edge = float(std::min({x, y, name.width - 1 - x, name.height - 1 - y})) / kEdge;
      float solid = std::clamp((light - kDark) / (1 - kDark), 0.0f, 1.0f) * std::min(edge, 1.0f);
      if (x >= kShip.x && x < kShip.x + kShip.width && y >= kShip.y) solid = 0;
      for (int i = 0; i < 3 && light > 0; ++i) p[i] = uint8_t(std::min(float(p[i]) / light, 255.0f));
      p[3] = uint8_t(solid * 255);
    }
  }
}

void Save(const fs::path& file, const std::optional<Pixels>& picture) {
  std::error_code ec;
  if (!picture || fs::exists(file, ec)) return;
  size_t size = 0;
  void* png = tdefl_write_image_to_png_file_in_memory(picture->rgba.data(), int(picture->width), int(picture->height), 4, &size);
  if (!png) return;
  std::ofstream(file, std::ios::binary).write(static_cast<const char*>(png), std::streamsize(size));
  mz_free(png);
}
}  // namespace

void WritePictures(const fs::path& folder, uint32_t entry, const ReadFile& read) {
  std::error_code ec;
  fs::create_directories(folder, ec);
  const std::string name = std::to_string(entry);
  // Steam's shape for it is 2 to 3. The cover is a little wider, and Steam would cut off the ends of the name.
  if (const auto box = Load(read, "boxart.png")) Save(folder / (name + "p.png"), Stretch(*box, 600, 900));
  if (const auto title = Load(read, "gamebk.png"); title && title->width == 1920 && title->height == 1320) {
    Save(folder / (name + ".png"), Cut(*title, {0, 210, 1920, 897}));
    auto logo = Cut(*title, {170, 538, 1580, 235});
    if (logo) ClearBlack(*logo);
    Save(folder / (name + "_logo.png"), logo);
  }
  // A picture of a round, taken by us. In the Linux package it lies beside the folder of the program.
  fs::path hero = rex::platform::GetExecutableFolder() / "steam-background.jpg";
  if (!fs::exists(hero, ec)) hero = rex::platform::GetExecutableFolder().parent_path() / "steam-background.jpg";
  fs::copy_file(hero, folder / (name + "_hero.jpg"), fs::copy_options::skip_existing, ec);
  if (ec) REXLOG_WARN("Steam: no background picture: {}", ec.message());
}

}  // namespace gw2::steam
