#!/usr/bin/env python3
"""shoreart -- the rocky shore's ground tiles, generated (imported by pack2bin).

Drawn from photographs of real low-tide rocky shores, listed with what each
one taught. What they said, in tile
terms:

  WRACK (mid shore): lumpy olive-brown mats covering most of the rock, lit on
  top, dark underneath, wet grey rock showing between them, golden bladders,
  now and then a green scrap of sea lettuce.
  KELP (low shore, bared only at springs): glossy dark-brown straps lying
  together in curving bundles, amber where the light catches them.
  BARE ROCK (high shore): pale grey, crusted white with barnacles in patches,
  split by meandering cracks, a periwinkle here and there.
  GULLIES: slots with a pebbly floor and water down the middle, a shadowed
  wall on the lit side, weed hanging over the lip -- and they BEND. A gully
  tile is picked by which of its four neighbours are gully too, so a turn is
  drawn as a curve and a sideways jog reads as an S-bend, not a step.
  POOLS: clear water over pale stones, a dark rim, wrack fringing the edge.

WRACK, KELP AND BARE ROCK ARE CORNER TILES. The game gives every tile
corner (vertex) of the map a value from a hash -- mat or gap, crust or bare
-- and draws the tile whose four corners match (16 per family, two
variants each that differ only inside). A mat is
centred on a corner, so it spans the four tiles around it and its outline
runs across tile edges; since an edge's pixels depend only on that edge's
two corners, every neighbour meets without a seam. The shapes on screen are
laid out by the map's corners, not by the tile grid, which is what keeps the
near view from reading as a repeating tile.

Deterministic: fixed seeds, so the atlas is the same on every build.

    python3 tools/shoreart.py OUT.png     # proof sheet at 6x, needs no build
"""

import math
import random

T = 16


# ------------------------------------------------------------ the noise --

def _lattice(seed, step):
    r = random.Random(seed)
    n = T // step
    return [[r.random() for _ in range(n)] for _ in range(n)], n


def _smooth(t):
    return t * t * (3.0 - 2.0 * t)


def noise(seed, step):
    """Value noise that wraps on the 16 px tile, sampled at pixel centres, so
    it runs on unbroken from any tile's edge into the next."""
    lat, n = _lattice(seed, step)

    def f(x, y):
        gx = (x + 0.5) / step - 0.5
        gy = (y + 0.5) / step - 0.5
        i, j = math.floor(gx), math.floor(gy)
        fx, fy = _smooth(gx - i), _smooth(gy - j)
        a = lat[j % n][i % n]
        b = lat[j % n][(i + 1) % n]
        c = lat[(j + 1) % n][i % n]
        d = lat[(j + 1) % n][(i + 1) % n]
        top = a + (b - a) * fx
        bot = c + (d - c) * fx
        return top + (bot - top) * fy
    return f


def _hash(seed, x, y):
    h = (seed * 0x9E3779B1 ^ (x * 0x85EBCA77) ^ (y * 0xC2B2AE3D)) & 0xFFFFFFFF
    h ^= h >> 15
    h = (h * 0x2C1B3C6D) & 0xFFFFFFFF
    h ^= h >> 12
    return (h & 0xFFFF) / 65536.0


# ------------------------------------------------------- corner fields --
#
# Corner mask: top-left 1, top-right 2, bottom-right 4, bottom-left 8.

_CORNERS = ((1, 0.0, 0.0), (2, 16.0, 0.0), (4, 16.0, 16.0), (8, 0.0, 16.0))
REACH = 15.0     # a corner's pull ends before the far edge: seams stay shared


def _inner(x, y):
    """0 at the tile's edge, 1 from three pixels in."""
    e = min(x, y, T - 1 - x, T - 1 - y)
    return min(1.0, max(0.0, e / 3.0))


def corner_field(cm, wobble, amp, own=None, own_amp=0.0):
    """Each set corner pulls the field up near it; a noise that wraps on the
    tile (so it runs on across every edge) roughens the outline. A variant's
    OWN noise works only inside, fading out before the edge, so two variants
    of one corner mask differ in the middle and still share every seam."""
    g = [[0.0] * T for _ in range(T)]
    for y in range(T):
        for x in range(T):
            px, py = x + 0.5, y + 0.5
            f = 0.0
            for bit, cx, cy in _CORNERS:
                if cm & bit:
                    d = math.hypot(px - cx, py - cy) / REACH
                    if d < 1.0:
                        f += 1.0 - d * d
            f += amp * (wobble(x, y) - 0.5)
            if own is not None:
                f += own_amp * _inner(x, y) * (own(x, y) - 0.5)
            g[y][x] = f
    return g


def _f(g, x, y):
    """The field, clamped at the tile's edge (a neighbour's own pixels carry
    on the same way, so a shading lookup one pixel out is near enough)."""
    return g[min(T - 1, max(0, y))][min(T - 1, max(0, x))]


# ------------------------------------------------------------ the wrack --
#
# A mat where the field passes MAT_T. Lit at its top-left edge (t, a bladder
# x), dark at its bottom-right (n, K), throwing a K shadow onto the rock
# below-right of it. Higher contours of the same field crease the mat into
# lumps. Rock between mats is wet D/M with a glint of sheeting water.

MAT_T = 0.62


def _mat_fleck(h):
    """The body of a mat: brown fronds, a bladder, a scrap of sea lettuce."""
    if h < 0.04:
        return "x"
    if h < 0.065:
        return "h"
    if h < 0.30:
        return "n"
    if h < 0.45:
        return "t"
    return "N"


def wrack(cm, v=0, seed=0):
    g = corner_field(cm, noise(101, 4), 0.8, noise(150 + v, 4), 2.0)
    rows = []
    for y in range(T):
        row = []
        for x in range(T):
            h = _hash(140 + cm + v * 17 + seed * 31, x, y)
            f = _f(g, x, y)
            ul = _f(g, x - 1, y - 1)
            dr = _f(g, x + 1, y + 1)
            if f <= MAT_T:
                if ul > MAT_T:
                    ch = "K"
                else:
                    ch = "L" if h < 0.05 else ("M" if h < 0.45 else "D")
            elif dr <= MAT_T:
                ch = "K" if h < 0.5 else "n"
            elif ul <= MAT_T + 0.08:
                ch = "x" if h < 0.25 else "t"
            elif abs(f - 1.0) < 0.07 or abs(f - 1.45) < 0.07:
                ch = "n" if ul < f else "t"       # a crease between two lumps
            else:
                ch = _mat_fleck(h)
            row.append(ch)
        rows.append(row)
    return rows


# -------------------------------------------------------------- the kelp --
#
# Where the field is up, straps: contour bands of a slow wrapped field lie
# side by side and bend together, amber (x, u) along one edge, dark (n, K)
# along the other. Where it is down, the dark rock and water between bundles.

def kelp(cm, v=0):
    g = corner_field(cm, noise(201, 4), 0.6, noise(250 + v, 4), 1.2)
    lie = noise(202, 8)
    bend = noise(260 + v, 8)
    rows = []
    for y in range(T):
        row = []
        for x in range(T):
            h = _hash(230 + cm + v * 17, x, y)
            f = _f(g, x, y)
            if f <= 0.45:
                row.append("C" if h < 0.015 else ("K" if h < 0.6 else "n"))
                continue
            t = (lie(x, y) * 6.0 + 2.0 * _inner(x, y) * (bend(x, y) - 0.5) + 0.35 * f) % 1.0
            if t < 0.16:
                ch = "K"
            elif t < 0.30:
                ch = "x" if h < 0.6 else "u"      # the gloss along a strap's edge
            elif t < 0.75:
                ch = "N" if h < 0.18 else ("u" if h < 0.24 else "n")
            else:
                ch = "n" if h < 0.7 else "K"
            row.append(ch)
        rows.append(row)
    return rows


# --------------------------------------------------------- the bare rock --
#
# Crust where the field is up: white barnacle cones (W b p) crowded with
# dark pits (K). Bare pale rock (L B P) elsewhere. Cracks follow one low
# contour of the field, so they wander between the crusts rather than rule
# a grid, and a periwinkle sits in the odd one.

def bare(cm, v=0):
    g = corner_field(cm, noise(301, 4), 0.8, noise(350 + v, 4), 1.4)
    rows = []
    for y in range(T):
        row = []
        for x in range(T):
            h = _hash(330 + cm + v * 17, x, y)
            f = _f(g, x, y)
            if abs(f - 0.22) < 0.045:
                ch = "D" if _f(g, x - 1, y - 1) > f else "M"
                if h > 0.97:
                    ch = "n"
            elif f > 0.62:
                ch = ("K" if h < 0.03 else ("W" if h < 0.20 else
                      ("b" if h < 0.48 else ("p" if h < 0.85 else "P"))))
            elif f > 0.52:
                ch = "p" if h < 0.3 else ("P" if h < 0.6 else "L")
            else:
                ch = "P" if h < 0.18 else ("B" if h < 0.40 else "L")
            row.append(ch)
        rows.append(row)
    return rows


# ----------------------------------------------------- gullies and pools --
#
# Neighbour mask: N 1, E 2, S 4, W 8. A channel meets each joined edge
# centred at 8, half-width GULLY_HW, so any two joined tiles line up. Their
# ground is all-mat wrack (corner mask 15): the game sets every corner that
# touches a gully or pool to "mat", so the wrack around them agrees.

GULLY_HW = 4.0
N_, E_, S_, W_ = 1, 2, 4, 8
_DIRS = ((N_, 0.0, -1.0), (E_, 1.0, 0.0), (S_, 0.0, 1.0), (W_, -1.0, 0.0))
_OPP = {N_: S_, S_: N_, E_: W_, W_: E_}


def _gully_d(mask, px, py):
    """Signed distance-ish to the channel edge (negative inside)."""
    cx = cy = 8.0
    bits = [b for b, _, _ in _DIRS if mask & b]
    best = 99.0
    turns = {N_ | E_: (16.0, 0.0), E_ | S_: (16.0, 16.0),
             S_ | W_: (0.0, 16.0), W_ | N_: (0.0, 0.0)}
    if len(bits) == 2 and mask in turns:
        # A TURN IS A CURVE: an arc about the shared corner through both
        # edge midpoints.
        ox, oy = turns[mask]
        return abs(math.hypot(px - ox, py - oy) - 8.0) - GULLY_HW
    # A WIDE GULLY: joined on three sides means a neighbour runs alongside,
    # so fill toward it edge to edge.
    for b, dx, dy in _DIRS:
        side = [s for s, _, _ in _DIRS if s not in (b, _OPP[b])]
        if (mask & b) and (mask & side[0]) and (mask & side[1]):
            if (dx > 0 and px >= cx) or (dx < 0 and px < cx) or \
               (dy > 0 and py >= cy) or (dy < 0 and py < cy):
                best = min(best, -1.0)
    for b, dx, dy in _DIRS:
        if not mask & b:
            continue
        # an arm from the centre to the edge
        if dx != 0:
            if (px - cx) * dx >= 0:
                best = min(best, abs(py - cy) - GULLY_HW)
        elif (py - cy) * dy >= 0:
            best = min(best, abs(px - cx) - GULLY_HW)
    r = GULLY_HW if len(bits) > 1 else GULLY_HW - 0.5
    return min(best, math.hypot(px - cx, py - cy) - r)


def _inside(dist_fn, mask, x, y, seed):
    px, py = x + 0.5, y + 0.5
    d = dist_fn(mask, px, py)
    e = min(px, py, T - px, T - py)
    if e > 1.5:
        d += (_hash(seed, x, y) - 0.5) * 1.4   # a ragged lip, never at the seam
    return d < 0.0


def _gully_fill_d(mask, px, py):
    """A wide gully's body: water to every joined edge, a lip along each edge
    that is not joined, the outer corner rounded."""
    best = -3.0
    lip = GULLY_HW - 0.5
    for b, dx, dy in _DIRS:
        if mask & b:
            continue
        # distance in from this unjoined edge
        e = {N_: py, S_: T - py, W_: px, E_: T - px}[b]
        best = max(best, lip - e)
    # the outer corner of a turn swept round wide, so a stair of wide gully
    # reads as a bank that curves, not as steps
    turns = {N_ | E_: (0.0, 16.0), E_ | S_: (0.0, 0.0),
             S_ | W_: (16.0, 0.0), W_ | N_: (16.0, 16.0)}
    if mask in turns:
        ox, oy = turns[mask]
        r = 8.0
        cx = ox + (lip + r) * (1 if ox == 0.0 else -1)
        cy = oy + (lip + r) * (1 if oy == 0.0 else -1)
        if (px - cx) * (ox - cx) > 0 and (py - cy) * (oy - cy) > 0:
            best = max(best, math.hypot(px - cx, py - cy) - r)
    return best


def gully(mask, v, fill=False):
    """`fill`: this tile is one corner of a wide gully -- its two joined
    neighbours and the one between them are gully too -- so it is body, not
    a bend."""
    ground = wrack(15, 0, 1 + v)
    seed = 400 + mask * 7 + v
    wide = fill or bin(mask).count("1") >= 3
    dist = _gully_fill_d if wide else _gully_d

    def ins(x, y):
        return _inside(dist, mask, x, y, seed)
    rows = []
    for y in range(T):
        row = []
        for x in range(T):
            h = _hash(seed + 1, x, y)
            if not ins(x, y):
                ch = ground[y][x]
                # wrack hangs over the lip
                if (ins(x + 1, y) or ins(x, y + 1)) and h < 0.5:
                    ch = "n"
                row.append(ch)
                continue
            if not ins(x, y - 1) or not ins(x - 1, y):
                ch = "K"                        # the wall in shadow
            elif not ins(x, y + 1) or not ins(x + 1, y):
                ch = "D"                        # the lit wall
            elif dist(mask, x + 0.5, y + 0.5) < -2.0:
                ch = "X" if h < 0.12 else "C"   # the water left in its bed
            else:
                ch = ("k" if h < 0.3 else ("i" if h < 0.45 else
                      ("M" if h < 0.75 else "D")))   # pebbles and wet shingle
            row.append(ch)
        rows.append(row)
    return rows


def _pool_d(mask, px, py):
    cx = cy = 8.0
    best = math.hypot(px - cx, py - cy) - 5.5
    for b, dx, dy in _DIRS:
        if not mask & b:
            continue
        if dx != 0 and (px - cx) * dx >= 0:
            best = min(best, abs(py - cy) - 5.0)
        if dy != 0 and (py - cy) * dy >= 0:
            best = min(best, abs(px - cx) - 5.0)
    return best


def pool(mask):
    ground = wrack(15, 0, 3 + mask % 2)
    seed = 500 + mask * 11
    stones = noise(510 + mask, 4)

    def ins(x, y):
        px, py = x + 0.5, y + 0.5
        d = _pool_d(mask, px, py)
        e = min(px, py, T - px, T - py)
        if e > 1.5:
            ang = math.atan2(py - 8.0, px - 8.0)
            d += 0.9 * math.sin(3 * ang + mask) + (_hash(seed, x, y) - 0.5) * 0.8
        return d < 0.0
    rows = []
    for y in range(T):
        row = []
        for x in range(T):
            h = _hash(seed + 1, x, y)
            if not ins(x, y):
                ch = ground[y][x]
                near = ins(x + 1, y) or ins(x - 1, y) or ins(x, y + 1) or ins(x, y - 1)
                if near:
                    ch = "x" if h < 0.25 else ("N" if h < 0.7 else "n")   # the fringe
                row.append(ch)
                continue
            if not ins(x, y - 1) or not ins(x - 1, y):
                ch = "K"
            elif stones(x, y) > 0.62:
                ch = "P" if h < 0.6 else "B"      # pale stones under clear water
            elif h < 0.08:
                ch = "R"
            else:
                ch = "A" if stones(x, y) > 0.45 else "X"
            row.append(ch)
        rows.append(row)
    return rows


# ------------------------------------------------------------ the list --

def _s(rows):
    return ["".join(r) for r in rows]


def sprites():
    """(NAME, 16 rows) in atlas order. draw_world.c indexes these families:
    WRACK_<corners>_<v>, KELP_.., BARE_.. (corner mask 0-15, two variants:
    corners * 2 + v), GULLY_<joins>_<v> (joins * 2 + v), GULLY_F<turn>_<v>
    (the four turns filled, in the order 3 6 12 9), POOL_<joins>."""
    out = []
    for fam, fn in (("WRACK", wrack), ("KELP", kelp), ("BARE", bare)):
        for cm in range(16):
            for v in range(2):
                out.append((f"{fam}_{cm}_{v}", _s(fn(cm, v))))
    for m in range(16):
        for v in range(2):
            out.append((f"GULLY_{m}_{v}", _s(gully(m, v))))
    for m in (3, 6, 12, 9):
        for v in range(2):
            out.append((f"GULLY_F{m}_{v}", _s(gully(m, v, True))))
    for m in range(16):
        out.append((f"POOL_{m}", _s(pool(m))))
    return out


if __name__ == "__main__":
    import sys
    import pack2bin
    import peopleart
    tiles = sprites()
    Z, PER = 6, 16
    rows_n = (len(tiles) + PER - 1) // PER
    W, H = PER * (T * Z + 2), rows_n * (T * Z + 2)
    img = [[(20, 20, 24)] * W for _ in range(H)]
    for n, (name, rows) in enumerate(tiles):
        ox, oy = (n % PER) * (T * Z + 2), (n // PER) * (T * Z + 2)
        leg = pack2bin.SHORE_LEG[name.split("_")[0]]   # the guide's colours
        for y, line in enumerate(rows):
            for x, ch in enumerate(line):
                c = peopleart.PALETTE[leg[ch]]
                rgb = ((c >> 16) & 255, (c >> 8) & 255, c & 255)
                for yy in range(Z):
                    for xx in range(Z):
                        img[oy + y * Z + yy][ox + x * Z + xx] = rgb
    pack2bin.png_write(sys.argv[1], W, H,
                       [b"".join(bytes(p + (255,)) for p in r) for r in img])
