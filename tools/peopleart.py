#!/usr/bin/env python3
"""peopleart -- every person in the game, in the house style (imported by pack2bin).

One hand, one legend, one set of parts. Every figure is composed from layers:
a head per facing, an armless torso, legs per stride, two arms drawn as 2-px
limbs from shoulder to hand, and what the hands hold (a
tool, a cockle, water). Each layer is inked on its own and they are stacked
back to front, so an arm crossing the body keeps an ink line between them.

The style: 20 px tall in a 16x32 box, feet on row 31,
head about 7 px; a full ink outline, always; one light, top-left, so the left
of a shape takes the light step and the right the shade; clothes in mid
values so the ink shows on sand and the face and hands show on mud.

Colours are exact members of the master palette (pack2bin.MASTER), named as
in the style guide. A colonist's skin, hair, shirt and trousers are drawn in
the BASE colours below and recoloured per colonist by LOOKS (tiles.c reads the
table pack2bin writes into sprite_ids.h), so the base colours are used by
nothing else a colonist wears or holds.

LEFT IS NOT A PLAIN MIRROR. The leader's staff is its own overlay (STAFF) and every
tool's lead hand is the same hand in both side facings, so what is in front
of the body facing right is behind it facing left: L is composed from the R
pose with its front and back layers swapped, then mirrored.

    python3 tools/peopleart.py OUT.png     # a proof of every frame, no build

Layouts (checked by pack2bin.write_ids):
    walk   SPR_<WHO>_D_STAND_TOP + dir*10 + frame*2 + half
           frame 0 STAND, 1..4 WALK_1..4 = contact, passing, contact, passing
    work   SPR_<WHO>_AXE_D_A_TOP + tool*24 + dir*6 + frame*2 + half
           frame 0 A wind-up, 1 B strike, 2 C settle
    poses  SPR_<WHO>_SIT_D_A_TOP + pose*16 + dir*4 + frame*2 + half
           pose 0..5 = SIT EAT DRINK SHIFT LOOK BREATHE
    sleep  SPR_<WHO>_SLEEP_R_A + side*2 + frame  (one cell)
    body   SPR_COLONIST_BODY_R, _L (one cell, the dead; the staff has none)

WHO is STAFF (the leader's stick, drawn over a colonist) or COLONIST.
"""

import sys

# ------------------------------------------------------------ the palette --
# The style guide's 61 colours, by its names (tools/art_mock.py draws the same
# table for the guide's images).
PALETTE = {
    "ink": 0x1C1A20,
    "stone0": 0x2E2F33, "stone1": 0x45474A, "stone2": 0x5F615F,
    "stone3": 0x7E7F79, "stone4": 0xA09E94, "stone5": 0xC4BFB0,
    "bone": 0xE2DCCB,
    "sand0": 0x7A6B52, "sand1": 0x9A8A6A, "sand2": 0xB8A783,
    "sand3": 0xCFC19C, "sand4": 0xE0D5B4,
    "mud0": 0x3F3A33, "mud1": 0x544D42, "mud2": 0x6B6353, "mud3": 0x847B66,
    "sea0": 0x1F2E31, "sea1": 0x2D4244, "sea2": 0x3F5856, "sea3": 0x557069,
    "sea4": 0x6F8A80, "sea5": 0x93A89C, "sea6": 0xB9C7BB,
    "green0": 0x27301F, "green1": 0x3A4630, "green2": 0x525F3F,
    "green3": 0x6D7850, "green4": 0x8C9263, "green5": 0xAEAB7C,
    "wood0": 0x3A2C22, "wood1": 0x54402F, "wood2": 0x73593F,
    "wood3": 0x947553, "wood4": 0xB39A74,
    "skinA0": 0x9A6E55, "skinA1": 0xC4987A, "skinA2": 0xE3BF9E,
    "skinB0": 0x62402D, "skinB1": 0x8A5C40, "skinB2": 0xB07E5A,
    "skinC0": 0x3B241A, "skinC1": 0x573626, "skinC2": 0x7A5039,
    "ochre0": 0x6E5A36, "ochre1": 0x957B4B, "ochre2": 0xB89D66,
    "rust0": 0x5A3128, "rust1": 0x7E4A3A, "rust2": 0xA06A52,
    "slate0": 0x313B45, "slate1": 0x475563, "slate2": 0x66757F,
    "fire0": 0x8E2413, "fire1": 0xD2441C, "fire2": 0xF28A2B,
    "fire3": 0xFCD36A, "fire4": 0xFFF4CF,
    "blood": 0xA01C1C, "surf": 0xF7F6EE, "found": 0xE8B83C,
}

# One legend for every person. Upper case is the darker step unless noted.
LEGEND = {
    "K": "ink",
    # skin, light to shade (remapped per colonist)
    "s": "skinA2", "S": "skinA1", "z": "skinA0",
    # hair (remapped): shade, light
    "h": "wood1", "H": "wood2",
    # shirt (remapped): light, mid, shade
    "c": "rust2", "C": "rust1", "d": "rust0",
    # trousers (remapped): mid, shade
    "t": "mud2", "T": "mud1",
    # boots
    "b": "wood0",
    # the staff
    "f": "wood2", "F": "wood1",
    # tools: handle, steel mid and light, the mallet's head
    "w": "wood3", "G": "stone3", "m": "stone4", "W": "wood4",
    # what the strike throws: stone chips, sand, cut stalks
    "e": "stone5", "y": "sand3", "R": "green4", "r": "green3",
    # held: a cockle's shell, water in the hands
    "E": "bone", "q": "sea5",
}

# THE LOOK REMAP. A colonist is drawn in the base colours (the LEGEND's
# remapped letters) and each variant maps them onto other palette colours, all
# master members: skin onto one of the guide's three skin ramps, hair onto a
# pair, shirt onto a three-step ramp, trousers onto a pair. Nothing is blended,
# so a colonist can never wear a colour the palette does not have.
LOOK_SLOTS = ("skinA0", "skinA1", "skinA2", "wood1", "wood2",
              "rust0", "rust1", "rust2", "mud1", "mud2")
_SKIN = {"A": ("skinA0", "skinA1", "skinA2"), "B": ("skinB0", "skinB1", "skinB2"),
         "C": ("skinC0", "skinC1", "skinC2")}
_HAIR = {"brown": ("wood1", "wood2"), "black": ("wood0", "wood1"),
         "fair": ("ochre1", "ochre2"), "auburn": ("rust0", "rust1"),
         "grey": ("stone3", "stone4")}
_SHIRT = {"rust": ("rust0", "rust1", "rust2"), "ochre": ("ochre0", "ochre1", "ochre2"),
          "moss": ("green2", "green3", "green4"), "linen": ("stone2", "stone3", "stone4"),
          "sea": ("sea2", "sea3", "sea4"), "hide": ("wood2", "wood3", "wood4")}
_TROUSERS = {"mud": ("mud1", "mud2"), "brown": ("wood1", "wood2"),
             "grey": ("stone1", "stone2"), "ochre": ("ochre0", "ochre1"),
             "moss": ("green1", "green2")}
# Eight people, none sharing a skin-shirt pair.
_LOOK_ROWS = [
    ("A", "brown", "rust", "mud"),        # 0: the base colours
    ("B", "black", "linen", "brown"),
    ("C", "black", "ochre", "grey"),
    ("A", "fair", "moss", "mud"),
    ("B", "grey", "sea", "ochre"),
    ("C", "black", "hide", "grey"),
    ("A", "auburn", "linen", "moss"),
    ("B", "brown", "ochre", "brown"),
]
LOOKS = [_SKIN[k] + _HAIR[h] + _SHIRT[s] + _TROUSERS[t]
         for k, h, s, t in _LOOK_ROWS]

# --------------------------------------------------------------- canvas --

W, H = 24, 32      # a 16-px cell with 4 px spare a side, so paint can be caught
FW, OX = 16, 4
DIRS = "DULR"


def blank():
    return [["."] * W for _ in range(H)]


def paste(dst, rows, ox=0, oy=0):
    for y, line in enumerate(rows):
        for x, ch in enumerate(line):
            X, Y = x + ox, y + oy
            if ch != "." and 0 <= X < W and 0 <= Y < H:
                dst[Y][X] = ch


def put(layer, x, y, ch):
    if 0 <= x < W and 0 <= y < H:
        layer[y][x] = ch


def outline(layer, k="K"):
    """Every hole 4-adjacent to paint becomes ink."""
    out = [r[:] for r in layer]
    for y in range(H):
        for x in range(W):
            if layer[y][x] != ".":
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                nx, ny = x + dx, y + dy
                if 0 <= nx < W and 0 <= ny < H and layer[ny][nx] not in ".K":
                    out[y][x] = k
                    break
    return out


def over(dst, src):
    for y in range(H):
        for x in range(W):
            if src[y][x] != ".":
                dst[y][x] = src[y][x]


def line_pts(p0, p1):
    """Bresenham, inclusive."""
    (x0, y0), (x1, y1) = p0, p1
    pts = []
    dx, dy = abs(x1 - x0), -abs(y1 - y0)
    sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
    err = dx + dy
    while True:
        pts.append((x0, y0))
        if (x0, y0) == (x1, y1):
            break
        e2 = 2 * err
        if e2 >= dy:
            err += dy
            x0 += sx
        if e2 <= dx:
            err += dx
            y0 += sy
    return pts


def mirror(rows):
    return [r[::-1] for r in rows]


# ---------------------------------------------------------------- parts --
#
# Figure coordinates: x 0..15, y 0..31, feet on row 31. A part is (top y,
# rows). Heads span rows 12-18, torsos 19-23, legs 24-31 standing.

HEAD_Y, TORSO_Y, LEGS_Y = 12, 19, 24

COL_HEAD = {
    "D": [
        ".....KKKKKK.....",
        "....KHHHHHhK....",
        "....KHHhhhhK....",
        "....KhsssSSK....",
        "....KsKssKSK....",
        "....KsssSSzK....",
        ".....KSSSzK.....",
    ],
    # bowed toward the viewer: more crown, the face pushed low
    "BOW": [
        ".....KKKKKK.....",
        "....KHHHHHhK....",
        "....KHHhhhhK....",
        "....KHhhhhhK....",
        "....KhsssSSK....",
        "....KsKssKSK....",
        ".....KSSSzK.....",
    ],
    "U": [
        ".....KKKKKK.....",
        "....KHHHHHhK....",
        "....KHHHhhhK....",
        "....KHHhhhhK....",
        "....KHhhhhhK....",
        "....KShhhhzK....",
        ".....KSSzzK.....",
    ],
    "R": [
        ".....KKKKK......",
        "....KHHHHHKK....",
        "....KHHhhhHhK...",
        "....KhhhhsssK...",
        "....KhhhhsKsK...",
        "....KhhhSsssSK..",
        ".....KhSSSzK....",
    ],
}
COL_TORSO = {
    "D": [
        "....KcccCCdK....",
        "....KcccCCdK....",
        "....KccCCCdK....",
        "....KcCCCddK....",
        "....KTTTTTTK....",
    ],
    "U": [
        "....KcccCCdK....",
        "....KccCCCdK....",
        "....KccCCddK....",
        "....KcCCCddK....",
        "....KTTTTTTK....",
    ],
    "R": [
        ".....KccCCK.....",
        ".....KcccCdK....",
        ".....KccCCdK....",
        ".....KcCCddK....",
        ".....KTTTTTK....",
    ],
}
# LEGS, bottom-aligned (the last row is 31). STAND is 8 rows; a contact frame
# is 7 (knees bent, the body a row lower); passing is 8 (head back up).
# A = the screen-left leg forward (D) / the near leg forward (R).
COL_LEGS = {
    ("D", "stand"): [
        "....KttttTTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KbbKKbbK....",
        "...KbbbKKbbbK...",
        "...KKKKKKKKKK...",
    ],
    ("D", "contact_a"): [
        "....KttttTTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KttKKbbK....",
        "....KttKKKKK....",
        "...KbbbK........",
        "...KKKKK........",
    ],
    ("D", "pass_a"): [
        "....KttttTTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KttKKbbK....",
        "....KbbKKbbK....",
        "...KbbbKKKKK....",
        "...KKKKK........",
    ],
    ("D", "contact_b"): [
        "....KttttTTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KbbKKtTK....",
        "....KKKKKtTK....",
        "........KbbbK...",
        "........KKKKK...",
    ],
    ("D", "pass_b"): [
        "....KttttTTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KttKKtTK....",
        "....KbbKKtTK....",
        "....KbbKKbbK....",
        "....KKKKKbbbK...",
        "........KKKKK...",
    ],
    ("D", "braced"): [
        "....KttttTTK....",
        "...KttKKKKtTK...",
        "...KttK..KtTK...",
        "...KttK..KtTK...",
        "...KttK..KtTK...",
        "...KbbK..KbbK...",
        "..KbbbK..KbbbK..",
        "..KKKKK..KKKKK..",
    ],
    ("R", "stand"): [
        ".....KtttTK.....",
        ".....KttTTK.....",
        ".....KttTTK.....",
        ".....KttTTK.....",
        ".....KttTTK.....",
        ".....KbbbbK.....",
        ".....KbbbbbK....",
        ".....KKKKKKK....",
    ],
    ("R", "contact_a"): [
        ".....KtttTK.....",
        "....KTTKttTK....",
        "...KTTK.KttTK...",
        "...KTK...KttK...",
        "..KbbK....KtTK..",
        "..KbbK....KbbbK.",
        "..KKKK....KKKKK.",
    ],
    ("R", "pass_a"): [
        ".....KtttTK.....",
        ".....KttTTK.....",
        ".....KttTTTK....",
        ".....KttKTTK....",
        ".....KttKKbbK...",
        ".....KbbK.KKK...",
        ".....KbbbbK.....",
        ".....KKKKKK.....",
    ],
    ("R", "contact_b"): [
        ".....KtttTK.....",
        "....KttKTTTK....",
        "...KttK.KTTTK...",
        "...KtK...KTTK...",
        "..KbbK....KTTK..",
        "..KbbK....KbbbK.",
        "..KKKK....KKKKK.",
    ],
    ("R", "pass_b"): [
        ".....KtttTK.....",
        ".....KttTTK.....",
        "....KTTttTK.....",
        "....KTTKtTK.....",
        "...KbbKKttK.....",
        "...KKK.KbbK.....",
        ".......KbbbbK...",
        ".......KKKKKK...",
    ],
    ("R", "braced"): [
        ".....KtttTK.....",
        "....KttKttTK....",
        "...KttK.KttTK...",
        "...KtK...KttK...",
        "..KbbK....KtTK..",
        "..KbbK....KbbbK.",
        "..KKKK....KKKKK.",
    ],
    ("R", "crouch"): [
        "....KttttttK....",
        "...KttKKKKttK...",
        "...KtK...KttK...",
        "..KbbK....KtTK..",
        "..KbbK....KbbbK.",
        "..KKKK....KKKKK.",
    ],
}
for _p in ("stand", "contact_a", "pass_a", "contact_b", "pass_b", "braced"):
    COL_LEGS[("U", _p)] = COL_LEGS[("D", _p)]
COL_LEGS[("D", "crouch")] = [
    "...KttttttTTK...",
    "...KttKKKKtTK...",
    "...KttK..KtTK...",
    "..KbbbK..KbbbK..",
    "..KKKKK..KKKKK..",
]
COL_LEGS[("U", "crouch")] = COL_LEGS[("D", "crouch")]

def parts(who):
    return COL_HEAD, COL_TORSO, COL_LEGS


# --------------------------------------------------------------- limbs --
#
# An arm: a 2-px sleeve from shoulder to hand and a 2-px hand of skin. The
# near arm takes the light steps, the far one the shade.
SLEEVE = {("COLONIST", "near"): ("c", "C", "s", "S"),
          ("COLONIST", "far"): ("C", "d", "S", "z")}


def draw_arm(layer, shoulder, hand, who, side):
    sleeve, shade, skin, skin2 = SLEEVE[(who, side)]
    pts = line_pts(shoulder, hand)
    vert = abs(hand[1] - shoulder[1]) >= abs(hand[0] - shoulder[0])
    for x, y in pts[:-1]:
        put(layer, x, y, sleeve)
        if vert:
            put(layer, x + 1, y, shade)
        else:
            put(layer, x, y + 1, shade)
    hx, hy = hand
    put(layer, hx, hy, skin)
    if vert:
        put(layer, hx + 1, hy, skin2)
    else:
        put(layer, hx, hy + 1, skin2)


# ---------------------------------------------------------------- tools --
#
# Head stamps, '@' where the handle meets the head. Orientations:
#   up    head raised, handle below    back  raised behind (side-on wind-up)
#   down  head at the ground, nearer   fwd   at the ground ahead (side-on)
STAMPS = {
    "AXE": {
        "up":   ["GGG@", "mGG@", ".GG."],
        "back": ["GG..", "mGG.", "GG@.", "...@"],
        "down": ["GmG", "G@G"],
        "fwd":  ["@...", ".@G.", ".GmG", "..GG"],
    },
    "PICK": {
        "up":   ["G....", "GmG@G", "....G"],
        "back": ["GG...", ".GG..", "..@..", "..GG.", "...G."],
        "down": ["G.@.G", "GGmGG"],
        "fwd":  ["@..", "G@.", "GmG", "..G"],
    },
    "MALLET": {
        "up":   ["WWWw", "WW@w", "wwww"],
        "back": ["WW..", "WWw.", "wwW@", ".w.."],
        "down": ["WWWw", "w@@w"],
        "fwd":  ["@..", "WWw", "WWw", "www"],
    },
    "SPADE": {
        "up":   [".G.", "GmG", "GmG", ".@."],
        "back": ["GG..", "GmG.", ".GG@"],
        "down": ["GmG", "GmG", ".G."],
        "fwd":  ["@..", ".GG", ".mG", "..G"],
    },
    "SICKLE": {
        "up":   [".GGm", "G...", "G...", ".@.."],
        "back": [".GGm", "G...", "G...", ".@.."],
        "down": ["m....", "G...G", ".GGG@"],
        "fwd":  ["@..", ".@G", "...G", "..GG", ".G.."],
    },
    "RAKE": {
        "up":   ["GGGGG", "G.@.G"],
        "back": ["GG.", "G@.", "G.."],
        "down": ["GGGGG", "G.G.G"],
        "fwd":  ["@..", ".@G", ".GG", ".G.", ".GG"],
    },
    "HANDS": {},
}

# What the strike throws, offset from the tool head, drawn without ink so it
# reads as flying bits and not as an object.
STRIKE_FX = {
    "AXE":    [(-2, -2, "W"), (2, -3, "W"), (3, -1, "W")],
    "PICK":   [(-3, -1, "e"), (-2, -3, "e"), (3, -2, "e"), (2, -4, "e")],
    "MALLET": [(-3, 0, "e"), (4, 0, "e")],
    "SPADE":  [(-2, -2, "y"), (-3, -4, "y"), (2, -3, "y"), (1, -5, "y")],
    "SICKLE": [(-2, -2, "R"), (-3, 0, "R"), (2, -3, "R")],
    "RAKE":   [(-2, -1, "y"), (3, -2, "y"), (0, -3, "y")],
    "HANDS":  [],
}


def stamp_tool(layer, tool, orient, head, butt):
    for x, y in line_pts(butt, head):
        put(layer, x, y, "w")
    art = STAMPS[tool].get(orient)
    if not art:
        return
    ax = ay = 0
    for y, line in enumerate(art):
        if "@" in line:
            ax, ay = line.index("@"), y
            break
    for y, line in enumerate(art):
        for x, ch in enumerate(line):
            if ch != ".":
                put(layer, head[0] - ax + x, head[1] - ay + y,
                    "w" if ch == "@" else ch)


# -------------------------------------------------------------- compose --

SWAP = {"front": "back", "back": "front", "mid": "back"}


def compose(who, d, spec):
    """One 16x32 frame. `spec` is in R coordinates when d is L.

    spec keys:
      head   head key (D U R BOW) -- default the facing
      legs   legs key (stand, contact_a, ..., braced, crouch) or rows
      drop   rows head, torso and shoulders come down (bent knees, sitting)
      bend   rows more for the head (a stoop), with the torso's top
      tilt   side-on: the torso's top shears this many columns forward
      lift   rows the head and shoulders go UP (a breath)
      shift  columns the head and torso move (a weight shift)
      arms   [(shoulder, hand, z, side)]; z front, mid (under the head) or
             back; side near or far
      tool   (tool, butt, head, orient, z)
      staff  (top, bottom, z)
      held   [(x, y, ch)] inked, over the hands
      fx     [(x, y, ch)] no ink, on top
    """
    src = "R" if d == "L" else d
    heads, torsos, legs_t = parts(who)
    drop, bend = spec.get("drop", 0), spec.get("bend", 0)
    tilt, lift, shift = spec.get("tilt", 0), spec.get("lift", 0), spec.get("shift", 0)
    ox = OX
    L = {k: blank() for k in ("tool_back", "staff_back", "arm_back", "legs",
                              "torso", "arm_mid", "head", "tool_front",
                              "staff_front", "arm_front", "held", "fx")}

    def z_of(z):
        return SWAP[z] if d == "L" else z

    legs = spec.get("legs", "stand")
    if isinstance(legs, str):
        legs = legs_t[(src, legs)]
    paste(L["legs"], legs, ox + spec.get("legs_shift", 0), H - len(legs))
    torso = spec.get("torso") or torsos[src]
    n = len(torso)
    for i, row in enumerate(torso):
        dx = (tilt * (n - 1 - i)) // max(n - 1, 1)
        # a breath lifts the chest, not the belt: the last row stays put
        up = lift if i < n - 1 else 0
        paste(L["torso"], [row], ox + dx + shift,
              TORSO_Y + drop + bend + i - up)
        if up and i == n - 2:   # the chest stretches; no gap above the belt
            paste(L["torso"], [row], ox + dx + shift, TORSO_Y + drop + bend + i)
    head = heads[spec.get("head", src)]
    paste(L["head"], head, ox + tilt + shift, HEAD_Y + drop + bend - lift)
    for sh, hand, z, side in spec.get("arms", ()):
        a = blank()
        draw_arm(a, (sh[0] + ox + tilt + shift, sh[1] + drop + bend - lift),
                 (hand[0] + ox + shift, hand[1]), who, side)
        over(L["arm_" + z_of(z)], outline(a))
    if spec.get("tool"):
        tool, butt, hd, orient, z = spec["tool"]
        t = blank()
        stamp_tool(t, tool, orient, (hd[0] + ox, hd[1]), (butt[0] + ox, butt[1]))
        over(L["tool_" + ("front" if z_of(z) == "front" else "back")], outline(t))
    if spec.get("staff"):
        (tx, ty), (bx, by), z = spec["staff"]
        s = blank()
        tx, bx = tx + shift, bx + shift
        pts = line_pts((tx + ox, ty), (bx + ox, by))
        for i, (x, y) in enumerate(pts):
            put(s, x, y, "F" if i >= len(pts) - 1 or y > by - 2 else "f")
        put(s, tx + ox, ty, "f")
        over(L["staff_" + ("front" if z_of(z) == "front" else "back")], outline(s))
    if spec.get("staff_only"):
        out = blank()
        over(out, L["staff_back"])
        over(out, L["staff_front"])
        rows = ["".join(r[OX:OX + FW]) for r in out]
        return mirror(rows) if d == "L" else rows
    if spec.get("held"):
        g = blank()
        for x, y, ch in spec["held"]:
            put(g, x + ox + shift, y, ch)
        L["held"] = outline(g)
    for x, y, ch in spec.get("fx", ()):
        put(L["fx"], x + ox, y, ch)

    out = blank()
    order = ("tool_back", "staff_back", "arm_back", "legs", "torso", "arm_mid",
             "head", "tool_front", "staff_front", "arm_front")
    for k in order:
        over(out, L[k])
    # held things go over the hands but never replace paint with ink
    for y in range(H):
        for x in range(W):
            c = L["held"][y][x]
            if c != "." and (c != "K" or out[y][x] in ".K"):
                out[y][x] = c
    for y in range(H):
        for x in range(W):
            if L["fx"][y][x] != "." and out[y][x] == ".":
                out[y][x] = L["fx"][y][x]
    for y in range(H):
        for x in list(range(OX)) + list(range(OX + FW, W)):
            if out[y][x] not in ".K":
                BAD.append(f"{who} {d} {spec.get('name', '')} x={x - OX} y={y}")
    rows = ["".join(r[OX:OX + FW]) for r in out]
    return relight(mirror(rows)) if d == "L" else rows


# Mirrored, a right-facing figure's lit side ends up on the right. The light
# stays top-left, so cloth and hair swap their light and shade steps back.
# Skin does not: a face in its shade step reads as a darker person.
_RELIGHT = str.maketrans("cdtThH", "dcTtHh")


def relight(rows):
    return [r.translate(_RELIGHT) for r in rows]


BAD = []

# ---------------------------------------------------------------- walk --
#
# Shoulders: D/U the arms hang outside the torso (cols 2-3 and 12-13), side
# on the near arm hangs over the torso's middle.
SH_DL, SH_DR = (2, 19), (12, 19)
SH_R = (7, 19)

WALK = ("stand", "contact_a", "pass_a", "contact_b", "pass_b")
DROP = {"stand": 0, "contact_a": 1, "pass_a": 0, "contact_b": 1, "pass_b": 0}
# Hand heights by phase for the D/U swing: the arm opposite the forward leg
# comes forward (a row lower), the other goes back (a row higher).
SWING_D = {"stand": (23, 23), "contact_a": (22, 24), "pass_a": (23, 23),
           "contact_b": (24, 22), "pass_b": (23, 23)}
SWING_R = {"stand": 7, "contact_a": 4, "pass_a": 7, "contact_b": 10, "pass_b": 7}


def walk_spec(who, d, phase):
    src = "R" if d == "L" else d
    drop = DROP[phase]
    spec = dict(legs=phase, drop=drop, name=phase, grip=True)
    if src in "DU":
        ly, ry = SWING_D[phase]
        ly, ry = ly + drop, ry + drop
        arms = [(SH_DL, (2, ly), "front", "near"), (SH_DR, (12, ry), "front", "far")]
        spec["arms"] = arms
    else:
        hx = SWING_R[phase]
        near = (SH_R, (hx, 23 + drop), "front", "near")
        far = (SH_R, (14 - hx, 22 + drop), "back", "far")
        spec["arms"] = [far, near]
    return spec


# THE STAFF OVERLAY. The leader is a colonist like the rest, marked only by a
# walking stick, so the stick is its own set of tiles drawn over (or, side-on
# facing right, behind) whichever colonist leads. Each tile is made from the
# colonist's own frame, so the stick follows the hand that holds it.
# Walking and the standing idles: held in the far hand (D, R) or the near hand
# (U). Working, seated and kneeling show no stick: those tiles are empty so the
# sheets keep the colonist's layout.
PLANT_X = {"D": 14, "U": 1, "R": 12}


def staff_spec(d, cspec):
    src = "R" if d == "L" else d
    drop = cspec.get("drop", 0)
    arms = cspec.get("arms", ())
    if cspec.get("grip"):
        (_sh, (hx, hy), _z, _side) = arms[1] if src == "D" else arms[0]
        base = 22 + drop
        bx, by = PLANT_X[src], 31
        # side-on the swinging arm is a colonist's own and does not reach the
        # stick, so it stands upright ahead of the body and only bobs
        top = (bx, 8 + drop + ((hy - base) if src != "R" else 0))
    else:
        bx, by = PLANT_X[src], 31
        top = (bx, 12 + drop + cspec.get("bend", 0))
    return dict(top=top, bottom=(bx, by), z="back" if src == "R" else "front")


def staff_rows(d, cspec):
    if not cspec.get("grip"):
        return ["." * FW for _ in range(H)]   # working, seated: no stick
    st = staff_spec(d, cspec)
    spec = dict(staff=(st["top"], st["bottom"], st["z"]), staff_only=True,
                shift=cspec.get("shift", 0))
    return compose("COLONIST", d, spec)


# The staff sheets run in the colonist's own order (pack2bin.write_ids checks
# it), so a frame's staff is the same index into its sheet.
def staff_walk_sprites():
    out = []
    for d in DIRS:
        for k, phase in enumerate(WALK):
            name = "STAND" if k == 0 else f"WALK_{k}"
            out.append((f"STAFF_{d}_{name}", staff_rows(d, walk_spec("COLONIST", d, phase))))
    return out


def staff_work_sprites():
    out = []
    for tool in WORK_TOOLS:
        for d in DIRS:
            for frame in "ABC":
                out.append((f"STAFF_{tool}_{d}_{frame}",
                            staff_rows(d, work_spec("COLONIST", tool, d, frame))))
    return out


def staff_pose_sprites():
    out = []
    for pose in POSE_KINDS:
        for d in DIRS:
            for frame in "AB":
                out.append((f"STAFF_{pose}_{d}_{frame}",
                            staff_rows(d, pose_spec("COLONIST", pose, d, frame))))
    return out


def walk_sprites():
    out = []
    out += staff_walk_sprites()
    for who in ("COLONIST",):
        for d in DIRS:
            for k, phase in enumerate(WALK):
                name = "STAND" if k == 0 else f"WALK_{k}"
                out.append((f"{who}_{d}_{name}", compose(who, d, walk_spec(who, d, phase))))
    return out


# ---------------------------------------------------------------- work --
#
# Per tool family, per facing (D U R), the wind-up (A) and strike (B), in
# figure coordinates. The settle (C) is made from them: part way back from
# the strike toward the wind-up, the body a row less bent. The strike stops
# clear of the bottom two rows, where the work bar is drawn.

WORK_TOOLS = ("AXE", "PICK", "MALLET", "SPADE", "SICKLE", "RAKE", "HANDS")


def _swing():
    return {
        ("D", "A"): dict(legs="braced", arms=[(SH_DL, (2, 24), "front", "near"),
                                              (SH_DR, (13, 8), "front", "far")],
                         tool=((14, 10), (14, 4), "up", "front")),
        ("D", "B"): dict(legs="braced", bend=2, arms=[(SH_DL, (5, 25), "front", "near"),
                                                      (SH_DR, (9, 25), "front", "far")],
                         tool=((8, 23), (8, 28), "down", "front")),
        ("U", "A"): dict(legs="braced", arms=[(SH_DL, (2, 24), "front", "near"),
                                              (SH_DR, (13, 8), "front", "far")],
                         tool=((14, 10), (14, 4), "up", "front")),
        ("U", "B"): dict(legs="braced", bend=2, arms=[(SH_DL, (4, 24), "front", "near"),
                                                      (SH_DR, (11, 23), "front", "far")],
                         tool=((10, 21), (12, 28), "down", "front")),
        ("R", "A"): dict(legs="braced", arms=[(SH_R, (7, 7), "mid", "near")],
                         tool=((9, 8), (3, 5), "back", "back")),
        ("R", "B"): dict(legs="braced", bend=2, tilt=2,
                         arms=[(SH_R, (12, 24), "front", "near")],
                         tool=((9, 22), (12, 28), "fwd", "front")),
    }


def _dig():
    return {
        ("D", "A"): dict(legs="braced", arms=[(SH_DL, (6, 21), "front", "near"),
                                              (SH_DR, (9, 21), "front", "far")],
                         tool=((8, 19), (8, 26), "down", "front")),
        ("D", "B"): dict(legs="braced", bend=2, arms=[(SH_DL, (4, 25), "front", "near"),
                                                      (SH_DR, (11, 23), "front", "far")],
                         tool=((11, 22), (12, 27), "down", "front")),
        ("U", "A"): dict(legs="braced", arms=[(SH_DL, (5, 22), "back", "near"),
                                              (SH_DR, (10, 22), "back", "far")],
                         tool=((8, 17), (8, 20), None, "back")),
        ("U", "B"): dict(legs="braced", bend=2, arms=[(SH_DL, (3, 24), "front", "near"),
                                                      (SH_DR, (12, 23), "front", "far")],
                         tool=((13, 21), (14, 15), "up", "front")),
        ("R", "A"): dict(legs="braced", arms=[(SH_R, (11, 20), "front", "near")],
                         tool=((11, 17), (12, 28), "down", "front")),
        ("R", "B"): dict(legs="crouch", bend=2, tilt=2,
                         arms=[(SH_R, (11, 24), "front", "near")],
                         tool=((8, 22), (13, 26), "fwd", "front")),
    }


def _sweep():
    return {
        ("D", "A"): dict(legs="braced", bend=1, arms=[(SH_DL, (2, 24), "front", "near"),
                                                      (SH_DR, (13, 20), "front", "far")],
                         tool=((13, 21), (13, 17), "up", "front")),
        ("D", "B"): dict(legs="braced", bend=2, arms=[(SH_DL, (3, 24), "front", "near"),
                                                      (SH_DR, (7, 25), "front", "far")],
                         tool=((7, 26), (6, 28), "down", "front")),
        ("U", "A"): dict(legs="braced", bend=1, arms=[(SH_DL, (2, 24), "front", "near"),
                                                      (SH_DR, (13, 20), "front", "far")],
                         tool=((13, 21), (13, 17), "up", "front")),
        ("U", "B"): dict(legs="braced", bend=2, arms=[(SH_DL, (4, 24), "front", "near"),
                                                      (SH_DR, (7, 24), "front", "far")],
                         tool=((8, 23), (11, 27), "down", "front")),
        ("R", "A"): dict(legs="braced", bend=1, arms=[(SH_R, (4, 23), "back", "near")],
                         tool=((4, 24), (2, 20), "back", "back")),
        ("R", "B"): dict(legs="crouch", bend=2, tilt=2,
                         arms=[(SH_R, (12, 24), "front", "near")],
                         tool=((11, 25), (12, 27), "fwd", "front")),
    }


def _rake():
    return {
        ("D", "A"): dict(legs="braced", bend=2, arms=[(SH_DL, (5, 25), "front", "near"),
                                                      (SH_DR, (10, 25), "front", "far")],
                         tool=((8, 23), (7, 28), "down", "front")),
        ("D", "B"): dict(legs="braced", arms=[(SH_DL, (5, 22), "front", "near"),
                                              (SH_DR, (10, 22), "front", "far")],
                         tool=((8, 20), (7, 25), "down", "front")),
        ("U", "A"): dict(legs="braced", bend=2, arms=[(SH_DL, (5, 24), "front", "near"),
                                                      (SH_DR, (10, 24), "front", "far")],
                         tool=((9, 23), (11, 28), "down", "front")),
        ("U", "B"): dict(legs="braced", arms=[(SH_DL, (8, 21), "front", "near"),
                                              (SH_DR, (11, 18), "front", "far")],
                         tool=((8, 22), (12, 11), "up", "front")),
        ("R", "A"): dict(legs="crouch", bend=2, tilt=3, arms=[(SH_R, (13, 23), "front", "near")],
                         tool=((9, 21), (13, 28), "fwd", "front")),
        ("R", "B"): dict(legs="braced", arms=[(SH_R, (9, 23), "front", "near")],
                         tool=((6, 21), (11, 28), "fwd", "front")),
    }


def _stoop():
    return {
        ("D", "A"): dict(legs="crouch", bend=3, arms=[(SH_DL, (5, 28), "front", "near"),
                                                      (SH_DR, (10, 28), "front", "far")]),
        ("D", "B"): dict(legs="crouch", bend=3, arms=[(SH_DL, (4, 28), "front", "near"),
                                                      (SH_DR, (10, 24), "front", "far")],
                         held=[(10, 23, "R"), (11, 22, "r"), (10, 22, "R")]),
        ("U", "A"): dict(legs="crouch", bend=3, arms=[(SH_DL, (3, 27), "front", "near"),
                                                      (SH_DR, (12, 27), "front", "far")]),
        ("U", "B"): dict(legs="crouch", bend=3, arms=[(SH_DL, (3, 27), "front", "near"),
                                                      (SH_DR, (12, 23), "front", "far")],
                         held=[(12, 22, "R"), (13, 21, "r"), (12, 21, "R")]),
        ("R", "A"): dict(legs="crouch", legs_shift=-2, bend=4, tilt=4, shift=-2,
                         arms=[(SH_R, (15, 28), "front", "near")]),
        ("R", "B"): dict(legs="crouch", legs_shift=-2, bend=3, tilt=4, shift=-2,
                         arms=[(SH_R, (15, 24), "front", "near")],
                         held=[(16, 23, "R"), (16, 22, "r")]),
    }


WORK_POSES = {"AXE": _swing(), "PICK": _swing(), "MALLET": _swing(),
              "SPADE": _dig(), "SICKLE": _sweep(), "RAKE": _rake(), "HANDS": _stoop()}


SETTLE_UP = 2   # rows the tool head comes back up in the settle frame


def work_spec(who, tool, d, frame):
    """The pose tables hold tools as (butt, head, orient, z); the spec gets
    (tool, butt, head, orient, z)."""
    src = "R" if d == "L" else d
    a = WORK_POSES[tool][(src, "A")]
    b = WORK_POSES[tool][(src, "B")]
    spec = dict(a if frame == "A" else b)
    if frame == "B":
        head = b["tool"][1] if b.get("tool") else None
        if head is not None:
            spec["fx"] = [(head[0] + dx, head[1] + dy, ch)
                          for dx, dy, ch in STRIKE_FX[tool]
                          if 0 <= head[0] + dx < FW and head[1] + dy < 30]
    elif frame == "C":
        # The settle: the tool comes back up off the ground a little and the
        # body straightens a row, the recoil after the blow.
        spec["bend"] = max(0, b.get("bend", 0) - 1)
        spec["tilt"] = max(0, b.get("tilt", 0) - 1)
        spec["arms"] = [(sh, (h[0], h[1] - SETTLE_UP + 1), z, side)
                        for sh, h, z, side in b["arms"]]
        if b.get("tool"):
            bb, bh, bo, bz = b["tool"]
            spec["tool"] = ((bb[0], bb[1] - SETTLE_UP + 1), (bh[0], bh[1] - SETTLE_UP), bo, bz)
        spec.pop("held", None)
    if spec.get("tool") and tool != "HANDS":
        spec["tool"] = (tool,) + tuple(spec["tool"])
    else:
        spec.pop("tool", None)
    spec["name"] = f"{tool}{frame}"
    return spec


def work_sprites():
    out = []
    out += staff_work_sprites()
    for who in ("COLONIST",):
        for tool in WORK_TOOLS:
            for d in DIRS:
                for frame in "ABC":
                    spec = work_spec(who, tool, d, frame)
                    out.append((f"{who}_{tool}_{d}_{frame}", compose(who, d, spec)))
    return out


# --------------------------------------------------------------- poses --
#
# Seated (at the fire, eating) the upper body comes down SEAT_DROP rows onto a
# lower body drawn cross-legged (D, U) or knees-up (R); kneeling (drinking) it
# comes down KNEEL_DROP. Idle poses are the stand with the weight or the head
# changed, or the breath (shoulders up a row).

POSE_KINDS = ("SIT", "EAT", "DRINK", "SHIFT", "LOOK", "BREATHE")
SEAT_DROP, KNEEL_DROP = 5, 3

SEAT_LOWER = {
    ("COLONIST", "D"): [
        "..KttttttttTTK..",
        ".KttttKbbKttTTK.",
        ".KKKKKKKKKKKKKK.",
    ],
    ("COLONIST", "U"): [
        "..KttttttttTTK..",
        ".KttttttttttTTK.",
        ".KKKKKKKKKKKKKK.",
    ],
    ("COLONIST", "R"): [
        "..........KKK...",
        ".........KttTK..",
        "....KttttttTTK..",
        "....KKKKKKKbbbK.",
        "..........KKKKK.",
    ],
}
KNEEL_LOWER = {
    ("COLONIST", "D"): [
        "....KttKKtTK....",
        "....KttKKtTK....",
        "...KttTKKttTK...",
        "...KKKKKKKKKK...",
    ],
    ("COLONIST", "U"): [
        "....KttKKtTK....",
        "....KttKKtTK....",
        "...KbbKKKKbbK...",
        "...KKKK..KKKK...",
    ],
    ("COLONIST", "R"): [
        ".....KttTK......",
        ".....KttTK......",
        "..KbbbttTK......",
        "..KKKKKKKK......",
    ],
}

# Arms and what is held, per (pose, facing, frame), hands in figure pixels.
SD = SEAT_DROP
SEATED_ARMS = {
    ("SIT", "D", "A"): ([(SH_DL, (2, 28), "front", "near"), (SH_DR, (12, 28), "front", "far")], ()),
    ("SIT", "D", "B"): ([(SH_DL, (5, 26), "front", "near"), (SH_DR, (9, 26), "front", "far")], ()),
    ("SIT", "U", "A"): ([(SH_DL, (2, 28), "front", "near"), (SH_DR, (12, 28), "front", "far")], ()),
    ("SIT", "U", "B"): ([(SH_DL, (1, 25), "front", "near"), (SH_DR, (13, 25), "front", "far")], ()),
    ("SIT", "R", "A"): ([(SH_R, (11, 27), "front", "near")], ()),
    ("SIT", "R", "B"): ([(SH_R, (13, 25), "front", "near")], ()),
    ("EAT", "D", "A"): ([(SH_DL, (2, 28), "front", "near"), (SH_DR, (10, 27), "front", "far")],
                        ((10, 26, "E"), (11, 26, "e"))),
    ("EAT", "D", "B"): ([(SH_DL, (2, 28), "front", "near"), (SH_DR, (9, 23), "front", "far")],
                        ((8, 22, "E"),)),
    ("EAT", "U", "A"): ([(SH_DL, (2, 28), "front", "near"), (SH_DR, (12, 28), "front", "far")], ()),
    ("EAT", "U", "B"): ([(SH_DL, (2, 28), "front", "near"), (SH_DR, (11, 22), "mid", "far")], ()),
    ("EAT", "R", "A"): ([(SH_R, (11, 26), "front", "near")], ((12, 25, "E"), (13, 25, "e"))),
    ("EAT", "R", "B"): ([(SH_R, (11, 22), "front", "near")], ((12, 21, "E"),)),
}
KNEEL_ARMS = {
    ("DRINK", "D", "A"): ([(SH_DL, (5, 29), "front", "near"), (SH_DR, (9, 29), "front", "far")],
                          ((7, 30, "q"), (8, 30, "q"))),
    ("DRINK", "D", "B"): ([(SH_DL, (6, 24), "front", "near"), (SH_DR, (8, 24), "front", "far")],
                          ((7, 23, "q"), (8, 23, "q"))),
    ("DRINK", "U", "A"): ([(SH_DL, (3, 29), "front", "near"), (SH_DR, (11, 29), "front", "far")], ()),
    ("DRINK", "U", "B"): ([(SH_DL, (5, 22), "mid", "near"), (SH_DR, (9, 22), "mid", "far")], ()),
    ("DRINK", "R", "A"): ([(SH_R, (13, 29), "front", "near")], ((14, 30, "q"),)),
    ("DRINK", "R", "B"): ([(SH_R, (11, 23), "front", "near")], ((12, 22, "q"),)),
}
KNEEL_BEND = {("D", "A"): 3, ("U", "A"): 2, ("R", "A"): 2}
KNEEL_TILT = {("R", "A"): 3}


def _seat_torso(who, src):
    return COL_TORSO[src][:4]    # seated or kneeling, the belt is the lower body's


def pose_spec(who, pose, d, frame):
    src = "R" if d == "L" else d
    if pose in ("SIT", "EAT"):
        arms, held = SEATED_ARMS[(pose, src, frame)]
        lower = SEAT_LOWER[(who, src)]
        return dict(legs=lower, drop=SEAT_DROP, torso=_seat_torso(who, src),
                    arms=arms, held=list(held), name=pose + frame)
    if pose == "DRINK":
        arms, held = KNEEL_ARMS[(pose, src, frame)]
        bend = KNEEL_BEND.get((src, frame), 0)
        spec = dict(legs=KNEEL_LOWER[(who, src)], drop=KNEEL_DROP, bend=bend,
                    torso=_seat_torso(who, src), arms=arms, held=list(held),
                    tilt=KNEEL_TILT.get((src, frame), 0), name=pose + frame)
        if src == "D" and bend >= 2:
            spec["head"] = "BOW"
        return spec
    # standing idles, from the walk's stand
    spec = walk_spec(who, d, "stand")
    spec["name"] = pose + frame
    if pose == "BREATHE":
        if frame == "B":
            spec["lift"] = 1
    elif pose == "LOOK":
        if src == "R":
            spec["head"] = "D" if frame == "A" else "U"
        else:
            spec["head"] = "R"
            spec["look_mirror"] = frame == "B"
    else:   # SHIFT: the weight onto one leg, the body over it
        spec["shift"] = -1 if frame == "A" else 1
        if src != "R":
            spec["legs"] = "pass_a" if frame == "A" else "pass_b"
    return spec


def pose_sprites():
    out = []
    out += staff_pose_sprites()
    for who in ("COLONIST",):
        for pose in POSE_KINDS:
            for d in DIRS:
                for frame in "AB":
                    spec = pose_spec(who, pose, d, frame)
                    rows = compose(who, d, spec)
                    if spec.get("look_mirror"):
                        # the head turned the other way: mirror the head rows only
                        rows = _mirror_head(rows, spec)
                    out.append((f"{who}_{pose}_{d}_{frame}", rows))
    return out


def _mirror_head(rows, spec):
    top, n = HEAD_Y + spec.get("drop", 0), len(COL_HEAD["R"])
    out = list(rows)
    for y in range(top, top + n):
        r = rows[y]
        # the head spans cols 4..13 at most; flip it about the figure's centre
        seg = r[3:13]
        out[y] = r[:3] + seg[::-1] + r[13:]
    return out


# ------------------------------------------------------- sleep and the dead --
#
# One cell each, lying on the figure's own tile. Asleep on the side, knees
# drawn up, head right; B is the breath out (the chest a row lower).

COL_SLEEP = [
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "..........KKKK..",
    ".........KHHHhK.",
    "...KKKKKKHHhhhhK",
    "..KcccccKhsssShK",
    ".KccCCCCCKsKsSK.",
    "KtcCCCCddKSSzK..",
    "KttTTTTdSKKKK...",
    "KbbTTTTTKK......",
    ".KKKKKKKK.......",
]
# The stick lies beside a sleeper, under the head's end of the cell.
STAFF_SLEEP = [
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "...........KKKKK",
    "..........KFfffK",
]
# The dead: on the back, arms flung out, nothing moving.
COL_BODY = [
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    ".......KK....KK.",
    "..KKK.KsSK..KHHK",
    ".KbbTKKccCKKhsSK",
    "KbbtTTtcCCCKhKSK",
    "KbbTTTtdCCdKhSzK",
    ".KKTTKKccdKKKKK.",
    "...KK.KsSK......",
    ".......KK.......",
]


def _breathe(rows):
    """The chest a row lower: the body's top outline steps down."""
    out = [list(r) for r in rows]
    top = min(y for y, r in enumerate(rows) if any(c in "cC" for c in r)) - 1
    for x in range(len(rows[top])):
        if rows[top][x] == "K" and rows[top + 1][x] in "cC":
            out[top][x] = "."
            out[top + 1][x] = "K"
    return ["".join(r) for r in out]


def sleep_sprites():
    out = []
    for side in "RL":
        a = STAFF_SLEEP if side == "R" else mirror(STAFF_SLEEP)
        out.append((f"STAFF_SLEEP_{side}_A", a))
        out.append((f"STAFF_SLEEP_{side}_B", a))
    for who, art in (("COLONIST", COL_SLEEP),):
        for side in "RL":
            a = art if side == "R" else mirror(art)
            out.append((f"{who}_SLEEP_{side}_A", a))
            out.append((f"{who}_SLEEP_{side}_B", _breathe(a)))
    return out


def body_sprites():
    out = []
    for who, art in (("COLONIST", COL_BODY),):
        out.append((f"{who}_BODY_R", art))
        out.append((f"{who}_BODY_L", mirror(art)))
    return out


# ------------------------------------------------------------- the list --

def tall_sprites():
    """(NAME, rows32) for every 16x32 figure, in atlas order."""
    BAD.clear()
    out = walk_sprites() + work_sprites() + pose_sprites()
    if BAD:
        sys.exit("peopleart: paint outside the cell (it would be cut off):\n  "
                 + "\n  ".join(sorted(set(BAD))))
    return out


def cell_sprites():
    """(NAME, rows16) for the one-cell people."""
    return sleep_sprites() + body_sprites()


def argb(ch):
    return 0xFF000000 | PALETTE[LEGEND[ch]]


# --------------------------------------------------------------- preview --

def _preview(out, z=3):
    from PIL import Image
    figs = tall_sprites()
    per = 20
    cw, ch = FW * z + 4, H * z + 4
    rows = (len(figs) + per - 1) // per
    im = Image.new("RGB", (per * cw + 4, rows * ch + 4), (0xB8, 0xA7, 0x83))
    for i, (_n, r) in enumerate(figs):
        ox, oy = 4 + (i % per) * cw, 4 + (i // per) * ch
        for y, line in enumerate(r):
            for x, c in enumerate(line):
                if c != ".":
                    v = PALETTE[LEGEND[c]]
                    im.paste(((v >> 16) & 255, (v >> 8) & 255, v & 255),
                             (ox + x * z, oy + y * z, ox + x * z + z, oy + y * z + z))
    im.save(out)
    print(f"peopleart: {out} ({len(figs)} figures)")


if __name__ == "__main__":
    _preview(sys.argv[1] if len(sys.argv) > 1 else "people.png",
             int(sys.argv[2]) if len(sys.argv) > 2 else 3)
