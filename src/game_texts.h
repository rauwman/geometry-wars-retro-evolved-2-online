#pragma once
// The texts of the game by number. The lines that advertise the full version are never shown in it and give their places.
#include <cstdint>
#include <cstring>

namespace gw2 {
constexpr uint32_t kGameTexts = 0x821D3D28, kGameTextSize = 513;
constexpr uint32_t kWatchText = 148, kReportText = 149, kLauncherText = 150, kDesktopText = 151;
constexpr uint32_t GameTextAt(uint32_t id) { return kGameTexts + kGameTextSize * id; }

// Puts `text` where `old` begins, or says no when something else is there.
inline bool ReplaceGameText(uint8_t* base, uint32_t id, const char* old, const char* text) {
  uint8_t* at = base + GameTextAt(id);
  if (std::memcmp(at, text, std::strlen(text) + 1) == 0) return true;
  if (std::memcmp(at, old, std::strlen(old)) != 0) return false;
  std::memset(at, 0, 64);
  std::memcpy(at, text, std::strlen(text));
  return true;
}
}  // namespace gw2
