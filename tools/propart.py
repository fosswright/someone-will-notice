#!/usr/bin/env python3
"""propart -- objects and props, in the house style (imported by pack2bin).

Every colour is an exact member of the style guide's palette
(peopleart.PALETTE), named; nothing snaps. The rules
the guide sets for props, applied here:

  * ONE LIGHT, TOP-LEFT. Lit faces take a ramp's upper steps, the
    bottom-right the lower; shade in a few big clusters.
  * LIT-SIDE OUTLINE. A prop is outlined in its ramp's darkest on the
    bottom and right and its mid on the top-left (`outline`), with ink only
    at the ground contact. Thin plants (reeds, grass, samphire) carry no
    outline but a dark foot, as the guide's mock draws them.
  * MUTED. Bright colours only where the guide allows them: fire in the
    hearth, the one gold glint of a found thing (the name tag).
  * THE SEASONS TURN THE GREENS. Trees, grass, reeds and samphire are
    drawn in the guide's green ramp only, so the renderer's plant remap
    (groundart.PLANT_KINDS) greens them up, browns them off and dulls them.

Plants and trees are drawn by rule (a silhouette, shaded by where a pixel
sits in it, then outlined); made things are drawn by hand as letter art.

    python3 tools/propart.py OUT.png     # proof sheet at 4x, no build
"""

import math

import groundart
import peopleart
import shoreart

T = 16
PAL = peopleart.PALETTE
_hash = shoreart._hash


# ---------------------------------------------------------------- helpers --

def canvas(w=T, h=T):
    return [[None] * w for _ in range(h)]


def art(rows, legend, w=T, h=T):
    """Letter art to a grid of palette names. Short rows pad right, short
    art pads at the top (base-anchored); '.' and ' ' are transparent."""
    assert len(rows) <= h, (len(rows), h)
    g = canvas(w, h)
    top = h - len(rows)
    for y, line in enumerate(rows):
        assert len(line) <= w, (line, w)
        for x, ch in enumerate(line):
            if ch in ". ":
                continue
            g[top + y][x] = legend[ch]
    return g


def outline(g, dark, lit, ink=True):
    """The guide's lit-side outline, laid round a silhouette OUTSIDE it: a
    pixel facing the light (its shape is below or right of it) takes `lit`,
    the rest `dark`; the lowest row under the shape is ink (the ground
    contact) when `ink`."""
    h, w = len(g), len(g[0])
    out = [r[:] for r in g]
    low = max((y for y in range(h) for x in range(w) if g[y][x]), default=0)
    for y in range(h):
        for x in range(w):
            if g[y][x] is not None:
                continue
            up = y > 0 and g[y - 1][x] is not None
            left = x > 0 and g[y][x - 1] is not None
            down = y + 1 < h and g[y + 1][x] is not None
            right = x + 1 < w and g[y][x + 1] is not None
            if not (up or left or down or right):
                continue
            if ink and up and y > low - 1:
                out[y][x] = "ink"
            elif (down or right) and not (up or left):
                out[y][x] = lit
            else:
                out[y][x] = dark
    return out


def mirror(g):
    return [r[::-1] for r in g]


def cells(g):
    """A tall grid as 16-row cells, top first."""
    assert len(g) % T == 0
    return [g[k:k + T] for k in range(0, len(g), T)]


def put(g, x, y, c):
    if 0 <= y < len(g) and 0 <= x < len(g[0]):
        g[y][x] = c


def over(g, src, ox=0, oy=0):
    for y, r in enumerate(src):
        for x, c in enumerate(r):
            if c is not None:
                put(g, x + ox, y + oy, c)
    return g


def line(g, p0, p1, c):
    (x0, y0), (x1, y1) = p0, p1
    n = max(abs(x1 - x0), abs(y1 - y0), 1)
    for i in range(n + 1):
        put(g, int(round(x0 + (x1 - x0) * i / n)), int(round(y0 + (y1 - y0) * i / n)), c)


GREEN = ["green0", "green1", "green2", "green3", "green4", "green5"]


# ------------------------------------------------------------------ trees --
#
# 16 px wide and two or three cells tall, the foot on the bottom cell. A
# conifer is tiers of needles, each tier lit on its left and shadowed where
# the tier above overhangs it; a broadleaf is clumps, each lit on its
# upper left. Outlined in the green ramp's darkest, its mid facing the light.

def _conifer(h, tiers, foot, seed):
    g = canvas(T, h)
    cx = 7.5
    for k, (top, bot, wb) in enumerate(tiers):
        for y in range(top, bot + 1):
            f = (y - top + 1) / (bot - top + 1)
            hw = max(0.6, wb * f ** 0.85)
            # a ragged hem: needles hang lower at the tier's tips
            for x in range(T):
                dx = x + 0.5 - cx
                if abs(dx) > hw:
                    continue
                if y == bot and abs(dx) < hw - 2.2 and _hash(seed, x, k) < 0.5:
                    continue
                rel = dx / max(hw, 1.0)
                shade = 2
                if rel < -0.3:
                    shade = 3
                elif rel > 0.4:
                    shade = 1
                # the hem of each tier and the overhang of the tier above
                if y == bot and rel >= -0.3:
                    shade -= 1
                if k > 0 and y <= tiers[k - 1][1] + 1:
                    shade -= 1
                if _hash(seed + 1, x, y) < 0.10:
                    shade -= 1
                if shade == 3 and abs(dx) > hw - 1.3 and _hash(seed + 2, x, y) < 0.5:
                    shade = 4
                g[y][x] = GREEN[max(1, shade)]
    trunk_top = tiers[-1][1] - 1
    for y in range(trunk_top, foot + 1):
        g[y][7] = "wood2"
        g[y][8] = "wood1"
    g[foot][6] = "wood2"
    g[foot][9] = "wood1"
    g = outline(g, "green0", "green2", ink=False)
    # the trunk's own outline, and ink where it meets the ground
    for y in range(trunk_top, foot + 1):
        for x in (6, 9):
            if g[y][x] in ("green0", "green2", None):
                g[y][x] = "wood0" if x == 9 else "wood1"
    for x in range(5, 11):
        if g[foot + 1][x] is not None or 6 <= x <= 9:
            g[foot + 1][x] = "ink"
    g[foot][5] = "wood1"
    g[foot][10] = "wood0"
    return g


def _blob_tree(h, blobs, trunk, foot, seed, squash=1.0):
    """A broadleaf: `blobs` (cx, cy, r) of leaves, each lit on its upper
    left; `trunk` a list of (x, y) points the trunk runs through."""
    g = canvas(T, h)
    # the trunk first, so the crown covers its top
    for (x0, y0), (x1, y1) in zip(trunk, trunk[1:]):
        line(g, (x0, y0), (x1, y1), "wood2")
        line(g, (x0 + 1, y0), (x1 + 1, y1), "wood1")
    for x in range(T):
        for y in range(h):
            best = None
            for k, (bx, by, r) in enumerate(blobs):
                dx, dy = x + 0.5 - bx, (y + 0.5 - by) / squash
                d = math.hypot(dx, dy) / r
                if d <= 1.0 and (best is None or k > best[0]):
                    best = (k, dx / r, dy / r, d)
            if best is None:
                continue
            _k, ux, uy, d = best
            lit = -(ux + uy) * 0.7
            shade = 2
            if lit > 0.35:
                shade = 3
            if lit > 0.75 and d > 0.4:
                shade = 4
            if lit < -0.35:
                shade = 1
            # leaves in clumps: a soft dapple, one step either way
            hv = _DAPPLE(x + seed % 7, y)
            if hv < 0.3:
                shade -= 1
            elif hv > 0.75 and shade < 4:
                shade += 1
            g[y][x] = GREEN[max(1, min(4, shade))]
    g = outline(g, "green0", "green2", ink=False)
    # the trunk's edges and its foot
    for y in range(h):
        for x in range(T):
            if g[y][x] == "green0" or g[y][x] == "green2":
                below_trunk = any(0 <= x + dx < T and g[y][x + dx] in ("wood1", "wood2")
                                  for dx in (-1, 1))
                if below_trunk and y > trunk[0][1] - 4 and all(
                        g[yy][x] not in GREEN[1:] for yy in range(y, min(h, y + 2))):
                    g[y][x] = "wood0" if (x > 0 and g[y][x - 1] in ("wood1", "wood2")) else "wood1"
    fx = trunk[-1][0]
    for x in range(fx - 1, fx + 3):
        put(g, x, foot + 1, "ink")
    put(g, fx - 1, foot, "wood1")
    put(g, fx + 2, foot, "wood0")
    return g


_DAPPLE = shoreart.noise(625, 3)

TREE_PINE = _conifer(48, [(2, 11, 2.6), (7, 19, 4.4), (14, 28, 6.0), (22, 38, 7.4)],
                     44, 601)
TREE_SPIRE = _conifer(48, [(1, 9, 1.8), (5, 16, 3.0), (11, 23, 4.0), (18, 30, 5.0),
                           (25, 37, 5.8)], 44, 611)
TREE_BROAD = _blob_tree(48, [(9.5, 25.0, 5.0), (5.0, 21.0, 4.6), (11.5, 17.0, 4.4),
                             (6.5, 13.5, 4.8), (9.5, 8.5, 4.2)],
                        [(7, 44), (7, 38), (8, 30)], 44, 621)
TREE_SCRUB = _blob_tree(32, [(4.5, 13.0, 3.8), (11.5, 12.5, 3.8), (8.0, 9.5, 5.0),
                             (12.5, 9.0, 3.0)],
                        [(6, 28), (6, 24), (8, 18), (9, 14)], 28, 631, squash=0.7)


STUMP = outline(art([
    "   444444",
    "  43333334",
    "  43322334",
    "  24333342",
    "  22111111",
    "  22111111",
    "  22111111",
    " 2221111111",
    "22 211111 11",
], {"4": "wood4", "3": "wood3", "2": "wood2", "1": "wood1"}, h=14) + [[None] * T] * 2,
    "wood0", "wood2")


def _bush():
    g = canvas()
    blobs = [(4.5, 10.5, 3.6), (11.0, 10.5, 3.8), (7.5, 7.5, 4.2), (10.0, 6.5, 2.6)]
    for y in range(T):
        for x in range(T):
            best = None
            for k, (bx, by, r) in enumerate(blobs):
                dx, dy = x + 0.5 - bx, y + 0.5 - by
                d = math.hypot(dx, dy) / r
                if d <= 1.0 and y <= 13 and (best is None or k > best[0]):
                    best = (k, dx / r, dy / r)
            if best is None:
                continue
            lit = -(best[1] + best[2]) * 0.7
            shade = 3 if lit > 0.3 else (1 if lit < -0.35 else 2)
            if lit > 0.7:
                shade = 4
            if _hash(641, x // 2, y) < 0.16:
                shade -= 1
            g[y][x] = GREEN[max(1, shade)]
    return outline(g, "green0", "green2")


BUSH = _bush()


def _blades(seed, n, base_y, hmin, hmax, spread, xs=(3, 12)):
    """Grass blades from a dark foot: each a leaning line, shaded by side."""
    g = canvas()
    for k in range(n):
        x0 = xs[0] + int(_hash(seed, k, 0) * (xs[1] - xs[0] + 1))
        h = hmin + int(_hash(seed, k, 1) * (hmax - hmin + 1))
        lean = (_hash(seed, k, 2) - 0.5) * spread
        for i in range(h):
            x = int(round(x0 + lean * (i / h) ** 1.6))
            y = base_y - i
            c = "green2" if i < h * 0.4 else ("green3" if lean < 0.5 else "green2")
            if i == h - 1:
                c = "green4" if lean <= 0 else "green3"
            put(g, x, y, c)
    for x in range(xs[0] - 1, xs[1] + 2):
        if g[base_y][x] or g[base_y - 1][x]:
            put(g, x, base_y + 1, "green0")
            if g[base_y][x]:
                g[base_y][x] = "green1"
    return g


TUSSOCK = _blades(651, 17, 13, 4, 10, 11.0, xs=(5, 10))


# ------------------------------------------------------------------ reeds --
#
# 16x32, standing into the cell above: stalks and blades in the green
# ramp, brown seed heads, a dark clump at the foot (the guide's mock).

def _reeds(seed, stalks):
    g = canvas(T, 32)
    for k, (x0, h, lean, head) in enumerate(stalks):
        top = 29 - h
        pts = []
        for i in range(h + 1):
            y = 29 - i
            x = int(round(x0 + lean * (i / h) ** 1.5))
            pts.append((x, y))
            c = "green2" if i < h * 0.35 else "green3"
            if _hash(seed, k, i) < 0.12:
                c = "green4"
            put(g, x, y, c)
        # a blade off the stalk, bending away
        if h > 12:
            i0 = int(h * (0.35 + 0.2 * _hash(seed + 1, k, 0)))
            bx, by = pts[i0]
            side = -1 if _hash(seed + 2, k, 0) < 0.5 else 1
            for j in range(1, 6):
                put(g, bx + side * ((j + 1) // 2), by - j + (j > 3) * (j - 3),
                    "green4" if side < 0 else "green3")
        if head:
            hx, hy = pts[-1]
            for j in range(head):
                put(g, hx, hy - j, "wood1")
                put(g, hx - 1 if lean <= 0 else hx + 1, hy - j - 1,
                    "wood3" if lean <= 0 else "wood2")
            put(g, hx, hy - head, "wood2")
    # the clump at the foot: short blades between the stalks
    for x in range(3, 13):
        hb = 3 + int(_hash(seed + 3, x, 0) * 5)
        for i in range(hb):
            if g[29 - i][x] is None:
                put(g, x, 29 - i, "green1" if i < 2 else ("green2" if i < hb - 1 else "green3"))
    for x in range(2, 14):
        if any(g[y][x] for y in (27, 28, 29)):
            put(g, x, 30, "green1")
            put(g, x, 31, "green0")
    return g


REEDS_A = _reeds(661, [(4, 20, -2, 3), (6, 25, -1, 4), (8, 17, 1, 0), (9, 23, 0, 3),
                       (11, 19, 2, 3), (7, 12, -1, 0)])
REEDS_B = _reeds(671, [(3, 17, -2, 3), (5, 22, -1, 0), (7, 26, 0, 4), (10, 21, 1, 3),
                       (12, 15, 2, 0), (8, 13, 1, 0)])
REEDS_C = _reeds(681, [(5, 24, -1, 4), (7, 19, 0, 0), (9, 22, 1, 3), (11, 26, 1, 4),
                       (4, 14, -2, 0)])


def _reeds_cut():
    g = canvas()
    for k, (x, h) in enumerate(((3, 3), (5, 4), (6, 2), (8, 4), (9, 3), (11, 4), (12, 2))):
        for i in range(h):
            put(g, x, 13 - i, "green2" if i < h - 1 else "green5")
        put(g, x + (1 if k % 2 else -1), 13 - h, "green4")
    for x in range(2, 14):
        put(g, x, 14, "green1")
        put(g, x, 15, "green0" if 3 <= x <= 12 else None)
    return g


REEDS_CUT = _reeds_cut()


# ------------------------------------------------------- the flats' food --

def _wet_patch(g, seed):
    """The bed itself: a dark wet oval on the flat, so a bed reads as a place
    at the far zoom before any shell does."""
    for y in range(2, 14):
        for x in range(1, 15):
            dx = (x - 7.5) / 6.5
            dy = (y - 7.5) / 5.5
            if dx * dx + dy * dy <= 1.0:
                put(g, x, y, "mud1" if _hash(seed, x, y) < 0.7 else "mud0")


def _shell(g, x, y):
    """One cockle: a buff shell lit on its top-left, a rust rib below. Off
    the stone ramp so shells never read as the same stuff as rock."""
    put(g, x, y, "skinA2")
    put(g, x + 1, y, "skinA1")
    put(g, x, y + 1, "rust2")


def _cockles(seed, shells):
    g = canvas()
    _wet_patch(g, seed)
    for x, y in shells:
        _shell(g, x, y)
    return g


COCKLE_BED_A = _cockles(811, ((3, 5), (8, 4), (12, 7), (5, 9), (9, 10), (6, 12), (11, 12)))
COCKLE_BED_B = _cockles(813, ((4, 4), (10, 5), (2, 8), (7, 7), (12, 10), (4, 11), (9, 12)))


def _raked():
    """The same patch worked over: rake furrows through the mud and only a
    couple of shells left behind."""
    g = canvas()
    _wet_patch(g, 815)
    for y0 in (4, 7, 10):
        for x in range(2, 14):
            y = y0 + (x // 6)
            if g[y][x] is not None and _hash(816, x, y0) < 0.8:
                put(g, x, y, "mud0")
    for x, y in ((4, 5), (10, 11)):
        _shell(g, x, y)
    return g


COCKLE_BED_RAKED = _raked()


def _samphire(seed, beads, cy=11.0, ry=4.0):
    """Glasswort as the eye finds it on the marsh: a low dark mass of jointed
    stems with the pale swollen joints standing out as beads. `cy`, `ry`
    set the mass's centre row and half-height; picked samphire is the same
    mass cut low."""
    g = canvas()
    for y in range(2, 14):
        for x in range(2, 14):
            dx = (x - 7.5) / 6.0
            dy = (y - cy) / ry
            if dx * dx + dy * dy <= 1.0:
                put(g, x, y, "green1" if _hash(seed, x, y) < 0.6 else "green2")
    for x, y in beads:
        put(g, x, y, "green5")
        put(g, x, y - 1, "green4")
    for x in range(1, 15):
        if g[13][x]:
            put(g, x, 14, "green0")
    return g


SAMPHIRE_A = _samphire(841, ((3, 9), (6, 7), (9, 8), (12, 9), (5, 11), (10, 11)))
SAMPHIRE_B = _samphire(843, ((4, 8), (7, 8), (11, 8), (3, 11), (8, 10), (12, 11)))
SAMPHIRE_PICKED = _samphire(845, ((5, 12), (10, 12)), cy=13.0, ry=2.5)


# --------------------------------------------------------------- the camp --
#
# 3x3, top row first:  TENT_TL  TENT_TR  LOGS
#                      TENT_BL  TENT_BR  HEARTH
#                      WATTLE_L (gate)   WATTLE_R
# The tent fills its 2x2 (sized up so it reads), faded sailcloth on a
# ridge pole, lit face left, door in the shaded face.

def _tent():
    g = canvas(32, 32)
    ax, ay = 13, 3          # the apex
    base = 29
    for y in range(ay, base + 1):
        f = (y - ay) / (base - ay)
        xl = int(round(ax - f * 12.5))
        xr = int(round(ax + f * 17.0))
        for x in range(xl, xr + 1):
            if x <= ax:
                c = "ochre2"
                # seams from the apex
                if x == int(round(ax - f * 6.5)):
                    c = "ochre1"
                if y >= base - 1 - (x % 3 == 0):
                    c = "ochre1"
            else:
                c = "ochre1" if x - ax < 3 else "ochre0"
                if x == int(round(ax + f * 9.0)):
                    c = "mud1"
            g[y][x] = c
        g[y][ax] = "sand3" if y < ay + 6 else "ochre2"
    # the door: a dark slit in the shaded face, the flap folded back
    for y in range(13, base + 1):
        f = (y - 13) / (base - 13)
        x0 = 16
        x1 = 16 + int(round(f * 6))
        for x in range(x0, x1 + 1):
            g[y][x] = "ink" if x > x0 + 1 else "mud0"
        g[y][x1 + 1] = "ochre2"
        if x1 + 2 < 32:
            g[y][x1 + 2] = "ochre1"
    # a patch sewn on the lit face
    for y in range(18, 22):
        for x in range(6, 10):
            g[y][x] = "rust1" if (x, y) not in ((6, 18), (9, 21)) else "rust0"
    g[18][9] = "rust2"
    # the ridge pole standing proud of the apex
    g[1][ax] = "wood2"
    g[2][ax] = "wood1"
    g[2][ax + 1] = "wood1"
    g = outline(g, "ink", "ochre0", ink=True)
    for x in range(32):
        if g[base + 1][x] is not None:
            g[base + 1][x] = "ink"
    # pegs and a guy line off each lower corner
    for x, y in ((0, 30), (31, 30)):
        put(g, x, y, "wood1")
        put(g, x, y - 1, "wood2")
    line(g, (1, 28), (4, 25), "wood2")
    line(g, (30, 28), (28, 25), "wood2")
    g[0][ax] = "ink"
    g[1][ax - 1] = "ink"
    g[1][ax + 1] = "ink"
    return g


TENT = _tent()


CAMP_LOGS = art([
    "   KKKK KKKK",
    "  K4334KWWWWK",
    "  K3223KW33WK",
    "  K4334KWWWWKK",
    " KKKKKKKKKKK4K",
    " K44334WWWWK3K",
    "KWWWWKWWWWKK4K",
    "KW33WKW33WKK1K",
    "KWWWWK4WWWKK1K",
    "KK1111K1111K1K",
    ".KKKKKKKKKKKKK",
], {"K": "wood0", "4": "wood4", "3": "wood3", "2": "wood2", "W": "wood3",
    "1": "wood1"}, h=T)
# the end grain is the log's lit face: each end a ring of wood3 round wood2
CAMP_LOGS = [[c for c in r] for r in CAMP_LOGS]


def _logs():
    g = canvas()
    ends = [(1, 8), (6, 8), (3, 4), (8, 4), (11, 8)]
    # bark runs back to the right and down from each end
    for x0, y0 in ends:
        for dy in range(4):
            for dx in range(4, 7 if x0 < 11 else 5):
                put(g, x0 + dx, y0 + dy, "wood1" if dy >= 2 else "wood2")
    for x0, y0 in ends:
        ring = ["....", ".44.", ".32.", "...."]
        for dy in range(4):
            for dx in range(4):
                c = "wood3"
                if dx in (0, 3) or dy in (0, 3):
                    c = "wood3" if (dx + dy) < 3 else "wood2"
                if (dx, dy) in ((1, 1), (2, 1)):
                    c = "wood4"
                if (dx, dy) in ((1, 2), (2, 2)):
                    c = "wood2" if (dx, dy) == (2, 2) else "wood3"
                put(g, x0 + dx, y0 + dy, c)
        put(g, x0 + 1, y0 + 2, "wood1")      # the heart
    for y in range(T):
        for x in range(T):
            if g[y][x] is not None and (x == 0 or g[y][x - 1] is None) and x < 3:
                pass
    return outline(g, "wood0", "wood2")


CAMP_LOGS = _logs()


def _hearth(frame):
    """The camp's fire in its ring of stones: logs laid in, and a flame
    that licks up and leans in three frames (the guide: 120-160 ms,
    irregular)."""
    ring = art([
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
        "................",
        "..kSs.....sSk...",
        ".k45s.....s54k..",
        "k455S.....S455k.",
        "k345Ss...sS534k.",
        ".k3345SsS5433k..",
        "..kk33444433kk..",
        "....kkkkkkkk....",
    ], {"k": "ink", "s": "stone3", "S": "stone2", "3": "stone2", "4": "stone3",
        "5": "stone4"})
    logs = art([
        "...w......W.....",
        "....wW...Ww.....",
        ".....wWWWw......",
        "......wWw.......",
    ], {"w": "wood0", "W": "wood2"}, h=4)
    flames = [
        ["......Y.........",
         ".....YY...Y.....",
         ".....YfY..Y.....",
         "....fYyYYff.....",
         "...Ff.fyyfFf....",
         "...FffYyyYfF....",
         "...FfYyyyyYfF...",
         "....FfYyyyfF....",
         ".....FfYYfF....."],
        [".........Y......",
         "....Y...YY......",
         "....Y..YfY......",
         "....ffYYyYf.....",
         "...FffyyyfFf....",
         "...FfYyyyYfF....",
         "..FFfYyyyYfF....",
         "....FfyyyYfF....",
         ".....FfYYfF....."],
        ["................",
         "......Y.........",
         "......YY..Y.....",
         ".....fYyY.f.....",
         "....FfyyyfF.....",
         "...FfYyyyYfF....",
         "...FfYyyyyYfF...",
         "....FfYyyfFF....",
         ".....FfYYfF....."],
    ]
    fl = art(flames[frame], {"F": "fire1", "f": "fire2", "Y": "fire3", "y": "fire4"},
             h=9)
    g = canvas()
    over(g, fl, 0, 2)
    over(g, logs, 1, 10)
    # embers glowing in the ring's floor
    for x, y in ((6, 13), (9, 13), (7, 12)):
        if g[y][x] is None:
            g[y][x] = "fire0" if (x + frame) % 2 else "fire1"
    over(g, ring)
    return g


HEARTH = [_hearth(f) for f in range(3)]


def _hearth_cold():
    g = _hearth(0)
    for y in range(T):
        for x in range(T):
            if g[y][x] in ("fire1", "fire2", "fire3", "fire4", "fire0"):
                g[y][x] = None
    ash = art([
        ".....4.54.......",
        "....w1WwW3......",
        ".....1w1w.......",
    ], {"w": "wood0", "W": "wood1", "1": "stone1", "3": "stone3", "4": "stone4",
        "5": "stone5"}, h=3)
    over(g, ash, 0, 11)
    return g


HEARTH_COLD = _hearth_cold()


def _wattle(gate_right):
    """A woven hurdle windbreak: stakes and withies over and under, lit on
    the left; the stake at the gateway stands taller."""
    g = canvas()
    stakes = (1, 7, 14) if gate_right else (1, 8, 14)
    gate = 14 if gate_right else 1
    for x in stakes:
        top = 4 if x == gate else 6
        for y in range(top, 15):
            g[y][x] = "wood2"
            put(g, x + 1, y, "wood1") if x < 15 and x + 1 not in stakes else None
    for k, y in enumerate(range(7, 14, 2)):
        for x in range(0, T):
            if g[y][x] in ("wood2", "wood1"):
                continue
            under = ((x // 3) + k) % 2
            g[y][x] = "wood3" if not under else "wood2"
            if y + 1 < T and g[y + 1][x] is None:
                g[y + 1][x] = "wood2" if not under else "wood1"
    return outline(g, "wood0", "wood2")


WATTLE_L = _wattle(True)
WATTLE_R = _wattle(False)


def _loose_fire(frame):
    """A fire on bare ground, no ring: crossed sticks and a smaller flame."""
    flames = [
        ["......Y.....",
         "......YY....",
         ".....fYyf...",
         "....FfyyYF..",
         "....FfYyfF..",
         ".....FffF..."],
        [".......Y....",
         ".....YYY....",
         ".....fyYf...",
         "....FfyyfF..",
         "....FYyyfF..",
         ".....FffF..."],
        ["............",
         ".....Y..Y...",
         ".....fYYf...",
         "....FfyyYf..",
         "...FfYyyfF..",
         ".....FffF..."],
    ]
    g = canvas()
    over(g, art(flames[frame], {"F": "fire1", "f": "fire2", "Y": "fire3", "y": "fire4"},
                w=12, h=6), 2, 5)
    sticks = art([
        "..KW......WK....",
        "...KWW..WWK.....",
        ".....KWWK.......",
        "...KWWKKWWK.....",
        "..KK......KK....",
    ], {"K": "wood0", "W": "wood2"}, h=5)
    over(g, sticks, 1, 10)
    put(g, 7, 12, "fire0")
    put(g, 8, 12, "fire1")
    for x in range(3, 13):
        if g[14][x] is not None or g[13][x] is not None:
            put(g, x, 15, "ink") if g[14][x] else None
    return g


FIRE_LOOSE = [_loose_fire(f) for f in range(3)]


# ------------------------------------------------- the strandline, rocks --

def _wrack(seed):
    """The strandline: a wavy rope of dark weed (green1, the brown of old
    kelp), a stick of driftwood, a shell. Lies across the cell so a run of
    cells reads as one line."""
    g = canvas()
    y = 9 + int(_hash(seed, 0, 0) * 3)
    for x in range(T):
        y += (1 if _hash(seed, x, 1) < 0.3 else 0) - (1 if _hash(seed, x, 2) < 0.3 else 0)
        y = max(7, min(12, y))
        put(g, x, y, "green1")
        if _hash(seed, x, 3) < 0.6:
            put(g, x, y + 1, "ochre0" if _hash(seed, x, 4) < 0.4 else "green1")
        if _hash(seed, x, 5) < 0.25:
            put(g, x, y - 1, "green2")
    # driftwood: a bleached stick lying along the line
    x0 = 2 + int(_hash(seed, 1, 6) * 7)
    ln = 4 + int(_hash(seed, 2, 6) * 3)
    yy = 7 + int(_hash(seed, 3, 6) * 2)
    for i in range(ln):
        put(g, x0 + i, yy + (i > ln // 2), "wood4" if i < ln - 1 else "wood3")
        put(g, x0 + i, yy + 1 + (i > ln // 2), "wood2")
    put(g, x0 + ln, yy + 1 + 1, "wood1")
    # a shell or a feather
    sx = int(_hash(seed, 4, 6) * 14)
    put(g, sx, 13, "bone")
    put(g, sx + 1, 13, "stone5")
    return g


STRAND = [_wrack(801 + k) for k in range(3)]

def _daub(gate_right):
    """The storm windbreak's front: the hurdle built up a hand taller and
    plastered with clay, the weave showing where it has cracked."""
    g = canvas()
    gate = 14 if gate_right else 1
    for y in range(2, 15):
        for x in range(T):
            c = "ochre2" if y < 4 else ("ochre1" if y < 11 else "ochre0")
            h = _hash(77 + gate, x, y)
            if h < 0.10:
                c = "ochre0" if y < 11 else "wood1"
            elif h > 0.93 and y < 11:
                c = "ochre2"
            g[y][x] = c
    for x in range(T):                       # its uneven top, lit
        t = 2 + (1 if _hash(78, x // 3, 1) < 0.4 else 0)
        for y in range(2, t):
            g[y][x] = None
        g[t][x] = "sand2"
    # a patch where the withies show through
    px = 4 if gate_right else 7
    for y in range(7, 11):
        for x in range(px, px + 5):
            if (x in (px, px + 4)) and (y in (7, 10)):
                continue
            g[y][x] = "wood3" if ((x + y) % 3) else "wood1"
    for y in range(1, 15):                   # the stake at the gateway
        g[y][gate] = "wood3"
        put(g, gate + (1 if gate == 1 else -1), y, "wood1")
    return outline(g, "wood0", "wood2")


def _screen_side(top):
    """The same wall down the camp's weather side, seen from above and in
    front, drawn on the seam to the camp's right: a capped top running away
    between its stakes."""
    g = canvas()
    y0 = 2 if top else 0
    for y in range(y0, T):
        g[y][5] = "wood0"
        g[y][6] = "sand2" if _hash(79, y // 2, 3) < 0.6 else "ochre2"
        g[y][7] = "ochre2"
        g[y][8] = "ochre1"
        g[y][9] = "ochre0" if _hash(80, y, 4) < 0.8 else "wood1"
        g[y][10] = "wood0"
    for y in ((2, 9) if top else (0, 8, 14)):
        for x, c in ((6, "wood4"), (7, "wood3"), (8, "wood3"), (9, "wood1")):
            g[y][x] = c
    if top:
        for x in range(6, 10):
            g[1][x] = "wood0"
    return g


def _screen_stakes(top):
    """The windbreak begun: its stakes and a first few withies."""
    g = canvas()
    for y in range(3 if top else 0, T, 3):
        for x in range(6, 10):
            g[y][x] = "wood3" if (x + y) % 3 else "wood2"
    for y0 in ((1, 8) if top else (2, 9)):
        for y in range(y0, y0 + 6):
            g[y][7] = "wood2"
            g[y][8] = "wood1"
        g[y0][7] = "wood4"
    return outline(g, "wood0", "wood1")


def _old_drift(seed):
    """Drift from a sea higher than any the colony has seen: branches gone
    silver, no weed left on them. Lies across the cell like the strandline."""
    g = canvas()
    x0 = int(_hash(seed, 0, 2) * 3)
    y0 = 8 + int(_hash(seed, 0, 3) * 3)
    ln = 11 + int(_hash(seed, 0, 4) * 3)
    up = _hash(seed, 0, 5) < 0.5
    for i in range(ln):                      # the bough
        y = y0 + ((i // 4) if up else -(i // 4))
        put(g, x0 + i, y - 1, "bone" if i % 4 else "stone5")
        put(g, x0 + i, y, "stone4")
        put(g, x0 + i, y + 1, "stone1")
    for k in range(2):                       # what is left of its branches
        bx = x0 + 3 + (k * 4)
        by = y0 + (((bx - x0) // 4) if up else -((bx - x0) // 4))
        for i in range(1, 4):
            put(g, bx + i, by - 1 - i, "stone5")
            put(g, bx + i + 1, by - 1 - i, "stone2")
    return g


SCREEN_L = _daub(True)
SCREEN_R = _daub(False)
SCREEN_SIDE = [_screen_side(True), _screen_side(False)]
SCREEN_BP = [_screen_stakes(True), _screen_stakes(False)]
OLD_DRIFT = [_old_drift(911 + k) for k in range(3)]



def _rock(shape, moss):
    g = art(shape, {"1": "stone1", "2": "stone2", "3": "stone3", "4": "stone4",
                    "5": "stone5", "g": "green3", "G": "green4", "K": "ink",
                    "s": "stone2"})
    return g


# The mock's rock, and two more: lit top-left, shaded in big clusters, ink
# where it sits in the ground.
ROCK = [
    _rock([
        "......2332......",
        "....234554322...",
        "...2445544333...",
        "..234554343322..",
        ".23445gGG433221.",
        ".2344444g332211.",
        ".23344443322111.",
        ".1233333322211K.",
        ".K12232222211KK.",
        "..KK11111111KK..",
        "....KKKKKKKK....",
    ], True),
    _rock([
        "................",
        ".....2332.......",
        "...2345543......",
        "..234554432222..",
        ".2345544433332..",
        ".23444433333221.",
        ".12333332222211.",
        ".K112222221111K.",
        "..KKK1111111KK..",
        ".....KKKKKKK....",
    ], False),
    _rock([
        "................",
        "................",
        "....232.........",
        "..23454321......",
        ".2345443321232..",
        ".234433221345321",
        ".12332221244332.",
        ".K1122211433322.",
        "..KK1111K122211.",
        "....KKKK.K11111K",
        "..........KKKKK.",
    ], False),
]


def _wall():
    """A built dry-stone wall: courses of dressed stones, each lit on its
    top-left, dark joints, the capstones lightest."""
    g = canvas()
    courses = [(0, 4, 0), (4, 4, 3), (8, 4, 1), (12, 4, 4)]
    for ci, (y0, hgt, off) in enumerate(courses):
        x = -off
        k = 0
        while x < T:
            w = 4 + int(_hash(851, ci, k) * 3)
            for yy in range(y0, y0 + hgt):
                for xx in range(max(0, x), min(T, x + w)):
                    top = yy == y0
                    left = xx == x
                    right = xx == x + w - 1
                    bottom = yy == y0 + hgt - 1
                    c = "stone3" if ci else "stone4"
                    if top or left:
                        c = "stone4" if ci else "stone5"
                    if right or bottom:
                        c = "stone1"
                    if _hash(852, xx, yy) < 0.08 and not (top or left or right or bottom):
                        c = "stone2"
                    g[yy][xx] = c
            x += w
            k += 1
    return g


WALL_BUILT = _wall()


# --------------------------------------------------- stockpiles, carried --

STONE_PILE = outline(art([
    "......344.......",
    ".....34443......",
    "...3442333443...",
    "..344322344432..",
    "..3332223433322.",
    ".3442213322221..",
    ".34333222111122.",
    ".2332221112221..",
], {"4": "stone4", "3": "stone3", "2": "stone2", "1": "stone1", "5": "stone5"},
    h=15) + [[None] * T], "stone1", "stone3")

CLAY_PILE = outline(art([
    "......3334......",
    "....333332......",
    "...3433222.33...",
    "..34322221343...",
    "..33221113322...",
    ".3322211222211..",
    ".3222111112111..",
], {"4": "mud3", "3": "mud3", "2": "mud2", "1": "mud1"}, h=15) + [[None] * T],
    "mud0", "mud2")
# clay's wet sheen, the one thing that says it is not stone
for _x, _y in ((6, 9), (7, 9), (4, 11), (11, 11)):
    CLAY_PILE[_y][_x] = "stone4"

REED_PILE = outline(art([
    "..2222222222222.",
    ".54545454545455.",
    ".4444W4444W4444.",
    "..5454W545W5454.",
    ".4444W4444W4444.",
    "..3333W333W3333.",
], {"5": "green5", "4": "green4", "3": "green3", "2": "ochre2", "W": "wood1"}, h=15)
    + [[None] * T], "ochre0", "ochre1")


def _woodpile():
    return CAMP_LOGS


WOOD_PILE = _woodpile()

# one or two logs: too few for a fire, and it looks it
WOOD_FEW = art([
    "    KKKKKKKK",
    "   KWWWWWW44K",
    "   K1WWWW4334K",
    "   K1111143324K",
    "    KKKKKK44KK",
    "...........KK...",
], {"K": "wood0", "4": "wood4", "3": "wood3", "2": "wood2", "W": "wood3",
    "1": "wood1"}, h=T)

FOOD_PILE = outline(art([
    "...EeE.g.EeE....",
    "..EeeEgGgEeEe...",
    ".EEeEgGgGEeEEe..",
    ".w3w3w3w3w3w3w..",
    ".3w3w3w3w3w3w3..",
    "..w3w3w3w3w3w...",
    "..2w2w2w2w2w2...",
], {"E": "bone", "e": "stone5", "g": "green3", "G": "green4", "w": "wood3",
    "3": "wood2", "2": "wood1"}, h=15) + [[None] * T], "wood0", "wood2")


def _carry(rows):
    """A load on somebody's head: it stands on its cell's bottom row and the
    game draws it down onto the hair. It wears the people's full ink outline,
    since it moves with them; in a prop's soft one it read as a small animal
    following along behind."""
    return art(rows, {"K": "ink", "E": "bone", "e": "stone5", "4": "stone4",
                      "3": "stone3", "2": "stone2", "1": "stone1",
                      "M": "mud3", "m": "mud2", "n": "mud1",
                      "Y": "wood4", "w": "wood3", "W": "wood2", "d": "wood1",
                      "G": "green5", "g": "green4", "h": "green3", "R": "rust1"})


CARRY_WOOD = _carry([      # three logs, their cut ends pale
    "....KKKKKKKK....",
    "...KEYwwwwwWK...",
    "...KYYWWWWWdK...",
    "..KKKKKKKKKKKK..",
    ".KEYwwwwwwwwWK..",
    ".KYYWWWWWWWWdK..",
    ".KKKKKKKKKKKKKK.",
    "..KEYwwwwwwwwWK.",
    "..KYYWWWWWWWWdK.",
    "...KKKKKKKKKKK..",
])
CARRY_STONE = _carry([     # three broken stones: one round one was a cap
    ".....KKKKK......",
    "....Ke444KKKK...",
    ".KKKK4433Ke44KK.",
    "Ke44KK33KK4443K.",
    "K4443KKKK44332K.",
    "K4332K44333322K.",
    ".K322K33322221K.",
    ".KKKKKKKKKKKKK..",
])
CARRY_CLAY = _carry([      # two wet clods, spade cut: a round lump was a hat
    "....KKKKKK......",
    "...KMeeMMmK.....",
    "...KMMMMmmKKKK..",
    "..KKMMMmmnKeMmK.",
    ".KMeMKKKnnKMMmK.",
    ".KMMMMMmKKMMmnK.",
    ".KmMmmmmnKmmnnK.",
    ".KnmnnnnnKnnnnK.",
    "..KKKKKKKKKKKK..",
])
CARRY_REED = _carry([      # a tied sheaf, heads to the right
    "............KK..",
    "..KKKKKKKKKKRRK.",
    ".KGgGgdGgGgGgRRK",
    "KGggggdggggdgKK.",
    "KgGgGgdGgGgdgRRK",
    ".KhhhhdhhhhdhKK.",
    "..KKKKKKKKKKK...",
])
CARRY_FOOD = _carry([      # a square basket with a handle, heaped
    ".....KKKKKK.....",
    "....KwwwwwWK....",
    "....KwKKKKWK....",
    "...KKEeKEeWKK...",
    "...KEEegEEeEK...",
    "...KwWwWwWwWK...",
    "...KWwWwWwWwK...",
    "...KwWwWwWwdK...",
    "...KKKKKKKKKK...",
])

ZZZ = outline(art([
    "...........",
    "......EEEEE",
    ".........E.",
    "........E..",
    ".......E...",
    "......EEEEE",
    ".EEE.......",
    "..E........",
    ".EEE.......",
    "...........",
], {"E": "bone"}, h=15) + [[None] * T], "ink", "ink", ink=False)

SHOUT = art([
    "....KKKKKKK.....",
    "...KEEEEEEEK....",
    "...KEEErEEEK....",
    "...KEEErEEEK....",
    "...KEEErEEEK....",
    "...KEEEEEEEK....",
    "...KEEErEEEK....",
    "...KEEEEEEEK....",
    "....KKKEKKKK....",
    "......KEK.......",
    ".......K........",
], {"K": "ink", "E": "bone", "r": "rust1"}, h=15) + [[None] * T]

# The same bubble for a hello or news: the mark of danger is kept for danger.
SAY = art([
    "....KKKKKKK.....",
    "...KEEEEEEEK....",
    "...KEEEEEEEK....",
    "...KEEEEEEEK....",
    "...KESESESEK....",
    "...KEEEEEEEK....",
    "...KEEEEEEEK....",
    "...KEEEEEEEK....",
    "....KKKEKKKK....",
    "......KEK.......",
    ".......K........",
], {"K": "ink", "E": "bone", "S": "ink"}, h=15) + [[None] * T]


# ---------------------------------------------------- marks and the bell --
#
# A work mark is the tool on its own, over sand, grass or wet clay: steel and
# handle at the light end of their ramps, a full ink outline round both.

def _badge(rows):
    return art(rows, {"K": "ink", "w": "wood4", "W": "wood3", "m": "stone5",
                      "M": "stone4", "e": "bone", "s": "stone2", "c": "stone3",
                      "C": "stone2"})


BADGE_CHOP = _badge([          # an axe: chop a tree
    "................",
    "..KKK...........",
    ".KmmeK..........",
    "KmeeeMK.........",
    "KmeeMwWK........",
    "KmeMKKwWK.......",
    ".KMK..KwWK......",
    "..K....KwWK.....",
    "........KwWK....",
    ".........KwWK...",
    "..........KwWK..",
    "...........KwWK.",
    "............KWK.",
    ".............K..",
    "................",
    "................",
])
BADGE_DIG = _badge([           # a spade
    "..............K.",
    ".............KwK",
    "............KwWK",
    "...........KwWK.",
    "..........KwWK..",
    ".........KwWK...",
    "....KKK.KwWK....",
    "...KmeeKwWK.....",
    "..KmeeemKK......",
    ".KmeeemMMK......",
    ".KmemMMMK.......",
    "..KMMMMK........",
    "...KMMK.........",
    "....KK..........",
    "................",
    "................",
])
BADGE_QUARRY = _badge([        # a pick over a split stone
    "................",
    "..KKKK..........",
    ".KmeemKK........",
    "..KKKMMKK.......",
    "....KKwMMK......",
    "....KwWKKMK.....",
    "...KwWK..KMK....",
    "..KwWK....KK....",
    ".KwWK...........",
    ".KWK...KKKK.....",
    "..K...KeeceKK...",
    "......KeccKCCK..",
    ".....KecCKsCCK..",
    ".....KCCCKsCsK..",
    "......KKKKKKK...",
    "................",
])
BADGE_CUT = _badge([           # a sickle: cut reeds, rake, gather
    "................",
    "......KKKK......",
    ".....KeemMK.....",
    "....KeKKKmMK....",
    "...KeK...KMK....",
    "...KmK....KK....",
    "...KmK..........",
    "...KMK..........",
    "....KMK.........",
    ".....KMKK.......",
    "......KKwK......",
    ".......KwWK.....",
    "........KwWK....",
    ".........KwWK...",
    "..........KKK...",
    "................",
])

BELL = art([
    "..KKKKKKKKKKKK..",
    "..K3334433333K..",
    "..KK1K1111K1KK..",
    "...K2K.KK.K2K...",
    "...K2K.KK.K2K...",
    "...K2KKooKK2K...",
    "...K2KoOOoK2K...",
    "...K2KoOOOK2K...",
    "...K2KoOOOK2K...",
    "...K2KoOOOK2K...",
    "...K2KoOOQQK2K..",
    "...K2KKKKKKK2K..",
    "...K2K..KK.K2K..",
    "...K2K.....K2K..",
    "..KK1KK...KK1KK.",
    "..KKKKK...KKKKK.",
], {"K": "ink", "4": "wood4", "3": "wood3", "2": "wood2", "1": "wood1",
    "o": "ochre2", "O": "ochre1", "Q": "ochre0"})


def _pole():
    """The marked staff: a pole with notches cut up it, a mark every three
    rows (the colony reads the water against them), set in a cairn."""
    g = canvas(T, 32)
    for y in range(2, 28):
        g[y][7] = "wood3"
        g[y][8] = "wood2"
        if y % 3 == 0 and y < 25:
            g[y][9] = "bone"
            g[y][8] = "wood1"
            if y % 9 == 0:
                g[y][10] = "bone"
    g[1][7] = "wood4"
    g[1][8] = "wood3"
    g = outline(g, "wood0", "wood2", ink=False)
    cairn = art([
        "....2344........",
        "...234443..33...",
        "..23443322344...",
        ".2344322223443..",
        ".23332221233332.",
        ".12222111122221.",
        "..K11111111111K.",
        "...KKKKKKKKKKK..",
    ], {"1": "stone1", "2": "stone2", "3": "stone3", "4": "stone4", "K": "ink"}, h=8)
    over(g, cairn, 0, 24)
    return g


POLE = _pole()


# --------------------------------------------------------- the wreckage --
#
# Made things among the wrack, read at a glance as made and not grown:
# straight edges and worked shapes. The name tag is small and metal and
# has the found glint (the guide's one bright for a found thing).

WRECK_TAG = art([
    "................",
    "................",
    "......ww........",
    ".....w..w.......",
    "....w....w......",
    "....w....w......",
    ".....w..w.......",
    "......ww........",
    "......Km........",
    ".....KmeeK......",
    "....KmeoeeK.....",
    "....KmeeeeK..f..",
    "....KMsseeK.fyf.",
    ".....KMmMK...f..",
    "......KKK.......",
    "................",
], {"w": "wood2", "K": "ink", "m": "stone4", "M": "stone3", "e": "stone5",
    "s": "stone3", "o": "stone2", "f": "found", "y": "fire4"})

WRECK_SHOE = art([
    "................",
    "................",
    "................",
    "................",
    "................",
    "................",
    "......KKK.......",
    ".....K3w3K......",
    ".....K2W2K......",
    ".....K22WKKKK...",
    "....K222W2233K..",
    "...K2222222333K.",
    "...K1112211222K.",
    "...KKKKKKKKKKKK.",
    "................",
    "................",
], {"K": "ink", "3": "wood3", "2": "wood2", "1": "wood1", "w": "bone",
    "W": "wood1"})

WRECK_CRATE = art([
    "................",
    "................",
    "....KKKKKKKKK...",
    "..KK4444444443K.",
    ".K43r4rr4r4r3K..",
    ".K3333333333K...",
    "..KKKKKKKKKKKK..",
    ".K444444444433K.",
    ".K4r44r4rr4433K.",
    ".K33333333333K..",
    "..KKKKKKKKKKK.K.",
    ".K4444444443K...",
    ".K44n4444433K...",
    ".K3333333KK.....",
    "..KKKKKKK.......",
    "................",
], {"K": "wood0", "4": "wood4", "3": "wood3", "r": "rust0", "n": "stone3"})

WRECK_BODY = art([          # face down, head to the right, one arm out
    "..........KK....",
    ".........KsK....",
    "..KK....KvK..KK.",
    ".KbbKKKKvvKKKhHK",
    "KbbttTTvvvvvKhhK",
    "KbbTTTTuuuuuKhhK",
    ".KKKKKKKKKKKKKK.",
    "..gmmmmmmmmmmg..",
], {"K": "ink", "b": "wood0", "t": "mud2", "T": "mud1", "u": "slate1",
    "v": "slate2", "h": "wood1", "H": "wood2", "s": "skinA1", "g": "green1",
    "m": "sand1"})

WRECK_POST = art([
    "................",
    "................",
    "................",
    "................",
    "..............K.",
    "...........KKK4K",
    "........KKK4443K",
    ".....KKK443n3n3K",
    "..KKK443n3n3n33K",
    ".K443n3n3n3n33K.",
    "K443n3n3n33322K.",
    "K4432n33332222K.",
    ".K3222222222KK..",
    "..KKKKKKKKKK....",
    "................",
    "................",
], {"K": "wood0", "4": "wood4", "3": "wood3", "2": "wood2", "n": "wood1"})


# ------------------------------------------------------------- the list --

def _rows(g):
    return ["".join("." if c is None else groundart.LETTER[c] for c in r) for r in g]


def sprites():
    """(NAME, rows) in pack2bin's groups; rows are groundart.LEGEND letters.
    Tall art is split into its _TOP[, _MID], _BOT cells."""
    out = {}

    def tall(name, g):
        parts = cells(g)
        tags = ("_TOP", "_BOT") if len(parts) == 2 else ("_TOP", "_MID", "_BOT")
        for tag, c in zip(tags, parts):
            out[name + tag] = c

    for name, g in (("TREE_PINE", TREE_PINE), ("TREE_SPIRE", TREE_SPIRE),
                    ("TREE_BROAD", TREE_BROAD), ("TREE_SCRUB", TREE_SCRUB)):
        tall(name, g)
    out["TREE_STUMP"] = STUMP
    out["BUSH"] = BUSH
    out["TUSSOCK"] = TUSSOCK
    for k, g in enumerate((REEDS_A, REEDS_B, REEDS_C)):
        tall("REEDS_" + "ABC"[k], g)
    out["REEDS_CUT"] = REEDS_CUT
    out["COCKLE_BED_A"] = COCKLE_BED_A
    out["COCKLE_BED_B"] = COCKLE_BED_B
    out["COCKLE_BED_RAKED"] = COCKLE_BED_RAKED
    out["SAMPHIRE_A"] = SAMPHIRE_A
    out["SAMPHIRE_B"] = SAMPHIRE_B
    out["SAMPHIRE_PICKED"] = SAMPHIRE_PICKED
    for q, (x0, y0) in (("TL", (0, 0)), ("TR", (16, 0)), ("BL", (0, 16)), ("BR", (16, 16))):
        out["CAMP_TENT_" + q] = [r[x0:x0 + T] for r in TENT[y0:y0 + T]]
    out["CAMP_LOGS"] = CAMP_LOGS
    for k in range(3):
        out["CAMP_HEARTH_" + "ABC"[k]] = HEARTH[k]
    out["CAMP_HEARTH_COLD"] = HEARTH_COLD
    out["CAMP_WATTLE_L"] = WATTLE_L
    out["CAMP_WATTLE_R"] = WATTLE_R
    for k in range(3):
        out["FIRE_LOOSE_" + "ABC"[k]] = FIRE_LOOSE[k]
    for k in range(3):
        out["STRAND_" + "ABC"[k]] = STRAND[k]
    for k in range(3):
        out["ROCK_" + "ABC"[k]] = ROCK[k]
    out["SCREEN_L"] = SCREEN_L
    out["SCREEN_R"] = SCREEN_R
    out["SCREEN_SIDE_TOP"], out["SCREEN_SIDE_BOT"] = SCREEN_SIDE
    out["SCREEN_BP_TOP"], out["SCREEN_BP_BOT"] = SCREEN_BP
    for k in range(3):
        out["OLD_DRIFT_" + "ABC"[k]] = OLD_DRIFT[k]
    out["WALL_BUILT"] = WALL_BUILT
    out["WOOD_PILE"] = WOOD_PILE
    out["WOOD_FEW"] = WOOD_FEW
    out["STONE_PILE"] = STONE_PILE
    out["CLAY_PILE"] = CLAY_PILE
    out["REED_PILE"] = REED_PILE
    out["FOOD_PILE"] = FOOD_PILE
    out["CARRY_WOOD"] = CARRY_WOOD
    out["CARRY_STONE"] = CARRY_STONE
    out["CARRY_CLAY"] = CARRY_CLAY
    out["CARRY_REED"] = CARRY_REED
    out["CARRY_FOOD"] = CARRY_FOOD
    out["ZZZ"] = ZZZ
    out["SHOUT"] = SHOUT
    out["SAY"] = SAY
    out["BADGE_CHOP"] = BADGE_CHOP
    out["BADGE_DIG"] = BADGE_DIG
    out["BADGE_QUARRY"] = BADGE_QUARRY
    out["BADGE_CUT"] = BADGE_CUT
    out["BELL"] = BELL
    tall("POLE_STAFF", POLE)
    for name, g in (("WRECK_TAG", WRECK_TAG), ("WRECK_SHOE", WRECK_SHOE),
                    ("WRECK_CRATE", WRECK_CRATE), ("WRECK_BODY", WRECK_BODY),
                    ("WRECK_POST", WRECK_POST)):
        out[name] = g
    for name, g in out.items():
        assert len(g) == T and all(len(r) == T for r in g), name
        n = len({c for r in g for c in r if c is not None})
        assert n <= 16, (name, n)
    return [(n, _rows(g)) for n, g in out.items()]


def get(name):
    """One sprite's rows by name (pack2bin places each where the renderer's
    arithmetic needs it)."""
    return _BY_NAME[name]


_BY_NAME = dict(sprites())


# ---------------------------------------------------------------- proof --

def _objects():
    """Whole objects for the proof, tall ones assembled."""
    return [TREE_PINE, TREE_SPIRE, TREE_BROAD, TREE_SCRUB, REEDS_A, REEDS_B,
            REEDS_C, POLE, TENT] + [STUMP, BUSH, TUSSOCK, REEDS_CUT, COCKLE_BED_A,
                                    COCKLE_BED_B, COCKLE_BED_RAKED, SAMPHIRE_A,
                                    SAMPHIRE_B, SAMPHIRE_PICKED, CAMP_LOGS] + HEARTH + [
        HEARTH_COLD, WATTLE_L, WATTLE_R] + FIRE_LOOSE + STRAND + ROCK + [
        WALL_BUILT, STONE_PILE, CLAY_PILE, REED_PILE, FOOD_PILE, CARRY_WOOD,
        CARRY_STONE, CARRY_CLAY, CARRY_REED, CARRY_FOOD, ZZZ, SHOUT, BADGE_CHOP,
        BADGE_DIG, BADGE_QUARRY, BADGE_CUT, BELL, WRECK_TAG, WRECK_SHOE,
        WRECK_CRATE, WRECK_BODY, WRECK_POST]


if __name__ == "__main__":
    import sys
    from PIL import Image
    objs = _objects()
    z, gap = 4, 6
    sand = groundart.texture("SAND", 0)
    x, y, rowh = gap, gap, 0
    places = []
    for g in objs:
        w, h = len(g[0]) * z, len(g) * z
        if x + w > 1400:
            x, y, rowh = gap, y + rowh + gap, 0
        places.append((x, y, g))
        x += w + gap
        rowh = max(rowh, h)
    im = Image.new("RGB", (1400, y + rowh + gap), (48, 48, 52))

    def dot(px, py, name):
        c = PAL[name]
        im.paste(((c >> 16) & 255, (c >> 8) & 255, c & 255), (px, py, px + z, py + z))
    for ox, oy, g in places:
        for yy, r in enumerate(g):
            for xx, c in enumerate(r):
                dot(ox + xx * z, oy + yy * z, c or sand[yy % T][xx % T])
    im.save(sys.argv[1] if len(sys.argv) > 1 else "props.png")
    print(len(sprites()), "sprites")
