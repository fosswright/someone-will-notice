#!/usr/bin/env python3
"""atlas_view -- look at assets/sprites16.bin the way the game will draw it.

    tools/atlas_view.py proof OUT.png [--from N]   labelled 4x sheet, on sand
    tools/atlas_view.py mock  OUT.png              640x480 scene at 3x
    tools/atlas_view.py flats OUT.png [--zoom 1|3] [--at COL,ROW] [--frame 0|1]
        640x480 of the flats: clay beds, pits, reeds by a creek, the flood
        front's foam, the strandline and the hut camp, wet ground tinted
        the way tiles.c tints it
    tools/atlas_view.py chunka OUT.png [--zoom 1|3] [--frame 0|1|2]
        every work animation frame (leader and a colonist, all tools and
        facings), the chunk A food on damp ground, the need icons and the
        lit and cold hearths
    tools/atlas_view.py people OUT.png [--night N]
        the people check: the leader and all eight colonist looks, standing,
        working and sitting, on sand, wet sand, mud, bare rock and wrack, by
        day and at night level N (tiles.c's night tables, default 4)

Names come from src/render/sprite_ids.h, so this reads exactly what pack2bin
built. The mock is a composition, not a screenshot: it places sprites the way
main.c does (48 px cells, figures drawn base-anchored with the top cell above)
so art can be judged together before any code uses it.
Colonist colours go through the same look remap as tiles.c: the LOOK_SLOT_IDX
and LOOK_TABLE pack2bin writes into sprite_ids.h. Needs Pillow.
"""
import argparse
import math
import os
import re
import struct

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
T = 16
TRANSPARENT = 31

LOOK_VARIANTS = 8
# tiles.c's night_shade, at SPR_NIGHT_LEVELS steps
NIGHT_LEVELS, NIGHT_DARK_MAX, NIGHT_DESAT_MAX = 4, 168, 160


def night_colour(c, lv):
    if lv <= 0:
        return c
    amt = (lv * 256) // NIGHT_LEVELS
    keep = 256 - ((amt * NIGHT_DARK_MAX) >> 8)
    sat = 256 - ((amt * NIGHT_DESAT_MAX) >> 8)
    r, g, b = c
    luma = (r * 54 + g * 183 + b * 19) >> 8
    r, g, b = [(((v * sat) + (luma * (256 - sat))) >> 8) for v in (r, g, b)]
    return tuple((v * keep) >> 8 for v in (r, g, b))


class Atlas:
    def __init__(self, path, ids):
        data = open(path, "rb").read()
        assert data[:4] == b"TW16"
        n, pn = struct.unpack("<HH", data[4:8])
        pal = struct.unpack(f"<{pn}I", data[8:8 + 4 * pn])
        self.pal = [((c >> 16) & 255, (c >> 8) & 255, c & 255) for c in pal]
        base = 8 + 4 * pn
        self.px = [data[base + 256 * i: base + 256 * (i + 1)] for i in range(n)]
        self.names = {}
        text = open(ids).read()
        for line in text.splitlines():
            m = re.match(r"#define SPR_(\w+)\s+(\d+)", line)
            if m and m.group(1) != "COUNT":
                self.names[m.group(1)] = int(m.group(2))
        slots = re.search(r"#define LOOK_SLOT_IDX \{([^}]*)\}", text)
        table = re.search(r"#define LOOK_TABLE \{(.*?)\n\}", text, re.S)
        self.look_slots = [int(v) for v in slots.group(1).split(",")] if slots else []
        self.look_rows = ([[int(v) for v in row.split(",")]
                           for row in re.findall(r"\{([^{}]*)\}", table.group(1))]
                          if table else [])
        self.cache = {}
        # The wet, damp and night ramps are tables pack2bin
        # writes beside the names (tools/groundart.py builds them)
        self.wet_idx = _table(text, "WET_IDX")
        self.damp_idx = _table(text, "DAMP_IDX")
        self.night_rgb = _table(text, "NIGHT_RGB")

    def tint(self, i, wet, night):
        """tiles.c's lookups: the slot a colour becomes wet or damp, then
        its night colour (the older colours by the old rules)."""
        wet = max(-WET_LEVELS, min(WET_LEVELS, wet))
        c = self.pal[i]
        legacy_damp = False
        if wet > 0 and self.wet_idx and i < len(self.wet_idx[0]):
            i = self.wet_idx[wet - 1][i]
            c = self.pal[i]
        elif wet < 0 and self.damp_idx and i < len(self.damp_idx[0]):
            j = self.damp_idx[-wet - 1][i]
            if j == 255:
                a = (DAMP_MIX * (-wet)) // WET_LEVELS
                c = tuple((v * (256 - a)) >> 8 for v in c)
                legacy_damp = True
            else:
                i = j
                c = self.pal[i]
        if night <= 0:
            return c
        if not legacy_damp and self.night_rgb and i < len(self.night_rgb[0]) \
                and self.night_rgb[night - 1][i]:
            v = self.night_rgb[night - 1][i]
            return ((v >> 16) & 255, (v >> 8) & 255, v & 255)
        return night_colour(c, night)

    def img(self, name, variant=None, wet=0, night=0):
        key = (name, variant, wet, night)
        if key in self.cache:
            return self.cache[key]
        src = list(range(len(self.pal)))
        if variant is not None and variant < len(self.look_rows):
            for k, slot in enumerate(self.look_slots):
                src[slot] = self.look_rows[variant][k]
        pal = [self.tint(src[i], wet, night) for i in range(len(self.pal))]
        im = Image.new("RGBA", (T, T), (0, 0, 0, 0))
        px = self.px[self.names[name]]
        for i, v in enumerate(px):
            if v != TRANSPARENT:
                im.putpixel((i % T, i // T), pal[v] + (255,))
        self.cache[key] = im
        return im


# tiles.c's levels, and the damp darkening it keeps for the older colours
WET_LEVELS, DAMP_MIX = 6, 96


def _table(text, name):
    m = re.search(r"#define " + name + r" \{(.*?)\n\}", text, re.S)
    if not m:
        return []
    return [[int(v, 0) for v in row.replace("u", "").split(",") if v.strip()]
            for row in re.findall(r"\{([^{}]*)\}", m.group(1))]


def blit(canvas, im, x, y, z):
    canvas.alpha_composite(im.resize((T * z, T * z), Image.NEAREST), (x, y))


def proof(a, out, first):
    """Every sprite from index `first`, 4x, once on dark and once on sand.
    A _TOP/[_MID/]_BOT run is drawn as the one tall sprite it is."""
    byidx = sorted((i, n) for n, i in a.names.items() if i >= first)
    items, done = [], set()
    for i, n in byidx:
        if n in done:
            continue
        if n.endswith("_TOP") and n[:-4] + "_BOT" in a.names:
            stem = n[:-4]
            cells = [n] + [stem + s for s in ("_MID", "_BOT")
                           if stem + s in a.names]
            items.append((i, stem, cells))
            done.update(cells)
        else:
            items.append((i, n, [n]))
    z, per = 4, 8
    cw, ch = 2 * T * z + 16, 3 * T * z + 18
    rows = (len(items) + per - 1) // per
    sand = a.img("FAM_SAND_B0") if "FAM_SAND_B0" in a.names else None
    im = Image.new("RGBA", (per * cw + 8, rows * ch + 8), (48, 48, 52, 255))
    d = ImageDraw.Draw(im)
    for k, (i, label, cells) in enumerate(items):
        x0 = 8 + (k % per) * cw
        y0 = 4 + (k // per) * ch
        for half in (0, 1):
            x = x0 + half * (T * z + 2)
            for j, n in enumerate(cells):
                y = y0 + j * T * z
                if half and sand is not None:
                    blit(im, sand, x, y, z)
                blit(im, a.img(n), x, y, z)
        d.text((x0, y0 + len(cells) * T * z + 2), f"{i} {label}"[:22],
               fill=(230, 230, 230, 255))
    im.save(out)
    print(f"proof: {out} ({len(items)} items from index {first})")


def mock(a, out):
    Z, C = 3, 48
    W, H = 640, 480
    cols, rows = W // C + 1, H // C + 1
    im = Image.new("RGBA", (W, H), (0, 0, 0, 255))

    def put(name, cx, cy, variant=None, dx=0, dy=0, z=Z):
        blit(im, a.img(name, variant), cx * C + dx, cy * C + dy, z)

    def figure(who, d, frame, cx, cy, variant):
        # the leader is a colonist with the stick drawn over (behind, facing R)
        staff = who == "LEADER"
        if staff:
            who = "COLONIST"
        if staff and d == "R":
            put(f"STAFF_{d}_{frame}_TOP", cx, cy - 1)
            put(f"STAFF_{d}_{frame}_BOT", cx, cy)
        put(f"{who}_{d}_{frame}_TOP", cx, cy - 1, variant)
        put(f"{who}_{d}_{frame}_BOT", cx, cy, variant)
        if staff and d != "R":
            put(f"STAFF_{d}_{frame}_TOP", cx, cy - 1)
            put(f"STAFF_{d}_{frame}_BOT", cx, cy)

    for y in range(rows):
        for x in range(cols):
            put(f"FAM_SAND_B{(x * 5 + y * 3) % 4}", x, y)
    # a strip of sea along the bottom
    for x in range(cols):
        put(f"FAM_SEA_B{x % 4}", x, 9)
    # trees: top, mid, base stacked upward
    for (tx, ty), kind in zip(((1, 3), (3, 2), (12, 2)), ("PINE", "BROAD", "SPIRE")):
        put(f"TREE_{kind}_BOT", tx, ty)
        put(f"TREE_{kind}_MID", tx, ty - 1)
        put(f"TREE_{kind}_TOP", tx, ty - 2)
    put("TUSSOCK", 2, 5)
    put("BUSH", 12, 5)
    put("TREE_STUMP", 2, 3)
    put("WOOD_PILE", 4, 5)
    put("STONE_PILE", 5, 5)
    # the camp, 3x3 at (8..10, 1..3) and its blueprint at (8..10, 5..7)
    layout = [["TENT_TL", "TENT_TR", "LOGS"],
              ["TENT_BL", "TENT_BR", "HEARTH_A"],
              ["WATTLE_L", None, "WATTLE_R"]]
    for j, rowl in enumerate(layout):
        for i, piece in enumerate(rowl):
            if piece:
                put("CAMP_" + piece, 8 + i, 1 + j)
                put("CAMP_BP_" + piece, 8 + i, 5 + j)
    # the leader in all four facings, and colonists
    # The leader: a colonist in the base look, the stick over.
    figure("LEADER", "D", "STAND", 3, 7, None)
    figure("LEADER", "U", "WALK_1", 4, 7, None)
    figure("LEADER", "L", "STAND", 5, 7, None)
    figure("LEADER", "R", "WALK_1", 6, 7, None)
    figure("COLONIST", "D", "STAND", 6, 4, 2)
    figure("COLONIST", "R", "WALK_1", 1, 6, 5)
    put("COLONIST_SPADE_D_A_TOP", 12, 6, 6)    # working at the water edge
    put("COLONIST_SPADE_D_A_BOT", 12, 7, 6)
    figure("COLONIST", "L", "STAND", 11, 4, 3)
    put("CARRY_WOOD", 6, 2)          # over the colonist at (6,4)
    put("ZZZ", 1, 4)                 # the stranger at (1,6)
    put("SHOUT", 11, 2)              # the colonist at (11,4)
    put("EDGE_ARROW_R", 12, 3, dx=C - 16 * 2 - 4, z=2)
    put("EDGE_ARROW_U", 6, 0, z=2)
    # tide gauge, top-left, 2x and 3x
    put("TIDE_GAUGE_2", 0, 0, dx=4, dy=4, z=3)
    for k in range(8):
        put(f"TIDE_GAUGE_{k}", 0, 9, dx=4 + k * 34, dy=12, z=2)
    im.convert("RGB").save(out)
    print(f"mock: {out}")


# ------------------------------------------------------------ the flats mock --
#
# A 40x30 scene laid out by rule, not a map from the game: the sea at the
# bottom, the flood front coming up the flats with foam, a creek running
# inland full ahead of it with reeds on its banks, clay beds and pits on the
# flats, the last high's strandline, and the hut camp on the dry ground.
# Ground: '~' sea, 's' shallow, 'w' just uncovered (wet, shining), 'd' damp,
# '.' dry, '#' rock.

FW, FH = 40, 30


def _h(x, y, k=0):
    v = (x * 73856093) ^ (y * 19349663) ^ (k * 83492791)
    return (v ^ (v >> 13)) & 0xFFFF


def flats_scene():
    front = [22 + round(1.4 * math.sin(x * 0.42) + 0.7 * math.sin(x * 1.3 + 1))
             for x in range(FW)]
    g = [["." for _ in range(FW)] for _ in range(FH)]
    for y in range(FH):
        for x in range(FW):
            f = front[x]
            if y >= 26:
                g[y][x] = "~"
            elif y > f:
                g[y][x] = "s"
            elif y >= f - 3:
                g[y][x] = "w"
            elif y >= f - 6:
                g[y][x] = "d"
    creek = {}
    for y in range(9, 27):
        cx = 11 + (1 if y % 6 < 3 else 0)
        creek[y] = cx
        g[y][cx] = "s"
        if y >= 17:
            g[y][cx + 1] = "s"
    for x in range(30, FW):
        for y in range(0, 2 + (x % 3 == 0) + (x > 34)):
            g[y][x] = "#"
    obj = {}

    def put(x, y, *names):
        obj.setdefault((x, y), []).extend(names)

    # the strandline of the last high, just above the damp ground
    for x in range(FW):
        y = 13 + (1 if (x // 4) % 2 else 0)
        if g[y][x] == "." and _h(x, y) % 5:
            put(x, y, "STRAND_A" if _h(x, y, 1) % 2 else "STRAND_B")
    put(5, 14, "WOOD_PILE")          # washed up
    put(33, 13, "REED_PILE")         # washed up
    # clay beds on the flats, some already under the flood
    pits = {(17, 23): "CLAY_PIT", (22, 24): "CLAY_PIT", (24, 20): "CLAY_PIT",
            (20, 19): "CLAY_PIT_SILTING", (21, 19): "CLAY_PIT_SILTING"}
    for y in range(16, 26):
        for x in range(FW):
            inb = (((x - 21) / 7.0) ** 2 + ((y - 21) / 3.2) ** 2 < 1.0 or
                   ((x - 5) / 3.5) ** 2 + ((y - 21) / 2.6) ** 2 < 1.0 or
                   ((x - 32) / 3.0) ** 2 + ((y - 19) / 2.0) ** 2 < 1.0)
            if inb and g[y][x] != "~" and creek.get(y) not in (x, x - 1) \
                    and (x, y) not in pits:
                put(x, y, "CLAY_BED_" + "ABC"[_h(x, y, 2) % 3])
    for (x, y), name in pits.items():
        put(x, y, name)
    # reeds on the creek banks, the springs-only ground
    for y in range(9, 18):
        cx = creek[y]
        for x in (cx - 2, cx - 1, cx + 1, cx + 2):
            if g[y][x] != "s" and _h(x, y, 3) % 4:
                put(x, y, "REEDS_" + "ABC"[_h(x, y, 4) % 3])
    for x, y in ((9, 14), (10, 15), (9, 15)):
        obj.pop((x, y), None)
        put(x, y, "REEDS_CUT")
    # dry ground: trees, grass, the camp and its stockpile
    for x, y in ((2, 4), (5, 2), (8, 6), (15, 3), (19, 5), (35, 6), (38, 9),
                 (3, 9), (17, 8)):
        put(x, y, "TREE")
    for x, y in ((6, 7), (14, 6), (20, 10), (36, 11), (1, 11), (30, 9)):
        put(x, y, "TUSSOCK" if (x + y) % 3 else "BUSH")
    put(37, 3, "QUARRY")
    put(10, 12, "CUT")
    put(23, 21, "DIG")
    put(25, 21, "DIG")
    put(22, 8, "CLAY_PILE")
    put(23, 8, "CLAY_PILE")
    put(22, 9, "REED_PILE")
    put(23, 9, "REED_PILE")
    put(24, 9, "WOOD_PILE")
    put(24, 8, "STONE_PILE")
    camp = (27, 8)
    figs = [("COLONIST", "U", "WALK_1", 19, 15, 2, "CARRY_CLAY"),
            ("COLONIST", "R", "STAND", 14, 11, 5, "CARRY_REED"),
            ("COLONIST_SPADE", "D", "A", 24, 21, 6, None),
            ("COLONIST_SICKLE", "D", "B", 10, 13, 3, None),
            ("COLONIST", "L", "WALK_3", 23, 18, 1, "CARRY_CLAY"),
            ("LEADER", "D", "STAND", 26, 12, None, None)]
    return g, obj, camp, figs


def flats(a, out, zoom, at, frame):
    g, obj, camp, figs = flats_scene()
    W, H = 640, 480
    C = 16 * zoom
    ss = zoom
    im = Image.new("RGBA", (W, H), (12, 12, 12, 255))
    c0, r0 = at
    ncol, nrow = W // C + 1, H // C + 1

    def wet_of(ch):
        return {"~": 6, "s": 4, "w": -6, "d": -3}.get(ch, 0)

    def is_water(x, y):
        return 0 <= x < FW and 0 <= y < FH and g[y][x] in "~s"

    def rock(x, y):
        return 0 <= x < FW and 0 <= y < FH and g[y][x] == "#"

    def put(name, x, y, wet=0, variant=None, dx=0, dy=0, z=None):
        px = (x - c0) * C + dx
        py = (y - r0) * C + dy
        blit(im, a.img(name, variant, wet), px, py, z or ss)

    for y in range(max(0, r0 - 1), min(FH, r0 + nrow + 3)):
        for x in range(max(0, c0), min(FW, c0 + ncol)):
            ch = g[y][x]
            wet = wet_of(ch)
            sand = f"FAM_FLAT_B{_h(x, y, 9) & 3}"
            put(sand, x, y, wet)
            if ch in "~s":
                put("GLINT_A" if (_h(x, y) + frame) & 1 else "GLINT_B", x, y)
            elif ch == "w":
                put("SHEEN_A" if _h(x, y, 5) & 8 else "SHEEN_B", x, y)
            elif ch == "#":
                m = (rock(x, y - 1) | rock(x + 1, y) << 1 | rock(x, y + 1) << 2
                     | rock(x - 1, y) << 3)
                hv = _h(x, y, 6)
                if m == 0:
                    spr = "ROCK_" + "ABC"[hv % 3]
                elif m == 15:
                    spr = ["ROCK_SOLID", "ROCK_SOLID_B", "ROCK_SOLID_C"][hv % 3]
                else:
                    spr = f"ROCK_EDGE_{m}_{'AB'[hv & 1]}"
                put(spr, x, y, wet)
            for name in obj.get((x, y), []):
                if name == "TREE":
                    kind = ["PINE", "SPIRE", "BROAD"][_h(x, y, 7) % 3]
                    for i, part in enumerate(("TOP", "MID", "BOT")):
                        put(f"TREE_{kind}_{part}", x, y - 2 + i)
                elif name.startswith("REEDS_") and name != "REEDS_CUT":
                    put(name + "_TOP", x, y - 1)
                    put(name + "_BOT", x, y)
                elif name in ("TUSSOCK", "BUSH", "REEDS_CUT"):
                    put(name, x, y)
                elif name in ("QUARRY", "CUT", "DIG"):
                    pass        # badges go on top, below
                elif name.startswith("CLAY_PIT") and 0 < wet < WET_LEVELS:
                    put(name, x, y, -WET_LEVELS)   # draw_world: mud stays mud
                else:
                    put(name, x, y, wet)
            # the flood front: foam on each side that faces dry ground
            if ch in "~s":
                for k, (ddx, ddy) in enumerate(((0, -1), (1, 0), (0, 1),
                                                (-1, 0))):
                    nx, ny = x + ddx, y + ddy
                    if 0 <= nx < FW and 0 <= ny < FH and not is_water(nx, ny):
                        for half in (0, 1):
                            put(f"FOAM_E{'NESW'[k]}{half}0{frame}", x, y)
            dc, dr = x - camp[0], y - camp[1]
            if -1 <= dc <= 1 and -1 <= dr <= 1:
                piece = [["TENT_TL", "TENT_TR", "LOGS"],
                         ["TENT_BL", "TENT_BR", "HEARTH_" + "ABC"[frame]],
                         ["WATTLE_L", None, "WATTLE_R"]][dr + 1][dc + 1]
                if piece:
                    put("CAMP_" + piece, x, y, wet)
        for who, d, fr, fx, fy, var, carry in figs:
            if fy == y:
                put(f"{who}_{d}_{fr}_TOP", fx, fy - 1, variant=var)
                put(f"{who}_{d}_{fr}_BOT", fx, fy, variant=var)
                if carry:
                    put(carry, fx, fy - 2)
        if y == camp[1] + 1:
            put("BELL", camp[0], camp[1] + 1)
    # work badges: 16 px at every zoom, top right of the cell
    for (x, y), names in obj.items():
        for name in names:
            if name in ("QUARRY", "CUT", "DIG"):
                put("BADGE_" + name, x, y, dx=C - 16, z=1)
    im.convert("RGB").save(out)
    print(f"flats: {out} ({zoom}x from {at})")


# ------------------------------------------------------- the chunk A mock --
#
# Every work frame, both people, laid out as they would stand at work, on
# the ground they would work on, plus the food and the need icons. Zoom 1 is
# the game's far view (the whole 640x480), zoom 3 a crop of it.

WORK_TOOLS = ("AXE", "PICK", "MALLET", "SPADE", "SICKLE", "RAKE", "HANDS")


def chunka(a, out, zoom, frame):
    W, H = 640, 480
    C = 16 * zoom
    im = Image.new("RGBA", (W, H), (12, 12, 12, 255))
    cols, rows = W // C + 1, H // C + 1

    def put(name, x, y, wet=0, variant=None, dx=0, dy=0, z=None):
        blit(im, a.img(name, variant, wet), x * C + dx, y * C + dy, z or zoom)

    for y in range(rows):
        for x in range(cols):
            wet = -4 if y >= 9 else 0      # the lower flats are damp
            put("FAM_SAND_B1" if _h(x, y, 9) & 4 else "FAM_SAND_B0",
                x, y, wet)
    # The work rows: tool t on scene row 2 + 3 * (t % 3) ..., each tool's 4
    # facings for the leader then a colonist.
    for t, tool in enumerate(WORK_TOOLS):
        bx = 1 + (t % 4) * 10
        by = 2 + (t // 4) * 4
        if zoom == 3:
            bx, by = 1 + (t % 2) * 6, 2 + (t // 2) * 3
            if t >= 2:
                continue
        for k, d in enumerate("DULR"):
            for w, (who, var) in enumerate((("LEADER", None), ("COLONIST", (2 + t) % 8))):
                x = bx + k + (w * 4 if zoom == 1 else 0)
                y = by + (w * 0 if zoom == 1 else w * 3)
                if zoom == 3 and w:
                    y = by + 3
                fr = "ABC"[frame]
                lead = who == "LEADER"
                body = "COLONIST" if lead else who
                if lead and d == "R":
                    put(f"STAFF_{tool}_{d}_{fr}_TOP", x, y - 1)
                    put(f"STAFF_{tool}_{d}_{fr}_BOT", x, y)
                put(f"{body}_{tool}_{d}_{fr}_TOP", x, y - 1, variant=var)
                put(f"{body}_{tool}_{d}_{fr}_BOT", x, y, variant=var)
                if lead and d != "R":
                    put(f"STAFF_{tool}_{d}_{fr}_TOP", x, y - 1)
                    put(f"STAFF_{tool}_{d}_{fr}_BOT", x, y)
    # Food on damp ground, the needs and hearths on dry.
    if zoom == 1:
        for i, n in enumerate(("COCKLE_BED_A", "COCKLE_BED_B", "COCKLE_BED_A",
                               "COCKLE_BED_RAKED", "COCKLE_BED_B")):
            put(n, 2 + i, 11, -4)
            put(n, 2 + i, 12, -4)
        for i, n in enumerate(("SAMPHIRE_A", "SAMPHIRE_B", "SAMPHIRE_A",
                               "SAMPHIRE_PICKED", "SAMPHIRE_B")):
            put(n, 9 + i, 11, -4)
            put(n, 9 + i, 12, -4)
        put("FOOD_PILE", 16, 11, -4)
        put("COLONIST_D_STAND_TOP", 18, 11, variant=4)
        put("COLONIST_D_STAND_BOT", 18, 12, variant=4)
        put("CARRY_FOOD", 18, 10)
        put("CAMP_HEARTH_" + "ABC"[frame], 21, 11)
        put("CAMP_HEARTH_COLD", 23, 11)
        put("TUSSOCK", 25, 11)          # the thing samphire must not look like
        put("CLAY_BED_A", 26, 12, -4)
        for i, n in enumerate(("NEED_HUNGER", "NEED_WARMTH", "NEED_REST")):
            put(n, 0, 0, dx=W - 3 * 34 + i * 34, dy=H - 80, z=2)
            put(n, 0, 0, dx=W - 3 * 18 + i * 18, dy=H - 40, z=1)
    im.convert("RGB").save(out)
    print(f"chunka: {out} ({zoom}x, frame {frame})")


# ----------------------------------------------------------- the people --
#
# Colonists must read as strongly as the leader on every ground. One
# band per ground, by day and then at night; in each, the leader and the
# eight colonist looks standing, then a work frame and a seated one. Grounds
# are the game's own tiles with the game's own tints: dry sand, wet sand
# (under shallow water), mud (sand the water just left), bare rock, wrack.

GROUNDS = (("sand", "FAM_SAND_B0", 0), ("wet", "FAM_FLAT_B0", 4),
           ("mud", "FAM_FLAT_B0", -6), ("rock", "BARE_15_0", 0),
           ("wrack", "WRACK_15_0", 0))


def people(a, out, night_lv):
    Z, C = 3, 48
    cols = 14
    looks = [None] + list(range(LOOK_VARIANTS))
    bands = [(g, n) for n in (0, night_lv) for g in GROUNDS]
    im = Image.new("RGBA", (cols * C, len(bands) * 2 * C + 16), (0, 0, 0, 255))
    d = ImageDraw.Draw(im)
    for bi, ((label, tile, wet), night) in enumerate(bands):
        y0 = bi * 2 * C
        for cy in range(2):
            for cx in range(cols):
                blit(im, a.img(tile, None, wet, night), cx * C, y0 + cy * C, Z)
        figs = []
        for k, v in enumerate(looks):
            figs.append(("COLONIST_D_STAND", v))
        figs += [("COLONIST_PICK_R_A", 3), ("COLONIST_RAKE_D_B", 1),
                 ("COLONIST_SIT_L_A", 4), ("COLONIST_R_WALK_1", None),
                 ("COLONIST_R_WALK_1", 6)]
        for k, (name, v) in enumerate(figs[:cols]):
            blit(im, a.img(name + "_TOP", v, 0, night), k * C, y0, Z)
            blit(im, a.img(name + "_BOT", v, 0, night), k * C, y0 + C, Z)
            if k == 0:   # the leader: the base look, the stick over
                blit(im, a.img("STAFF_D_STAND_TOP", None, 0, night), k * C, y0, Z)
                blit(im, a.img("STAFF_D_STAND_BOT", None, 0, night), k * C, y0 + C, Z)
        d.text((4, y0 + 2), f"{label}{' night' if night else ''}",
               fill=(255, 0, 255, 255))
    im.convert("RGB").save(out)
    print(f"people: {out}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=("proof", "mock", "flats", "chunka", "people"))
    ap.add_argument("out")
    ap.add_argument("--from", dest="first", type=int, default=0)
    ap.add_argument("--zoom", type=int, default=1, choices=(1, 3))
    ap.add_argument("--at", default="0,0", help="top-left cell, COL,ROW")
    ap.add_argument("--frame", type=int, default=0, choices=(0, 1, 2))
    ap.add_argument("--night", type=int, default=4, choices=(1, 2, 3, 4))
    ap.add_argument("--atlas", default=os.path.join(ROOT, "assets", "sprites16.bin"))
    ap.add_argument("--ids", default=os.path.join(ROOT, "src", "render", "sprite_ids.h"))
    a = ap.parse_args()
    atlas = Atlas(a.atlas, a.ids)
    if a.mode == "proof":
        proof(atlas, a.out, a.first)
    elif a.mode == "chunka":
        chunka(atlas, a.out, a.zoom, a.frame)
    elif a.mode == "people":
        people(atlas, a.out, a.night)
    elif a.mode == "flats":
        at = tuple(int(v) for v in a.at.split(","))
        flats(atlas, a.out, a.zoom, at, a.frame)
    else:
        mock(atlas, a.out)


if __name__ == "__main__":
    main()
