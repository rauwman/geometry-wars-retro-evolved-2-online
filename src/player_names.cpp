#include "player_names.h"

#include <algorithm>
#include <cstring>
#include <mutex>

#include <rex/ppc/hook.h>

#include "game_functions.h"

namespace gw2::names {
namespace {
constexpr size_t kNameSize = 16;  // of the game's buffers, with the 0 at the end
std::mutex g_mutex;
std::array<std::string, 4> g_names;
}  // namespace

void Configure(const std::array<std::string, 4>& names) {
  std::lock_guard lock(g_mutex);
  for (size_t i = 0; i < names.size(); ++i) {
    g_names[i] = names[i].substr(0, kNameSize - 1);
    // The game's font has the printable characters of ASCII only.
    std::erase_if(g_names[i], [](char c) { return c < ' ' || c > '~'; });
  }
}

std::string Of(size_t player) {
  std::lock_guard lock(g_mutex);
  return player < g_names.size() ? g_names[player] : std::string();
}
}  // namespace gw2::names

// XUserGetName(user, name, size)
REX_EXTERN(__imp__sub_820955C0);
REX_HOOK_RAW(sub_820955C0) {
  const uint32_t user = ctx.r3.u32, buffer = ctx.r4.u32, size = ctx.r5.u32;
  __imp__sub_820955C0(ctx, base);
  const std::string name = gw2::names::Of(user);
  if (ctx.r3.u32 != 0 || !buffer || !size || name.empty()) return;
  const size_t length = std::min<size_t>(name.size(), size - 1);
  std::memcpy(base + buffer, name.data(), length);
  base[buffer + length] = 0;
}

// Refreshes the table of the signed-in players, every frame. Each entry holds the name twice.
REX_EXTERN(__imp__sub_8207DD78);
REX_HOOK_RAW(sub_8207DD78) {
  constexpr uint32_t kTable = 0x821D37F0, kEntry = 104, kFirstName = 12, kSecondName = 28;
  __imp__sub_8207DD78(ctx, base);
  std::lock_guard lock(gw2::names::g_mutex);
  for (uint32_t i = 0; i < gw2::names::g_names.size(); ++i) {
    const std::string& name = gw2::names::g_names[i];
    if (name.empty()) continue;
    for (const uint32_t at : {kFirstName, kSecondName}) {
      uint8_t* text = base + kTable + i * kEntry + at;
      std::memset(text, 0, gw2::names::kNameSize);
      std::memcpy(text, name.data(), name.size());
    }
  }
}
