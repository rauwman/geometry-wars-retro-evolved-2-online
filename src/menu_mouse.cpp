#include "menu_mouse.h"

#include <mutex>
#include <vector>

#include <rex/ppc/hook.h>

#include "game_functions.h"
#include "guest_memory.h"
#include "picture.h"

namespace gw2::menu_mouse {
namespace {
// All menus of the game share this: the number of the menu, how many entries it has, and the marked one of each menu.
constexpr uint32_t kMenu = 0x821EBA80, kCount = 0x821EBA84, kMarked = 0x821EBA58;
constexpr uint32_t kDrawsEntries = 0x821EBA40;  // the function of a menu that draws its entries itself, else 0
constexpr uint32_t kBlink = 0x821EBA34;         // when the marked entry began to glow
constexpr uint32_t kGrey = 0x821F4690;          // the color of entries that cannot be chosen

struct Entry {
  uint32_t index;
  float left, top, right, bottom;
  bool usable;
};

std::mutex g_mutex;
float g_x = 0, g_y = 0;
uint32_t g_width = 0, g_height = 0;  // of the window, 0 before the mouse was moved
bool g_moved = false;

// Only the game's thread uses these.
std::vector<Entry> g_entries, g_drawn;  // of the last picture, and of the one that is being drawn
bool g_drawing = false;
int g_own = -1;  // the entry that the menu itself is drawing
bool g_own_usable = false;

// The menus lie on the inside of a cylinder: in the middle they are further away.
const Entry* Under(float x, float y) {
  constexpr float kMiddleX = 320, kMiddleY = 180, kSmallest = 0.93f, kGrows = 0.10f;
  constexpr float kGap = 3;  // half of what lies between two entries
  const float side = (x - kMiddleX) / kMiddleX;
  y = kMiddleY + (y - kMiddleY) / (kSmallest + kGrows * side * side);
  for (const Entry& e : g_entries) {
    if (x >= e.left - kGap && x < e.right + kGap && y >= e.top - kGap && y < e.bottom + kGap) return &e;
  }
  return nullptr;
}

// False before the mouse was moved for the first time.
bool Pointed(float& x, float& y, bool& moved) {
  std::lock_guard lock(g_mutex);
  if (!g_width || !g_height) return false;
  x = g_x, y = g_y, moved = std::exchange(g_moved, false);
  picture::ToGame(x, y, float(g_width), float(g_height));
  return true;
}

void DrawOwn(PPCContext& ctx, uint8_t* base, PPCFunc* draw) {
  g_own = int(GetU32(base, ctx.r3.u32)), g_own_usable = !(ctx.r5.u32 & 0xFF);
  draw(ctx, base);
  g_own = -1;
}
}  // namespace

void Point(float x, float y, uint32_t width, uint32_t height) {
  if (!width || !height) return;
  std::lock_guard lock(g_mutex);
  g_x = x, g_y = y, g_width = width, g_height = height, g_moved = true;
}

bool MayClick() {
  float x = 0, y = 0;
  bool moved = false, any = false;
  for (const Entry& e : g_entries) any |= e.usable;
  if (!any || !Pointed(x, y, moved)) return true;  // such as "press A" on a page without entries
  const Entry* entry = Under(x, y);
  return entry && entry->usable;
}
}  // namespace gw2::menu_mouse

using namespace gw2::menu_mouse;

// Draws the menu.
REX_HOOK_RAW(sub_820924A0) {
  g_drawn.clear(), g_drawing = true;
  __imp__sub_820924A0(ctx, base);
  g_drawing = false;
  std::swap(g_entries, g_drawn);
}

// Draws a box from f1, f2 to f3, f4. The bits of r8 leave parts of it out: an entry of a menu has none, its mark has.
REX_HOOK_RAW(sub_82091FF8) {
  if (g_drawing && !ctx.r8.u32) {
    const Entry box{0, float(ctx.f1.f64), float(ctx.f2.f64), float(ctx.f3.f64), float(ctx.f4.f64), true};
    if (gw2::GetU32(base, kDrawsEntries)) {
      if (g_own >= 0) g_drawn.push_back(box), g_drawn.back().index = uint32_t(g_own), g_drawn.back().usable = g_own_usable;
    } else if (g_drawn.size() < gw2::GetU32(base, kCount)) {  // in their order
      g_drawn.push_back(box), g_drawn.back().index = uint32_t(g_drawn.size() - 1), g_drawn.back().usable = ctx.r7.u32 != kGrey;
    }
  }
  __imp__sub_82091FF8(ctx, base);
}

// Draw one entry, for the modes with one player and with several. r3: its number, r5: cannot be chosen.
REX_HOOK_RAW(sub_8208DD58) { DrawOwn(ctx, base, __imp__sub_8208DD58); }
REX_HOOK_RAW(sub_82085C28) { DrawOwn(ctx, base, __imp__sub_82085C28); }

// Moves the mark with the buttons and takes the marked entry.
REX_HOOK_RAW(sub_82090180) {
  float x = 0, y = 0;
  bool moved = false;
  if (Pointed(x, y, moved) && moved) {
    const Entry* entry = Under(x, y);
    const uint32_t marked = kMarked + 4 * gw2::GetU32(base, kMenu);
    if (entry && entry->usable && entry->index < gw2::GetU32(base, kCount) && entry->index != gw2::GetU32(base, marked)) {
      gw2::PutU32(base, marked, entry->index);
      gw2::PutFloat(base, kBlink, 0.0f);
      PPCContext call = ctx;
      call.r3.u64 = 22;  // the sound of a step in a menu
      sub_820787F8(call, base);
    }
  }
  __imp__sub_82090180(ctx, base);
}
