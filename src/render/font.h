#ifndef TW_RENDER_FONT_H
#define TW_RENDER_FONT_H

#include <stdint.h>

#include "geom.h"
#include "platform.h"

/* Text is drawn opaquely -- every pixel in the cell gets fg or bg. The HUD
 * sits on a solid bar, so there is nothing to see through, and an opaque blit
 * is one branch per pixel instead of two.
 *
 * Returns the rectangle actually touched, so the caller can hand it straight
 * to plat_present() as a dirty rect. */
/* `scale` pixel-doubles as the tile blitter does. 8x8 is fine for one
 * high-contrast HUD line -- reading a value off it worked on the device
 * -- and NOT fine for a screen of list rows scanned for structure, which is a
 * different task with a different threshold. Full screens use scale 2. */
rect_t font_draw(fb_t *fb, int x, int y, const char *str,
                 uint32_t fg, uint32_t bg, int scale);

/* Foreground-only: set bits draw, clear bits leave the framebuffer alone, the
 * same convention tiles_draw_over already uses for glyph overlays. For text
 * that has to sit ON a drawn surface -- the chart's hatching and coastlines --
 * where an opaque cell would punch a clean rectangle out of the picture. Still
 * one branch per pixel, and still no blending. */
rect_t font_draw_over(fb_t *fb, int x, int y, const char *str,
                      uint32_t fg, int scale);

#endif /* TW_RENDER_FONT_H */
