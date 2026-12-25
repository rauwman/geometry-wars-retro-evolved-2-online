#pragma once
// The mouse in the game's own menus: the entry it points at is marked, and a click takes it. menu_keys.h makes the click.
#include <cstdint>

namespace gw2::menu_mouse {

// Any thread: the mouse is at this place of a window of this size, in pixels.
void Point(float x, float y, uint32_t width, uint32_t height);
// The game's thread: whether a click does something. Not beside the entries of a menu.
bool MayClick();

}  // namespace gw2::menu_mouse
