#include <stdio.h>
#include <string.h>

#include "font.h"
#include "menu.h"
#include "sprite_ids.h"

#define MENU_PAD  6
#define MENU_SCALE 2
#define MENU_ROW  20   /* (8px glyph + 2px leading) * MENU_SCALE */
#define MENU_CHW  12   /* 6px advance * MENU_SCALE */
#define MENU_HEAD_GAP 4   /* the heading stands a little off the items */

int menu_width(const menu_t *menu)
{
    size_t widest = strlen(menu->title);
    int    i;

    for (i = 0; i < menu->n; ++i) {
        size_t len = strlen(menu->items[i]) + 2u;   /* "> " marker */

        if (len > widest) { widest = len; }
    }
    return ((int)widest * MENU_CHW) + (MENU_PAD * 2);
}

void menu_panel(fb_t *fb, int x, int y, int w, int h)
{
    int py;

    for (py = y; py < (y + h); ++py) {
        int px;

        if ((py < 0) || (py >= fb->h)) { continue; }
        for (px = x; px < (x + w); ++px) {
            int      ring;
            uint32_t c = UI_PANEL;

            if ((px < 0) || (px >= fb->w)) { continue; }
            /* distance in from the nearest side */
            ring = px - x;
            if (((x + w) - 1 - px) < ring) { ring = (x + w) - 1 - px; }
            if ((py - y) < ring)           { ring = py - y; }
            if (((y + h) - 1 - py) < ring) { ring = (y + h) - 1 - py; }
            if (ring == 0)      { c = UI_RIM_OUT; }
            else if (ring == 1) { c = UI_RULE; }
            fb->pixels[(py * fb->pitch) + px] = c;
        }
    }
}

rect_t menu_draw(fb_t *fb, const menu_t *menu, int x, int y, int bottom)
{
    rect_t box = { 0, 0, 0, 0 };
    int    i;

    box.x = x;
    box.y = y;
    box.w = menu_width(menu);
    box.h = ((menu->n + 1) * MENU_ROW) + (MENU_PAD * 2) + MENU_HEAD_GAP;

    /* Inside the bezel's margin, and above the message line. */
    if ((box.x + box.w) > (fb->w - UI_SAFE)) { box.x = fb->w - UI_SAFE - box.w; }
    if ((box.y + box.h) > bottom) { box.y = bottom - box.h; }
    if (box.x < UI_SAFE) { box.x = UI_SAFE; }
    if (box.y < UI_SAFE) { box.y = UI_SAFE; }

    menu_panel(fb, box.x, box.y, box.w, box.h);
    (void)font_draw(fb, box.x + MENU_PAD, box.y + MENU_PAD, menu->title,
                    UI_HEAD, UI_PANEL, MENU_SCALE);
    for (i = 0; i < menu->n; ++i) {
        char        line[40];
        const char *mark = (i == menu->sel) ? "> " : "  ";

        (void)snprintf(line, sizeof line, "%s%s", mark, menu->items[i]);
        (void)font_draw(fb, box.x + MENU_PAD,
                        box.y + MENU_PAD + MENU_HEAD_GAP + ((i + 1) * MENU_ROW), line,
                        (i == menu->sel) ? UI_SEL : UI_TEXT,
                        UI_PANEL, MENU_SCALE);
    }
    return box;
}

void menu_move(menu_t *menu, uint32_t edge)
{
    if (menu->n <= 0) { return; }
    if ((edge & TW_BTN_UP) != 0u) {
        menu->sel = (menu->sel > 0) ? (menu->sel - 1) : (menu->n - 1);
    }
    if ((edge & TW_BTN_DOWN) != 0u) {
        menu->sel = (menu->sel + 1) % menu->n;
    }
}
