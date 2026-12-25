#!/usr/bin/env python3
"""uiart -- the screens' colours and the HUD's icons, in the house style
(imported by pack2bin).

Every colour is an exact member of the style guide's palette
(peopleart.PALETTE), named; nothing snaps.

THE UI COLOURS ARE ONE TABLE (`UI`), written into sprite_ids.h as
`UI_<NAME>` by pack2bin, so no screen carries a hex literal of its own and
none can drift off the palette. What the table holds, and why:

  * READABILITY ON THE MIYOO FIRST. Text is bone or sea6 on ink or sea0:
    every text colour here is at least 5:1 against the panel it sits on
    (`contrast` below, checked at build time), because the panel is a
    3.5-inch LCD read at arm's length, often outdoors.
  * MUTED LIKE THE WORLD. Panels are the sea's darkest step, rims the
    sea's mid, headings its palest: the screens belong to the coast.
  * BRIGHT ONLY WHERE IT MATTERS (the guide). Selection is the found gold;
    an alarm is surf on blood; a need running out is blood. Nothing else
    on a screen is bright.

The HUD icons (the leader's needs, the tide dial, the arrows toward an
off-screen shout) and the title screen's shore are drawn here by hand in
code, lit from the top left, outlined as the guide says.

    python3 tools/uiart.py OUT.png     # proof sheet at 4x, no build
"""

import math

import groundart
import peopleart
from propart import art, canvas, put

T = 16
PAL = peopleart.PALETTE

# ------------------------------------------------------------- colours --

UI = {
    # the screens
    "SCREEN": "ink",        # a full screen's ground
    "PANEL": "sea0",        # a panel, a menu, the message line
    "RULE": "sea3",         # a panel's rim
    "RIM_OUT": "ink",       # outside the rim, so a panel parts from the world
    "TEXT": "bone",         # what a screen says
    "HEAD": "sea6",         # a heading
    "DIM": "stone4",        # what is said quietly: counts, help, the seed
    "SEL": "found",         # the selection (the guide: UI selection is bright)
    "SHOUT": "sand4",       # a colonist's voice on the message line
    "ALARM": "fire2",       # a warning in a line of text (weary, cut off)
    "ALARM_BG": "blood",    # the message line when a life is at stake ...
    "ALARM_INK": "surf",    # ... and its words
    "TITLE": "bone",        # the title's name
    # the needs and the staff
    "NEED_OK": "green4",
    "NEED_HALF": "ochre2",
    "NEED_LOW": "fire1",
    "NEED_FADED": "stone3", # a need met, on its way out
    "TRACK": "ink",         # the empty part of a bar
    "POLE_ON": "sea5",      # water on the staff
    "POLE_OFF": "stone1",   # the staff above it
    "POLE_OVER": "surf",    # over the top: the flood edge's white
    # marks on the world
    "CURSOR": "bone",       # the designation cursor
    "FACE": "found",        # the tile the leader faces
    "SELECT": "found",      # a dragged rectangle's outline
    "STIPPLE": "found",     # ... and its cells, one pixel in four
    "ANCHOR": "found",      # the marker toward an off-screen anchor
    "WORK_BACK": "ink",
    "WORK_FILL": "sand3",
    "ROPE": "sand4",        # the rope round a stockpile's pegs
    "PEG": "wood3",         # the pegs
    "REFUGE": "bone",       # a refuge's dashed line, and the pegs' cut tops
    "MARK_DARK": "ink",     # under either line, so it shows on pale sand
    "PLATE": "ink",         # the plate behind a work badge
    "BEAM_DARK": "wood1",   # the camp gate's beam
    "BEAM_LIGHT": "wood3",
    # the cards
    "CARD_RIM": "ochre1",   # endure
    "CARD_RIM_FALL": "stone2",
    # the chart (worldmap.c): paper, pen and sea, from the same ramps
    "CHART_INK": "stone0",      # the neatline and strong marks
    "CHART_PEN": "wood1",       # everything drawn by hand
    "CHART_PEN_DIM": "wood2",   # second-weight pen
    "CHART_PAPER": "sand4",     # the margins and the cartouche
    "CHART_PAPER_DK": "sand3",  # the paper's tooth, a shape seen not visited
    "CHART_SEA": "sea6",        # charted water
    "CHART_SEA_DK": "sea5",     # its tooth, the dotted shallows
    "CHART_VOID": "stone3",     # water nobody has charted
    "CHART_VOID_DK": "stone2",  # the cross-stroke in its hatching
    "CHART_VOID_HATCH": "sea3", # the hatching over it
    "CHART_LAND": "sand2",      # charted land
    "CHART_LAND_BANK": "wood3", # the shore band inside the coastline
    "CHART_HOME": "rust0",      # reserved for the colony
    "CHART_CURSOR": "found",    # reserved for the cursor
    "CHART_HINT_DIM": "sand1",  # a hint for a button that would do nothing
}

# Text colours and the grounds they are drawn on: each pair must reach
# MIN_CONTRAST (WCAG's ratio; a desk figure until measured on the Miyoo).
MIN_CONTRAST = 5.0
TEXT_PAIRS = [(t, g) for g in ("SCREEN", "PANEL")
              for t in ("TEXT", "HEAD", "DIM", "SEL", "SHOUT", "ALARM")] + [
    ("ALARM_INK", "ALARM_BG"), ("CHART_INK", "CHART_PAPER"),
    ("CHART_PEN", "CHART_PAPER"), ("CHART_HOME", "CHART_PAPER"),
    ("CHART_PEN", "CHART_SEA"),
]


def _lum(rgb):
    def lin(v):
        v /= 255.0
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    r, g, b = (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255
    return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b)


def contrast(a, b):
    la, lb = sorted((_lum(PAL[UI[a]]), _lum(PAL[UI[b]])), reverse=True)
    return (la + 0.05) / (lb + 0.05)


def check():
    for name, c in UI.items():
        assert c in PAL, (name, c)
    for t, g in TEXT_PAIRS:
        r = contrast(t, g)
        if r < MIN_CONTRAST:
            raise SystemExit(f"uiart: {t} on {g} is {r:.1f}:1, "
                             f"below {MIN_CONTRAST}:1")


# --------------------------------------------------------------- helpers --

def _inked(g):
    """A full ink outline round a shape, outside it (people's rule: a HUD
    icon sits on anything)."""
    out = [r[:] for r in g]
    for y in range(T):
        for x in range(T):
            if g[y][x] is not None:
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                xx, yy = x + dx, y + dy
                if 0 <= xx < T and 0 <= yy < T and g[yy][xx] is not None:
                    out[y][x] = "ink"
                    break
    return out


def _shape(inside, shade):
    """A silhouette from inside(x, y) (pixel centres), each pixel coloured
    by shade(x, y)."""
    g = canvas()
    for y in range(T):
        for x in range(T):
            if inside(x + 0.5, y + 0.5):
                g[y][x] = shade(x + 0.5, y + 0.5)
    return g


# ------------------------------------------------------------- the needs --
#
# Four marks the leader's corner shows when a need wants seeing, each its
# own shape and colour family so none is mistaken for another at a glance:
# HUNGER a wooden bowl heaped with cockles and samphire, WARMTH a fire on
# its logs, REST a crescent moon, THIRST a drop (the only sea-coloured one;
# thirst kills fastest and warmth slowest, so those two share nothing).

NEED_HUNGER = _inked(art([
    "........g.......",
    ".......gG.......",
    "....es.gG.se....",
    "...esEsGgesEs...",
    "..esEsesEsEsEs..",
    "..RRRRRRRRRRRR..",
    "..wwwwwwwwwwwW..",
    "...wwwwwwwwwW...",
    "....WwwwwwWW....",
    ".....DWWWWD.....",
], {"g": "green4", "G": "green3", "e": "bone", "s": "stone5", "E": "stone3",
    "R": "wood4", "w": "wood3", "W": "wood2", "D": "wood1"}, h=13) + [[None] * T] * 3)

NEED_WARMTH = _inked(art([
    ".......a........",
    "......aa........",
    "......aba.......",
    ".....abba...a...",
    ".....abcba.aa...",
    "....abccbaaba...",
    "....abcdcbabba..",
    "...abcddccbcba..",
    "...abcdedccdba..",
    "...abcdeedcdba..",
    "...abccdddccba..",
    "....abbcccbba...",
    "...LWWwwwwWWL...",
    "...LLWWWWWWLL...",
], {"a": "fire0", "b": "fire1", "c": "fire2", "d": "fire3", "e": "fire4",
    "W": "wood2", "w": "wood3", "L": "wood1"}, h=15) + [[None] * T])


def _moon():
    def inside(x, y):
        a = (x - 7.5) ** 2 + (y - 8.0) ** 2 < 6.2 ** 2
        b = (x - 10.6) ** 2 + (y - 5.2) ** 2 < 5.2 ** 2
        return a and not b

    def shade(x, y):
        # lit on the outer (top-left) rim, shaded toward the bottom right
        t = (x - 7.5) * 0.55 + (y - 8.0) * 0.8
        if t < -2.0:
            return "bone"
        if t < 2.2:
            return "stone5"
        return "stone3"
    g = _shape(inside, shade)
    put(g, 12, 3, "bone")       # a star in the crescent's arms
    put(g, 13, 8, "stone5")
    return _inked(g)


def _drop():
    cx, cy, r = 7.5, 10.0, 4.6

    def inside(x, y):
        if (x - cx) ** 2 + (y - cy) ** 2 < r * r:
            return True
        return 1.5 < y < cy and abs(x - cx) < (y - 1.5) / (cy - 1.5) * r

    def shade(x, y):
        t = (x - cx) * 0.7 + (y - cy) * 0.7
        if t < -2.4:
            return "sea6"
        if t < 0.8:
            return "sea5"
        if t < 2.8:
            return "sea4"
        return "sea3"
    g = _shape(inside, shade)
    put(g, 5, 9, "surf")        # the glint
    put(g, 5, 10, "surf")
    return _inked(g)


NEED_REST = _moon()
NEED_THIRST = _drop()


# --------------------------------------------------------- the tide dial --
#
# The colony's prediction of the tide, once they have learned the sea
# a dial whose upper half is water and lower half sand, so "up"
# already means high, with the needle turning clockwise from the bottom
# (0 low, 4 high). RISING the needle is surf, the flood edge's white, the
# tide's danger; FALLING it is ink, so rising and falling at one height
# never look alike.

def tide_gauge(phase):
    g = canvas()
    cx = cy = 7.5
    for y in range(T):
        for x in range(T):
            d = math.hypot(x - cx, y - cy)
            if d > 7.6:
                continue
            if d > 6.4:
                g[y][x] = "ink"
            elif d > 5.4:
                # the rim, lit top-left
                g[y][x] = "stone4" if (x - cx) + (y - cy) < 0 else "stone2"
            elif y < 7:
                g[y][x] = "sea4" if y > 2 else "sea5"
            elif y == 7:
                g[y][x] = "sea6"        # the waterline
            else:
                g[y][x] = "sand2" if y < 12 else "sand1"
    ang = math.radians(phase * 45)
    dx, dy = -math.sin(ang), math.cos(ang)
    col = "surf" if 1 <= phase <= 3 else "ink"
    for step in range(0, 11):
        rr = step * 0.5
        for ox, oy in ((0, 0), (1, 0), (0, 1), (1, 1)):
            px = int(math.floor(7 + ox + dx * rr))
            py = int(math.floor(7 + oy + dy * rr))
            if rr <= 5.0:
                g[py][px] = col
    for ox, oy in ((7, 7), (8, 7), (7, 8), (8, 8)):
        g[oy][ox] = "stone5"
    return g


# ------------------------------------------------------ the edge arrows --
#
# Toward a colonist shouting off screen: bone like the shout bubble it points
# back to, the lower half a step down, ink round it so it reads on any ground.

EDGE_ARROW_R = art([
    "................",
    "................",
    "...KK...........",
    "...KWKK.........",
    "...KWWWKK.......",
    "...KWWWWWKK.....",
    "...KWWWWWWWKK...",
    "...KWWWWWWWWWK..",
    "...KppppppppPK..",
    "...KpppppppKK...",
    "...KpppppKK.....",
    "...KpppKK.......",
    "...KpKK.........",
    "...KK...........",
    "................",
    "................",
], {"K": "ink", "W": "bone", "p": "stone5", "P": "stone3"})


def _rot(g, k):
    for _ in range(k):
        g = [[g[T - 1 - x][y] for x in range(T)] for y in range(T)]
    return g


# ------------------------------------------------------- the title's shore --
#
# The strip of coast under the title: dry sand (the ground family's own
# texture), then this tile -- the damp band, the surf's broken white line on
# the flood edge, the shallows -- then the open sea's family. Two variants so
# the surf does not repeat cell to cell.

def title_shore(v):
    sand = groundart.texture("SAND", v)
    sea = groundart.texture("SEA", v)
    g = canvas()
    for x in range(T):
        # the edge wobbles, a pixel either way, never a ruled line
        w = int(round(math.sin((x + v * 5) * 0.8) * 0.9 +
                      math.sin((x * 2.3 + v * 3) * 0.6) * 0.6))
        damp, surf = 4 + w, 7 + w
        for y in range(T):
            if y < damp:
                c = sand[y][x]
            elif y < surf:
                c = "mud3" if y < surf - 1 else "mud2"
            elif y == surf:
                c = "surf" if (x * 7 + v * 3) % 11 else "sea6"
            elif y == surf + 1:
                c = "sea6" if (x * 5 + v) % 4 == 0 else "sea4"
            elif y < 12:
                c = "sea4" if (x + y * 3 + v) % 9 else "sea5"
            elif y < 14:
                c = "sea3"
            else:
                c = sea[y][x] if sea[y][x] != "sea1" else "sea2"
            g[y][x] = c
    return g


# ------------------------------------------------------------- the list --

def sprites():
    """(NAME, rows) in pack2bin's groups; rows are groundart.LEGEND letters."""
    check()
    out = [("EDGE_ARROW_R", EDGE_ARROW_R),
           ("EDGE_ARROW_D", _rot(EDGE_ARROW_R, 1)),
           ("EDGE_ARROW_L", _rot(EDGE_ARROW_R, 2)),
           ("EDGE_ARROW_U", _rot(EDGE_ARROW_R, 3))]
    out += [(f"TIDE_GAUGE_{k}", tide_gauge(k)) for k in range(8)]
    out += [("NEED_HUNGER", NEED_HUNGER), ("NEED_WARMTH", NEED_WARMTH),
            ("NEED_REST", NEED_REST), ("NEED_THIRST", NEED_THIRST)]
    out += [(f"TITLE_SHORE_{'AB'[v]}", title_shore(v)) for v in range(2)]
    for name, g in out:
        assert len(g) == T and all(len(r) == T for r in g), name
        n = len({c for r in g for c in r if c is not None})
        assert n <= 16, (name, n)
    return [(n, groundart._rows(g)) for n, g in out]


def ui_defines():
    """(NAME, argb, palette name) for sprite_ids.h."""
    check()
    return [(k, 0xFF000000 | PAL[v], v) for k, v in UI.items()]


if __name__ == "__main__":
    import sys
    from PIL import Image
    z, gap = 4, 8
    sp = [(n, [[groundart.LEGEND[ch] if ch != "." else None for ch in r]
               for r in rows]) for n, rows in sprites()]
    cols = 8
    rows_n = (len(sp) + cols - 1) // cols
    cell = T * z + gap
    im = Image.new("RGB", (cols * cell + gap, rows_n * cell + gap + 120),
                   tuple((PAL["sea0"] >> s) & 255 for s in (16, 8, 0)))
    for i, (_n, g) in enumerate(sp):
        ox, oy = gap + (i % cols) * cell, gap + (i // cols) * cell
        for y, r in enumerate(g):
            for x, c in enumerate(r):
                if c:
                    v = PAL[c]
                    im.paste(((v >> 16) & 255, (v >> 8) & 255, v & 255),
                             (ox + x * z, oy + y * z, ox + x * z + z, oy + y * z + z))
    y0 = rows_n * cell + gap
    for i, (k, _argb, v) in enumerate(ui_defines()):
        c = PAL[v]
        x = gap + (i % 24) * 22
        y = y0 + (i // 24) * 22
        im.paste(((c >> 16) & 255, (c >> 8) & 255, c & 255), (x, y, x + 18, y + 18))
    im.save(sys.argv[1] if len(sys.argv) > 1 else "ui.png")
    for t, g in TEXT_PAIRS:
        print(f"{t:10} on {g:12} {contrast(t, g):4.1f}:1")
