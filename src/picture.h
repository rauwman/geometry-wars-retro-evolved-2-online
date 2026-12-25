#pragma once
// How strong the game glows, and pictures that are wider or narrower than the game's 16:9.
#include <cstdint>
#include <string>
#include <string_view>

#include <rex/ppc/context.h>

namespace gw2::picture {
// "original", "reduced" or "off". Any thread; anything else is the original.
void SetGlow(std::string_view glow);
// How enemies and shots stand out from bright explosions with HDR: "smooth", "vivid", "shadowed" or "original". Empty
// without HDR.
void SetHdrBlending(std::string_view blending);
// Whether a display is there that can show HDR. On Linux only gamescope can, as in the Game Mode of the Steam Deck.
bool HdrPossible();
// Where a point of a window of the given size lies in what the game draws flat, where 640x360 is the whole screen in 16:9.
void ToGame(float& x, float& y, float window_width, float window_height);
// 0: the picture is drawn without HDR, 1: with it, but the display does not show it now, 2: with it.
int HdrState();
// "16:9", "21:9" and so on, before the game starts. Returns the shape of the picture for the presenter, as "W:H": the
// width follows the shape in steps of 16 pixels, the height is always 720.
std::string SetShape(std::string_view shape);
// Lets the game draw a picture.
void Draw(PPCContext& ctx, uint8_t* base);
}  // namespace gw2::picture
