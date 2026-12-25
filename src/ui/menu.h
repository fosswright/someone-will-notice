#ifndef TW_UI_MENU_H
#define TW_UI_MENU_H

#include <stdint.h>

#include "geom.h"
#include "platform.h"

#define MENU_MAX_ITEMS 12

/* Pixels kept clear of the screen's edges: the Miyoo's bezel can hide the
 * outermost rows and its corners most, so nothing that must be read goes
 * there. */
#define UI_SAFE 16   /* TUNE */

/* A vertical list drawn over the map. Deliberately tiny: the model is
 * one screen, one press, and a menu widget that grows options is a menu
 * widget that has started making design decisions on its own. */
typedef struct {
    const char *title;
    const char *items[MENU_MAX_ITEMS];
    int         n;
    int         sel;
} menu_t;

/* How wide it will be drawn. */
int menu_width(const menu_t *menu);

/* Returns the rectangle drawn, for plat_present(). */
/* `bottom` is the first y the menu may NOT touch -- the action bar owns the
 * rows below it. Clamping against fb->h alone put the last item underneath the
 * bar, which reads as the menu being clipped off the screen. */
rect_t menu_draw(fb_t *fb, const menu_t *menu, int x, int y, int bottom);

/* A panel in the screens' one style: an ink line outside a rim of the sea's
 * mid step, the sea's darkest inside. Every menu, card and HUD plate is one,
 * so the screens read as one hand's. */
void menu_panel(fb_t *fb, int x, int y, int w, int h);

/* Up/Down move the selection. Wraps, because a list of four that stops at the
 * ends costs a press to discover and teaches nothing. */
void menu_move(menu_t *menu, uint32_t edge);

#endif /* TW_UI_MENU_H */
