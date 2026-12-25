#include "pictures.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <imgui_internal.h>

#include "logo_png.h"
#include "miniz/miniz.h"

namespace gw2 {
std::optional<Pixels> DecodePng(const std::vector<uint8_t>& file) {
  constexpr uint8_t kStart[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  constexpr uint32_t kMostPixels = 2048;  // to a side
  if (file.size() < 33 || std::memcmp(file.data(), kStart, sizeof kStart) != 0) return {};
  const auto number = [&](size_t at) { return uint32_t(file[at]) << 24 | uint32_t(file[at + 1]) << 16 | uint32_t(file[at + 2]) << 8 | file[at + 3]; };
  Pixels out;
  uint32_t channels = 0;
  std::vector<uint8_t> packed, palette, clear;
  for (size_t at = 8; at + 12 <= file.size();) {
    const size_t size = number(at), data = at + 8;
    if (size > file.size() - data - 4) return {};
    const auto is = [&](const char* type) { return std::memcmp(&file[at + 4], type, 4) == 0; };
    const auto begin = file.begin() + ptrdiff_t(data), end = begin + ptrdiff_t(size);
    if (is("IHDR") && size == 13) {
      out.width = number(data), out.height = number(data + 4);
      constexpr uint32_t kChannels[] = {1, 0, 3, 1, 2, 0, 4};
      const uint8_t bits = file[data + 8], type = file[data + 9], interlaced = file[data + 12];
      if (bits != 8 || interlaced || type > 6) return {};
      channels = kChannels[type];
    } else if (is("PLTE")) {
      palette.assign(begin, end);
    } else if (is("tRNS")) {
      clear.assign(begin, end);
    } else if (is("IDAT")) {
      packed.insert(packed.end(), begin, end);
    }
    at = data + size + 4;
  }
  if (!channels || !out.width || !out.height || out.width > kMostPixels || out.height > kMostPixels || packed.empty()) return {};

  const size_t line = size_t(out.width) * channels;
  std::vector<uint8_t> raw((line + 1) * out.height);
  mz_ulong size = mz_ulong(raw.size());
  if (mz_uncompress(raw.data(), &size, packed.data(), mz_ulong(packed.size())) != MZ_OK || size != raw.size()) return {};
  std::vector<uint8_t> before(line), now(line);
  out.rgba.resize(size_t(out.width) * out.height * 4);
  for (uint32_t y = 0; y < out.height; ++y) {
    const uint8_t* in = &raw[y * (line + 1)];
    const uint8_t filter = *in++;
    for (size_t i = 0; i < line; ++i) {
      const int left = i >= channels ? now[i - channels] : 0, up = before[i], corner = i >= channels ? before[i - channels] : 0;
      int guess = 0;
      if (filter == 1) guess = left;
      if (filter == 2) guess = up;
      if (filter == 3) guess = (left + up) / 2;
      if (filter == 4) {
        const int a = std::abs(up - corner), b = std::abs(left - corner), c = std::abs(left + up - 2 * corner);
        guess = a <= b && a <= c ? left : b <= c ? up : corner;
      }
      now[i] = uint8_t(in[i] + guess);
    }
    for (uint32_t x = 0; x < out.width; ++x) {
      const uint8_t* from = &now[size_t(x) * channels];
      uint8_t* to = &out.rgba[(size_t(y) * out.width + x) * 4];
      if (channels == 1 && !palette.empty()) {
        const size_t entry = from[0];
        if (entry * 3 + 2 >= palette.size()) return {};
        std::memcpy(to, &palette[entry * 3], 3), to[3] = entry < clear.size() ? clear[entry] : 255;
      } else if (channels < 3) {
        to[0] = to[1] = to[2] = from[0], to[3] = channels == 2 ? from[1] : 255;
      } else {
        std::memcpy(to, from, 3), to[3] = channels == 4 ? from[3] : 255;
      }
    }
    std::swap(before, now);
  }
  return out;
}

namespace {
// Square pictures only. Every new pixel is the average of the part of the old picture it covers.
Pixels Resize(const Pixels& from, uint32_t size) {
  Pixels out{size, size, std::vector<uint8_t>(size_t(size) * size * 4)};
  const float step = float(from.width) / float(size);
  const auto covered = [&](uint32_t to, uint32_t at) {
    return std::max(0.0f, std::min(float(at + 1), float(to + 1) * step) - std::max(float(at), float(to) * step));
  };
  for (uint32_t y = 0; y < size; ++y) {
    for (uint32_t x = 0; x < size; ++x) {
      float sum[4] = {}, all = 0;
      for (uint32_t v = uint32_t(float(y) * step); v < from.height && float(v) < float(y + 1) * step; ++v) {
        for (uint32_t u = uint32_t(float(x) * step); u < from.width && float(u) < float(x + 1) * step; ++u) {
          const uint8_t* p = &from.rgba[(size_t(v) * from.width + u) * 4];
          const float part = covered(x, u) * covered(y, v), solid = part * float(p[3]);
          for (int i = 0; i < 3; ++i) sum[i] += solid * float(p[i]);
          sum[3] += solid, all += part;
        }
      }
      uint8_t* to = &out.rgba[(size_t(y) * size + x) * 4];
      for (int i = 0; i < 3 && sum[3] > 0; ++i) to[i] = uint8_t(std::lround(sum[i] / sum[3]));
      if (all > 0) to[3] = uint8_t(std::lround(sum[3] / all));
    }
  }
  return out;
}

ImTextureData* MakeTexture(const Pixels& pixels) {
  auto* texture = new ImTextureData;
  texture->Create(ImTextureFormat_RGBA32, int(pixels.width), int(pixels.height));
  std::memcpy(texture->GetPixels(), pixels.rgba.data(), pixels.rgba.size());
  texture->UseColors = true;
  ImGui::RegisterUserTexture(texture);
  return texture;
}
}  // namespace

ImTextureData* Picture(const std::filesystem::path& file, bool grey) {
  // Kept to the end of the program: ImGui frees what they hold on the graphics card.
  static auto& loaded = *new std::map<std::pair<std::filesystem::path, bool>, ImTextureData*>;
  const auto [at, added] = loaded.try_emplace({file, grey}, nullptr);
  if (!added) return at->second;
  std::ifstream in(file, std::ios::binary);
  auto pixels = DecodePng({std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
  if (!pixels) {
    loaded.erase(at);  // it may come later
    return nullptr;
  }
  if (grey) {
    for (size_t i = 0; i < pixels->rgba.size(); i += 4) {
      uint8_t* p = &pixels->rgba[i];
      p[0] = p[1] = p[2] = uint8_t((p[0] * 54 + p[1] * 183 + p[2] * 19) >> 8);
    }
  }
  return at->second = MakeTexture(*pixels);
}

ImTextureData* LogoPicture(int size) {
  static auto& made = *new std::map<int, ImTextureData*>;
  const auto [at, added] = made.try_emplace(size, nullptr);
  if (!added || size <= 0) return at->second;
  const auto full = DecodePng({std::begin(kLogoPng), std::end(kLogoPng)});
  return at->second = full ? MakeTexture(Resize(*full, uint32_t(size))) : nullptr;
}
}  // namespace gw2
