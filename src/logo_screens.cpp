#include <rex/hook.h>

namespace {

// Set by the update of the logo pages and taken by the star field draw that follows it in the same frame, on the same
// thread.
bool g_logo_frame = false;

}  // namespace

// Updates the two logo pages at the start (Activision, Bizarre Creations): page, time and fade.
REX_EXTERN(__imp__sub_8207E9F0);
REX_HOOK_RAW(sub_8207E9F0) {
  g_logo_frame = true;
  __imp__sub_8207E9F0(ctx, base);
}

// Draws the star field of the background. The logos are drawn over it without covering it, so the stars would shine
// through their black background. The frame after the last logo page misses the stars once.
REX_EXTERN(__imp__sub_820756F8);
REX_HOOK_RAW(sub_820756F8) {
  if (g_logo_frame) {
    g_logo_frame = false;
    return;
  }
  __imp__sub_820756F8(ctx, base);
}
