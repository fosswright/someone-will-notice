#!/usr/bin/env python3
"""art_mock -- the art-style proposal: palette, sample tiles, mock scene.

    tools/art_mock.py OUTDIR     writes palette.png, mock-new.png,
                                 mock-compare.png (current | new), mock-gray.png

Every sample sprite below is drawn by hand as a pixel array against the
master palette in the style guide. Nothing is recoloured Kenney. The
current-look half of the comparison is drawn from assets/sprites16.bin with
tools/atlas_view.py, the same 14x10 scene, so the two halves line up cell for
cell. Nothing in the game reads this file. Needs Pillow.
"""
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
T, Z = 16, 3

# ------------------------------------------------------------ the palette --
# Ramps run dark to light. Hue drifts warmer as each ramp brightens, so shadow
# is cool and light is warm without adding colours.
RAMPS = [
    ("ink",   [("ink", 0x1C1A20)]),
    ("stone", [("stone0", 0x2E2F33), ("stone1", 0x45474A), ("stone2", 0x5F615F),
               ("stone3", 0x7E7F79), ("stone4", 0xA09E94), ("stone5", 0xC4BFB0),
               ("bone", 0xE2DCCB)]),
    ("sand",  [("sand0", 0x7A6B52), ("sand1", 0x9A8A6A), ("sand2", 0xB8A783),
               ("sand3", 0xCFC19C), ("sand4", 0xE0D5B4)]),
    ("mud",   [("mud0", 0x3F3A33), ("mud1", 0x544D42), ("mud2", 0x6B6353),
               ("mud3", 0x847B66)]),
    ("sea",   [("sea0", 0x1F2E31), ("sea1", 0x2D4244), ("sea2", 0x3F5856),
               ("sea3", 0x557069), ("sea4", 0x6F8A80), ("sea5", 0x93A89C),
               ("sea6", 0xB9C7BB)]),
    ("green", [("green0", 0x27301F), ("green1", 0x3A4630), ("green2", 0x525F3F),
               ("green3", 0x6D7850), ("green4", 0x8C9263), ("green5", 0xAEAB7C)]),
    ("wood",  [("wood0", 0x3A2C22), ("wood1", 0x54402F), ("wood2", 0x73593F),
               ("wood3", 0x947553), ("wood4", 0xB39A74)]),
    ("skinA", [("skinA0", 0x9A6E55), ("skinA1", 0xC4987A), ("skinA2", 0xE3BF9E)]),
    ("skinB", [("skinB0", 0x62402D), ("skinB1", 0x8A5C40), ("skinB2", 0xB07E5A)]),
    ("skinC", [("skinC0", 0x3B241A), ("skinC1", 0x573626), ("skinC2", 0x7A5039)]),
    ("ochre", [("ochre0", 0x6E5A36), ("ochre1", 0x957B4B), ("ochre2", 0xB89D66)]),
    ("rust",  [("rust0", 0x5A3128), ("rust1", 0x7E4A3A), ("rust2", 0xA06A52)]),
    ("slate", [("slate0", 0x313B45), ("slate1", 0x475563), ("slate2", 0x66757F)]),
    ("fire",  [("fire0", 0x8E2413), ("fire1", 0xD2441C), ("fire2", 0xF28A2B),
               ("fire3", 0xFCD36A), ("fire4", 0xFFF4CF)]),
    ("signal", [("blood", 0xA01C1C), ("surf", 0xF7F6EE), ("found", 0xE8B83C)]),
]
PAL = {n: ((c >> 16) & 255, (c >> 8) & 255, c & 255) for _, r in RAMPS for n, c in r}
RAMP_OF = {n: (rn, i) for rn, r in RAMPS for i, (n, _) in enumerate(r)}


def step(name, d):
    """The colour d steps along its own ramp (clamped): shade and light."""
    rn, i = RAMP_OF[name]
    r = dict(RAMPS)[rn]
    return r[max(0, min(len(r) - 1, i + d))][0]


def lstar(rgb):
    def lin(v):
        v /= 255
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4
    y = 0.2126 * lin(rgb[0]) + 0.7152 * lin(rgb[1]) + 0.0722 * lin(rgb[2])
    return 116 * (y ** (1 / 3)) - 16 if y > 0.008856 else 903.3 * y


# --------------------------------------------------------------- sprites --
# A sprite is rows of characters plus a legend; ' ' is transparent. Short rows
# pad right, short sprites pad at the top (base-anchored, like main.c).

class Spr:
    def __init__(self, rows, legend, w=16, h=None):
        h = h or max(16, len(rows) + (-len(rows)) % 16)
        assert len(legend) <= 16, "a sprite uses at most 16 colours"
        for r in rows:
            assert len(r) <= w, (r, w)
        rows = [" " * w] * (h - len(rows)) + [r.ljust(w) for r in rows]
        self.w, self.h = w, h
        self.px = [[None if ch == " " else legend[ch] for ch in r] for r in rows]


def tex(rows, legend):
    s = Spr(rows, legend)
    assert all(v is not None for r in s.px for v in r), "ground tiles are solid"
    return s


SAND = tex([
    "................", "..........:.....", "......,.........", "................",
    "..:.....''''....", "................", "..........,.....", ",...............",
    "................", "...''''.....:...", "................", ".......,........",
    "..:.............", "..........''''..", ".....o..........", "................",
], {".": "sand2", ",": "sand3", ":": "sand1", "'": "sand1", "o": "bone"})

GRASS = tex([
    "..,..g.....:....", "....gG.g.,......", ".:..G.gG....g...", "...hG.G....gG.,.",
    "..,G..h...gG.G..", "......G...G..h..", ".g..:....,h.....", "gG.........g.,:.",
    "G.h.,....gG..G..", "..G.......G.hG..", ".:..g...,.h..G..", "...gG.....:.....",
    ".g.G.G...g....g.", "..G..h..gG..,gG.", ".......hG....G.h", "....,....G......",
], {".": "sand2", ",": "sand3", ":": "sand1", "g": "green5", "G": "green4",
    "h": "green3"})

DAMP = tex([
    "==-==========:==", "=======-========", "==:=====-===-===", "======:=========",
    "=-=========:==-=", "=======-========", "===:===========-", "-=========:=====",
    "=====-==========", "==========-===:=", "=-===:==========", "=======-===-====",
    "===:=========:==", "=======-========", "==-======:===-==", "=========-======",
], {"=": "mud3", "-": "sand1", ":": "mud2"})

WET = tex([
    "===~~~~=========", "=:========-=====", "========~~~~~===", "==-====:========",
    "~~=============~", "======-====:====", "=====~~~~~======", "=:============-=",
    "==========~~~===", "===-===:========", "~~~~============", "========-==:====",
    "=:======~~~~~~==", "=====-==========", "===========~~===", "==~~~====:======",
], {"=": "mud2", "~": "sea5", "-": "mud3", ":": "mud1"})

SHALLOW = tex([
    "================", "===--===========", "=========--=====", "================",
    "=====:======--==", "=--=============", "=======--=======", "================",
    "==:========--===", "====--==========", "================", "=========--=:===",
    "=--=============", "======--========", "=============--=", "===:============",
], {"=": "sea4", "-": "sea5", ":": "sea3"})

MID = tex([
    "================", "=====--=========", "==========--====", "=:==============",
    "=--=========--==", "================", "=======--===:===", "================",
    "===--===========", "===========--===", "=====:==========", "=--=============",
    "=========--=====", "================", "====--======:===", "=============--=",
], {"=": "sea3", "-": "sea4", ":": "sea2"})

CREEK = tex([
    "====-=====-=====", "====-====:-=====", "=====-=====-====", "=====-=====-====",
    "====-=====-=====", "====-==:==-=====", "=====-=====-====", "=====-=====-====",
    "====-=====-===:=", "====-=====-=====", "=:===-=====-====", "=====-=====-====",
    "====-=====-=====", "====-=====-=====", "=====-==:==-====", "=====-=====-====",
], {"=": "sea3", "-": "sea4", ":": "mud2"})

# how far a land tile's edge bites into its lower neighbour, per pixel along it
PROFILE = [3, 4, 4, 5, 5, 4, 3, 3, 2, 2, 3, 4, 4, 3, 2, 3]

TREE = Spr([
    "             KKKKK",
    "        KKKKK5544KK   KKK",
    "      KK5544443333K KK44K",
    "     K554444433332KK44332K",
    "    K54444333333322K4333K",
    "     KK33333322222KK3322K",
    "   KKK4KK2222211KK33221K",
    "  K5544443KK111KKK22111K",
    " K54444333322KKK2222KKK",
    " K44433333222211K11K",
    "  K33322222211KKuKK",
    "   KK22211KKK  KtK",
    "     KKKKK    KuK",
    "             KutK",
    "            KutK",
    "           KuttK",
    "           KutK",
    "          KuttK",
    "          KutK",
    "          KuttK",
    "         KuuttK",
    "         KuttK",
    "         KuttK",
    "        KuuttKK",
    "      KKuuttttKK",
    "      KKKKKKKKK",
], {"K": "green0", "1": "green1", "2": "green2", "3": "green3", "4": "green4",
    "5": "green5", "t": "wood0", "u": "wood2"}, w=32, h=32)

REEDS = Spr([
    "       H",
    "   H   hH   H",
    "   hH  hh  Hh",
    "   hh  h4  hh",
    "   h4  4  4h  H",
    "    4  3  3  Hh",
    "    3  3  3  h4",
    " 4  3 43  3  4",
    " 3  34 3 43 3",
    " 3  3 43 3 43",
    "  3 3 3  3 3 4",
    "  3 23 3 3 2 3",
    "  2 2 32 2 2 3",
    "  22 2 2 22 23",
    "   2 2 2 2 22",
    "   21 2 2 2 2",
    "   12 1212 21",
    "    1212121 1",
    "    K1111111K",
    "     KKKKKKK",
], {"1": "green1", "2": "green2", "3": "green3", "4": "green4", "h": "wood1",
    "H": "wood3", "K": "green0"}, h=32)

ROCK = Spr([
    "     s444s",
    "   s4455443s",
    "  s44554433322",
    "  3455434333221",
    " s3445ggg433221",
    " s34444g4332211",
    " s33444433221111",
    " K23333332222111K",
    " K22323222221111K",
    "  K222222211111K",
    "   KKKKKKKKKKKK",
], {"K": "ink", "s": "stone3", "1": "stone1", "2": "stone2", "3": "stone3",
    "4": "stone4", "5": "stone5", "g": "green4"}, w=17)

FIRE = Spr([
    "       Y",
    "      YY  Y",
    "     YyfY Y",
    "    fYyyYff",
    "   Ff fyyfFf",
    "   FffYyyYfF",
    "  FfYyyyyYfFF",
    "  KFfYyyyfFwK",
    " tsFwWfYfWwFst",
    " sSKwwWFWwwKSs",
    " tsSKKwwwKKSss",
    "  sSSsKKKsSSs",
    "   KSsSSsSSK",
    "    KKKKKKK",
], {"K": "ink", "s": "stone3", "S": "stone2", "t": "stone4", "w": "wood0",
    "W": "wood2", "F": "fire1", "f": "fire2", "Y": "fire3", "y": "fire4"})

TENT = Spr([
    "              pp",
    "              Kp",
    "             KaAK",
    "            KaaABK",
    "           KaaaABBK",
    "          KaaeeABBBK",
    "         KaaaeeABBBBK",
    "        KaaaaaaABBBBBK",
    "       KaaaAaaaABBBBBBK",
    "      KaaaaaaaaABBBoBBBK",
    "     KaaaaAaaaaABBooBBBBK",
    "    KaaaaaaaaaaABoooBBBBBK",
    "   KaaeeaAaaaaaABooooBBBBBK",
    "  KaaaeeaaaaaaaABoooooBBBBBK",
    " KaaaaaaaAaaaaaABooooooBBBBBK",
    " KKKKKKKKKKKKKKKKKKKKKKKKKKKK",
], {"K": "ink", "a": "ochre2", "A": "ochre1", "B": "ochre0", "o": "mud0",
    "e": "rust1", "p": "wood1"}, w=32)

LOG = Spr([
    "  KKKKKKKKKKK",
    " KwWWWWWWWWWwK",
    " KbwwwwwwwwwbK",
    "  KKKKKKKKKKK",
], {"K": "ink", "w": "wood1", "W": "wood3", "b": "wood2"})

WRACK = Spr([
    "                ",
    "  gg   w     gg ",
    " gwgg gww  ggw  ",
    "   gwgg  ggw    ",
], {"g": "green1", "w": "wood2"})

FOUND = Spr([
    "     y",
    "    KfK",
    "   KffoK",
    "    KoK",
], {"K": "ink", "f": "found", "o": "ochre1", "y": "fire4"})

# people: a full dark outline, head big, 20 px tall in a 16x32 box
LEADER = Spr([
    "            S",
    "     KKKK   S",
    "    KHHhhK  S",
    "   KHhhhhhK S",
    "   KhppppqK S",
    "   KpKppKqK S",
    "   KppppqQK S",
    "    KqqQQK  S",
    "   KvcccCUK S",
    "  KvvuccCuUKpK",
    "  KvuuuuuuUKpK",
    "  KpKuuuuUKKS",
    "   KKvuuuUK S",
    "    KvuuuUK S",
    "    KvuuuUK S",
    "   KvuuuuuUKS",
    "   KvuuUuuUKS",
    "   KKuuKuuUKS",
    "    KbbKbbK S",
    "    KKK KKK S",
], {"K": "ink", "h": "wood1", "H": "wood2", "p": "skinA2", "q": "skinA1",
    "Q": "skinA0", "u": "slate1", "U": "slate0", "v": "slate2", "c": "ochre2",
    "C": "ochre1", "b": "wood0", "S": "wood1"}, h=32)

SITTER = Spr([
    "     KKKK",
    "    KhhhhK",
    "   KphhhhhK",
    "   KKpphhhK",
    "    KpppqK",
    "     KqQK",
    "    KfeeeEK",
    "  KKpfeeeEK",
    " KqpKKeeeEK",
    "  KK KeeEEK",
    "   KKccccCK",
    "  KcccccccCK",
    "  KbKKKKKKKK",
    "  KbK",
    "  KKK",
], {"K": "ink", "h": "skinC0", "p": "skinB2", "q": "skinB1", "Q": "skinB0",
    "f": "rust2", "e": "rust1", "E": "rust0", "c": "ochre1", "C": "ochre0",
    "b": "wood0"}, h=32)

DIGGER = Spr([
    "       KKKK",
    "      KhhhhK",
    "     KphhhhhK",
    "     KKpphhhK",
    "      KppqhK",
    "   K KlllllLK",
    "  KpKllllllLLK",
    "  KpplllllllLK",
    "  SKKKlllllLLK",
    "  S   KllllLLK",
    " S    KuuuuuUK",
    " S   KuuuUuuUK",
    " S   KuuK KuUK",
    "S    KuK   KuK",
    "S    KbK   KbK",
    "BB  KbbK  KbbK",
    "BBK KKK   KKK",
], {"K": "ink", "h": "ochre1", "p": "skinA2", "q": "skinA1", "l": "stone5", "L": "stone4",
    "u": "slate1", "U": "slate0", "b": "wood0", "S": "wood2", "B": "stone3"}, h=32)

# ----------------------------------------------------------------- scene --
# G grass  D dry sand  P damp  W wet (just uncovered)  S shallow  M mid
# C creek. One 14x10 cell view: 640x480 at 3x.
GROUND = [
    "GGGGDDDCDDDDDD",
    "GGGDDDCCDDDDDD",
    "GGDDDDCDDDDDDD",
    "GDDDDDCCDDDDDD",
    "DDDDDDDCDDDDDD",
    "PPPPPPPCCPPPPP",
    "PPWWPPPPCPWWPP",
    "WWWSWWWCCWWSWW",
    "SSSSSSSSSSSSSS",
    "MMMMMMMMMMMMMM",
]
GW, GH = 14, 10
RANK = {"G": 6, "D": 5, "P": 4, "W": 3, "C": 1, "S": 1, "M": 0}
TEX = {"G": GRASS, "D": SAND, "P": DAMP, "W": WET, "C": CREEK, "S": SHALLOW,
       "M": MID}
WATER = set("CSM")
REEDS_AT = [(5, 2), (6, 4), (8, 1), (8, 3), (6, 5), (6, 0)]
PROPS = [  # (sprite, cell x, bottom cell y, dx, dy)
    (TREE, 1, 3, -8, 0), (TENT, 9, 1, 0, 0), (ROCK, 12, 6, 0, -2),
    (WRACK, 1, 5, 0, -4), (WRACK, 3, 5, 0, -3), (WRACK, 7, 5, 8, -4),
    (WRACK, 10, 5, 0, -3), (FOUND, 4, 5, 2, -3), (LOG, 12, 3, 0, 1),
]
FIRE_AT = (11, 3)
PEOPLE = [(LEADER, 10, 4, 0), (SITTER, 12, 3, -2), (DIGGER, 9, 6, 0)]


def ground_class(x, y):
    """Per-pixel class: a higher-ranked neighbour bites in along PROFILE."""
    cx, cy = x // T, y // T
    px, py = x % T, y % T
    g = GROUND[min(cy, GH - 1)][min(cx, GW - 1)]
    best = g
    for dx, dy, dist, along in ((0, -1, py, px), (0, 1, T - 1 - py, 15 - px),
                                (-1, 0, px, 15 - py), (1, 0, T - 1 - px, py)):
        nx, ny = cx + dx, cy + dy
        if 0 <= nx < GW and 0 <= ny < GH:
            n = GROUND[ny][nx]
            prof = PROFILE[(along + 5 * (nx + ny)) % 16]
            if RANK[n] > RANK[best] and dist < prof:
                best = n
    return best


def draw_new():
    W, H = GW * T, GH * T
    cls = [[ground_class(x, y) for x in range(W)] for y in range(H)]
    im = [[PAL[TEX[cls[y][x]].px[y % T][x % T]] for x in range(W)] for y in range(H)]
    names = [[TEX[cls[y][x]].px[y % T][x % T] for x in range(W)] for y in range(H)]

    def setn(x, y, n):
        if 0 <= x < W and 0 <= y < H:
            names[y][x] = n
            im[y][x] = PAL[n]

    # edges: a dark wet lip on the land, foam on the water. The sea's flood
    # edge is the brightest white in the scene (the tide's danger); a creek's
    # edge is quiet.
    for y in range(H):
        for x in range(W):
            c = cls[y][x]
            nb = [cls[y + dy][x + dx] for dx, dy in ((0, -1), (1, 0), (-1, 0), (0, 1))
                  if 0 <= x + dx < W and 0 <= y + dy < H]
            if c not in WATER and any(n in WATER for n in nb):
                setn(x, y, "mud1")
            elif c in WATER and any(n not in WATER for n in nb):
                if c == "C":
                    setn(x, y, "sea5")
                else:
                    setn(x, y, "surf" if (x * 7 + y) % 5 else "sea6")
    # firelight: ground near the fire lifts one step up its ramp, dithered out
    fx, fy = FIRE_AT[0] * T + 8, FIRE_AT[1] * T + 10
    for y in range(H):
        for x in range(W):
            d2 = (x - fx) ** 2 + ((y - fy) * 1.3) ** 2
            if d2 < 15 ** 2 or (d2 < 22 ** 2 and (x + y) % 2 == 0):
                setn(x, y, step(names[y][x], 1))

    def blit(s, x0, y0, shadow=False):
        if shadow:  # contact shadow: an oval one step down the ground ramp
            for yy in range(-1, 2):
                for xx in range(-5, 6):
                    if (xx / 5.5) ** 2 + yy ** 2 <= 1.0:
                        x, y = x0 + 8 + xx, y0 + s.h - 1 + yy
                        if 0 <= x < W and 0 <= y < H:
                            setn(x, y, step(names[y][x], -1))
        for j in range(s.h):
            for i in range(s.w):
                n = s.px[j][i]
                if n is not None:
                    setn(x0 + i, y0 + j, n)

    order = []
    for s, cx, cy, dx, dy in PROPS:
        order.append((cy, s, cx * T + dx, (cy + 1) * T - s.h + dy, False))
    for cx, cy in REEDS_AT:
        order.append((cy, REEDS, cx * T, (cy + 1) * T - REEDS.h, False))
    order.append((FIRE_AT[1], FIRE, FIRE_AT[0] * T, FIRE_AT[1] * T, False))
    for s, cx, cy, dx in PEOPLE:
        order.append((cy + 0.5, s, cx * T + dx, (cy + 1) * T - s.h, True))
    for _, s, x, y, sh in sorted(order, key=lambda o: o[0]):
        blit(s, x, y, sh)
    out = Image.new("RGB", (W, H))
    out.putdata([p for row in im for p in row])
    used = {n for row in names for n in row}
    return out.resize((W * Z, H * Z), Image.NEAREST).crop((0, 0, 640, 480)), used


def draw_current():
    sys.path.insert(0, HERE)
    import atlas_view as av
    a = av.Atlas(os.path.join(ROOT, "assets", "sprites16.bin"),
                 os.path.join(ROOT, "src", "render", "sprite_ids.h"))
    C = T * Z
    im = Image.new("RGBA", (640, 480), (0, 0, 0, 255))

    def put(name, x, y, wet=0, variant=None, dx=0, dy=0):
        av.blit(im, a.img(name, variant, wet), x * C + dx, y * C + dy, Z)

    wet = {"G": 0, "D": 0, "P": -3, "W": -6, "C": 4, "S": 4, "M": 6}
    for y in range(GH):
        for x in range(GW):
            g = GROUND[y][x]
            put("FLOOR_SAND_CALM_B" if av._h(x, y, 9) & 4 else "FLOOR_SAND_CALM",
                x, y, wet[g])
            if g in WATER:
                put("WATER_GLINT_A" if av._h(x, y) & 1 else "WATER_GLINT_B", x, y)
                for k, (dx, dy) in enumerate(((0, -1), (1, 0), (0, 1), (-1, 0))):
                    nx, ny = x + dx, y + dy
                    if 0 <= nx < GW and 0 <= ny < GH and GROUND[ny][nx] not in WATER:
                        put(f"FOAM_{'NESW'[k]}_A", x, y)
            elif g == "W":
                put("SAND_SHEEN_A", x, y)
            elif g == "G" and av._h(x, y, 3) % 3 == 0:
                put("TUSSOCK", x, y)
    for x in (1, 3, 7, 10):
        put("STRAND_A", x, 5)
    for x, y in REEDS_AT:
        put("REEDS_A_TOP", x, y - 1)
        put("REEDS_A_BOT", x, y)
    for i, part in enumerate(("TOP", "MID", "BOT")):
        put(f"TREE_PINE_{part}", 1, 1 + i)
    put("CAMP_HUT_TL", 9, 0)
    put("CAMP_HUT_TR", 10, 0)
    put("CAMP_HUT_BL", 9, 1)
    put("CAMP_HUT_BR", 10, 1)
    put("CAMP_LOGS", 12, 3)
    put("CAMP_HEARTH", *FIRE_AT)
    put("ROCK_A", 12, 6, -3)
    for who, x, y, var in (("COLONIST_D_STAND", 10, 4, None),
                           ("COLONIST_SIT_L_A", 12, 3, 2),
                           ("COLONIST_SPADE_L_A", 9, 6, 5)):
        put(who + "_TOP", x, y - 1, variant=var)
        put(who + "_BOT", x, y, variant=var)
        if who == "COLONIST_D_STAND":   # the leader's stick, over the figure
            put("STAFF_D_STAND_TOP", x, y - 1)
            put("STAFF_D_STAND_BOT", x, y)
    return im.convert("RGB")


def draw_palette(used):
    sw, lab = 64, 18
    width = 8 * sw + 120
    im = Image.new("RGB", (width, len(RAMPS) * (sw + lab) + 8), (40, 40, 44))
    d = ImageDraw.Draw(im)
    for r, (rn, ramp) in enumerate(RAMPS):
        y = 4 + r * (sw + lab)
        d.text((6, y + sw // 2 - 6), rn, fill=(230, 230, 230))
        for i, (n, c) in enumerate(ramp):
            x = 110 + i * sw
            d.rectangle((x, y, x + sw - 4, y + sw - 4), fill=PAL[n])
            L = lstar(PAL[n])
            ink = (20, 20, 20) if L > 55 else (235, 235, 235)
            d.text((x + 3, y + 3), f"L{L:.0f}", fill=ink)
            d.text((x, y + sw - 2), f"{n}"[:10], fill=(200, 200, 200))
            d.text((x, y + sw + 7), f"#{c:06X}", fill=(150, 150, 150))
    return im


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs", "art")
    os.makedirs(out, exist_ok=True)
    new, used = draw_new()
    new.save(os.path.join(out, "mock-new.png"))
    new.convert("L").convert("RGB").save(os.path.join(out, "mock-gray.png"))
    cur = draw_current()
    both = Image.new("RGB", (1296, 480), (20, 20, 20))
    both.paste(cur, (0, 0))
    both.paste(new, (656, 0))
    both.save(os.path.join(out, "mock-compare.png"))
    draw_palette(used).save(os.path.join(out, "palette.png"))
    print(f"{len(PAL)} colours; {len(used)} in the mock; written to {out}")
    for rn, ramp in RAMPS:
        ls = [lstar(PAL[n]) for n, _ in ramp]
        gaps = [b - a for a, b in zip(ls, ls[1:])]
        print(f"  {rn:7s} L* " + " ".join(f"{v:4.0f}" for v in ls)
              + (f"   min step {min(gaps):.0f}" if gaps else ""))


if __name__ == "__main__":
    main()
