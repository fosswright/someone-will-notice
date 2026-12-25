#!/usr/bin/env python3
"""groundart -- the ground and the water, in the house style (imported by pack2bin).

Every colour is an exact member of the style guide's palette
(peopleart.PALETTE), named. Nothing here snaps.

THE GROUND IS FAMILIES, AND THE FAMILIES MEET ON A DUAL GRID. A cell of
open ground draws one family's texture: the sea, a creek bed, mud flats,
sand flats, the three ranks of a levee, marsh, dry sand. Where two cells
of different family (or the same family at different water depths) meet,
the line between them is not the tile's side:

  * A CONVEX CORNER IS CUT. A cell whose two neighbours round one corner
    are both "other" loses that corner's outer triangle to them (TRI), the
    marching-squares rule, so a creek running diagonally across the grid
    is drawn as a diagonal band and not as a staircase of squares: the
    creek must not step like a ditch. The end of a shape is cut ROUND, a
    step in a slanting line nearly straight (SHAPES), and either meets each
    side at one of two places (MEET), picked by a hash of the edge that
    both its cells agree on. A straight cut through the midpoints drew
    every pond as a ruled diamond and every lone tile as a small one.
  * A STRAIGHT SIDE WOBBLES. Each shared edge has one wobble (picked by a
    hash of the edge, so both cells agree); where it bulges into a cell,
    that cell draws its neighbour's texture there (EDGE pieces, per half
    edge, so a half next to a cut corner can be left straight).

A piece is drawn by the cell it lies in, in the NEIGHBOUR's family and
with the neighbour's tint (dry, damp or under water), so the pieces carry
the neighbour's texture continuously across the edge: every texture wraps
on the 16 px tile, and pieces are cut from variant 0.

Water is not a colour laid over the ground. A cell under water draws its
own ground family through the renderer's WET lookup (a ramp onto the sea's
colours, tables below): wading water keeps the bed's texture in sea4/sea5,
water over your head flattens to sea2, the open sea is its own family in
sea1/sea2. Damp ground is the DAMP lookup (sand onto the mud ramp).

    python3 tools/groundart.py OUT.png     # proof sheet at 4x, no build
"""

import math

import peopleart
import shoreart

T = 16
PAL = peopleart.PALETTE

noise = shoreart.noise
_hash = shoreart._hash
_inner = shoreart._inner


def grid(fill=None):
    return [[fill] * T for _ in range(T)]


# ------------------------------------------------------------- families --
#
# In rank order, lowest first: where two meet, rank decides nothing about
# the shape (the cut and the wobble are symmetric) but the renderer orders
# classes by (depth, rank) to pick which neighbour fills a cut corner.
FAMILIES = ("SEA", "CREEK", "MUD", "FLAT", "TOE", "BANK", "CREST", "MARSH",
            "SAND")
N_BASE = 4          # base variants per family
QUADS = ("NE", "SE", "SW", "NW")
DIRS = ("N", "E", "S", "W")


def _quiet(v, seed, base, patch=None, flecks=(), patch_at=0.74, own_seed=None):
    """A quiet ground (the guide: base colour, sparse flecks, backdrop only).
    `patch`: a colour laid in soft broken patches where a wrapped noise is
    high; `flecks`: (colour, share) single pixels. Variants differ only away
    from the tile's edge, so every variant meets every other seamlessly."""
    # patches are each variant's own and fade out before the edge, so they
    # never meet a neighbour's and never repeat from tile to tile
    own = noise(own_seed if own_seed is not None else seed + 1 + v * 13, 4)
    g = grid()
    for y in range(T):
        for x in range(T):
            inner = _inner(x, y)
            f = own(x, y) * (0.55 + 0.45 * inner)
            # single-pixel flecks need no seam, so each variant scatters its
            # own everywhere: no fleck repeats from tile to tile
            h = _hash(seed * 7 + v * 3, x, y)
            c = base
            if patch and f > patch_at and _hash(seed * 7 + 1 + v, x, y) < 0.65:
                c = patch
            acc = 0.0
            for col, share in flecks:
                acc += share
                if h < acc:
                    c = col
                    break
            g[y][x] = c
    return g


def _tex_sand(v):
    """Dry sand above the tide: sand2, a soft drift of sand3, sparse grains."""
    return _quiet(v, 11, "sand2", "sand3",
                  (("sand3", 0.04), ("sand1", 0.03), ("stone3", 0.006),
                   ("sand4", 0.006)))


def _tex_flat(v):
    """Sand flats between the tides: sand2 with the ebb's ripple marks as
    short broken sand1 dashes lying along the shore, which the damp lookup
    keeps as mud2 on mud3 and wading water as sea3 on sea4."""
    g = _quiet(v, 31, "sand2", None,
               (("sand3", 0.03), ("sand1", 0.015), ("stone4", 0.006)))
    for k in range(7):
        x = int(_hash(35 + v, k, 0) * 16)
        y = int(_hash(36 + v, k, 0) * 16)
        for i in range(2 + int(_hash(37 + v, k, 0) * 3)):
            g[y][(x + i) % T] = "sand1"
    return g


def _tex_mud(v):
    """Mud flats: mud3 dried pale on top, soft mud2 where it holds water,
    worm casts (a mud1 hole, a sand0 coil)."""
    return _quiet(v, 51, "mud3", "mud2",
                  (("mud1", 0.02), ("sand0", 0.025), ("stone4", 0.004)))


def _tex_creek(v):
    """A creek's bed when the water is out: mud2, mud1 runnels, a shell."""
    return _quiet(v, 71, "mud2", "mud1",
                  (("mud3", 0.03), ("mud1", 0.02), ("stone3", 0.006)),
                  patch_at=0.66)


def _tex_levee(rank, v):
    """A sediment bank, highest at the creek: the coarse fraction dropped
    first: three ranks of falling brightness away from the creek (the old
    rule: the crest palest and grittiest), TOE nearly the ground it fades
    into."""
    base, patch, grains = {
        "CREST": ("sand3", "sand2", (("stone3", 0.06), ("stone4", 0.04), ("sand1", 0.03))),
        "BANK": ("sand2", "sand3", (("stone3", 0.04), ("sand1", 0.03), ("sand4", 0.01))),
        "TOE": ("sand2", "sand1", (("sand1", 0.04), ("stone3", 0.015))),
    }[rank]
    return _quiet(v, 91 + len(rank) * 5, base, patch, grains)


def _tex_marsh(v):
    """Salt marsh, the ground only the springs reach: dark earth under the
    turf (the tufts are an overlay the season turns), a green scrap."""
    return _quiet(v, 121, "sand2", "sand1",
                  (("mud3", 0.04), ("green2", 0.02), ("sand1", 0.03)), patch_at=0.62)


def _tex_sea(v):
    """The open sea, deeper than anything on the flats: sea2, broken swell
    lines in sea1 and a rare sea3 lift."""
    g = _quiet(v, 141, "sea2", None, (("sea3", 0.015),))
    wob = noise(143, 8)
    for y in range(T):
        for x in range(T):
            t = ((x + 4 * y) * 2 / 16.0 + 0.4 * wob(x, y)) % 1.0
            if t < 0.08 and _hash(144, x, y) < 0.8:
                g[y][x] = "sea1"
    return g


def texture(fam, v=0):
    if fam == "SAND":
        return _tex_sand(v)
    if fam == "FLAT":
        return _tex_flat(v)
    if fam == "MUD":
        return _tex_mud(v)
    if fam == "CREEK":
        return _tex_creek(v)
    if fam in ("CREST", "BANK", "TOE"):
        return _tex_levee(fam, v)
    if fam == "MARSH":
        return _tex_marsh(v)
    if fam == "SEA":
        return _tex_sea(v)
    raise ValueError(fam)


# ---------------------------------------------------------------- masks --

# 1 is a straight cut, 2 a quarter circle
SHAPES = {"R": 1.65,    # the end of something: round, not a ball
          "S": 1.12}    # a step in a slanting line: the slant, hardly bowed
MEET = (5, 11)  # where along a side a cut can start; WOBBLE is 0 between them
# every cut in the pieces' order: shape, quadrant, and the two meets
CUTS = [(k, q, a, b) for k in "RS" for q in QUADS
        for a in range(2) for b in range(2)]


def tri_mask(k, q, a, b):
    """The outer corner of quadrant q, in shape k. `a` and `b` pick where it meets the
    quadrant's two sides, in draw_world.c's QS1, QS2 order: NE = N E,
    SE = E S, SW = S W, NW = W N. What the cell keeps is a rounded, uneven
    corner; the unevenness dies out at both ends so the pieces still join."""
    ew, ns = (MEET[b], MEET[a]) if q in ("NE", "SW") else (MEET[a], MEET[b])
    east, north = q in ("NE", "SE"), q in ("NE", "NW")
    rx = float(T - ns) if east else float(ns)     # the corner's two reaches
    ry = float(ew) if north else float(T - ew)
    p = SHAPES[k]
    bump = noise(610 + QUADS.index(q) * 7 + a * 2 + b, 4)
    m = grid(False)
    for y in range(T):
        for x in range(T):
            u = ((x + 0.5 - ns) if east else (ns - x - 0.5)) / rx
            v = ((ew - y - 0.5) if north else (y + 0.5 - ew)) / ry
            if u <= 0.0 or v <= 0.0:
                continue
            mid = 2.0 * min(u, v) / (u + v)       # 0 at the ends, 1 halfway
            r = (u ** p + v ** p) ** (1.0 / p)
            m[y][x] = r > 1.0 + 0.34 * mid * (bump(x, y) - 0.5)
    return m


# The edge wobble, per variant: how far (px) the SOUTH/EAST cell's side of
# the line bulges north/west (negative) or the NORTH/WEST cell's bulges
# south/east (positive), at each position along the edge. Zero at the ends
# and from MEET to MEET, so pieces meet the corners and the cuts exactly;
# one hump per half.
WOBBLE = (
    (0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, -1, -1, 0, 0),
    (0, 0, -1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0),
)


def edge_mask(d, half, v):
    """Pixels of THIS cell taken by its neighbour on side d, along half
    `half` (0 = the west/north half of the edge), edge variant v."""
    w = WOBBLE[v]
    m = grid(False)
    for t in range(T):
        if (t < 8) != (half == 0):
            continue
        a = w[t]
        if d == "N":        # this cell is south of the edge: north bulges in
            for y in range(max(0, a)):
                m[y][t] = True
        elif d == "S":      # this cell is north of the edge
            for y in range(T - max(0, -a), T):
                m[y][t] = True
        elif d == "W":
            for x in range(max(0, a)):
                m[t][x] = True
        else:               # E
            for x in range(T - max(0, -a), T):
                m[t][x] = True
    return m


_BAYER4 = ((0, 8, 2, 10), (12, 4, 14, 6), (3, 11, 1, 9), (15, 7, 13, 5))
_FRINGE_DENSITY = (8, 6, 4, 2)   # of 16, from the edge inward


def fringe_mask(d):
    """The damp ramp's feathered seam: the neighbour's shade dithered in
    along side d, half the pixels at the seam thinning to none."""
    m = grid(False)
    for k, dens in enumerate(_FRINGE_DENSITY):
        for t in range(T):
            x, y = {"N": (t, k), "S": (t, T - 1 - k),
                    "W": (k, t), "E": (T - 1 - k, t)}[d]
            if _BAYER4[y % 4][x % 4] < dens:
                m[y][x] = True
    return m


def cut_name(c):
    return "%s%s%d%d" % c


def masked(tex, mask):
    return [[tex[y][x] if mask[y][x] else None for x in range(T)]
            for y in range(T)]


def family_sprites(fam):
    """The family's block, in the order draw_world.c indexes:
    B0..B3, T<shape><quad><a><b> x32 (CUTS), E<dir><half><v> x16 (dir N E S W),
    D<dir> x4 (the damp fringe)."""
    out = []
    for v in range(N_BASE):
        out.append((f"FAM_{fam}_B{v}", texture(fam, v)))
    t0 = texture(fam, 0)
    for c in CUTS:
        out.append((f"FAM_{fam}_T{cut_name(c)}", masked(t0, tri_mask(*c))))
    for d in DIRS:
        for half in range(2):
            for v in range(2):
                out.append((f"FAM_{fam}_E{d}{half}{v}",
                            masked(t0, edge_mask(d, half, v))))
    for d in DIRS:
        out.append((f"FAM_{fam}_D{d}", masked(t0, fringe_mask(d))))
    return out


N_TRI = len(CUTS)
FAM_STRIDE = N_BASE + N_TRI + 16 + 4


# ------------------------------------------------------ water surfaces --

def _strokes(seed, n, cols, lens=(2, 3)):
    g = grid()
    r = _hash
    for k in range(n):
        x = int(r(seed, k, 1) * 13)
        y = int(r(seed, k, 2) * 16)
        ln = lens[int(r(seed, k, 3) * len(lens))]
        for i in range(ln):
            g[y][(x + i) % T] = cols[0] if i < ln - 1 else cols[1]
    return g


def glint(frame):
    """Light on deep water: a few short sea5 strokes with a sea6 end, moved
    between the two frames."""
    return _strokes(200 + frame * 17, 4, ("sea5", "sea6"))


def bed(look, frame):
    """Wading water: light lines on the bed you can still see (the bed's
    own ripples show through the wet lookup), swaying two px a frame."""
    g = grid()
    wob = noise(210 + look, 8)
    for y in range(T):
        for x in range(T):
            t = ((x + 3 * y + frame * 2) * 2 / 16.0 + 0.5 * wob(x, y)
                 + look * 0.5) % 1.0
            if 0.46 < t < 0.52 and _hash(220 + look, x, y) < 0.7:
                g[y][x] = "sea5"
    return g


def sheen(v):
    """Sand the water has only just left: streaks of sea5 sheen lying along
    the ebb, on the mud2 the damp lookup makes of it."""
    g = grid()
    for k in range(3):
        y = (2 + 5 * k + 3 * v) % T
        x0 = int(_hash(230 + v, k, 0) * 8)
        ln = 4 + int(_hash(231 + v, k, 0) * 5)
        for i in range(ln):
            yy = (y + (1 if (i + k) % 5 == 4 else 0)) % T
            g[yy][(x0 + i) % T] = "sea5" if i not in (0, ln - 1) else "sea4"
    return g


def foam_edge(d, half, v, frame):
    """Surf on the flood's leading edge, along the water cell's side d:
    on the first row of water past the edge's wobble, broken, with a
    second row and a bubble or two behind it on frame 1."""
    w = WOBBLE[v]
    g = grid()
    for t in range(T):
        if (t < 8) != (half == 0):
            continue
        a = w[t]
        # depth (px from the edge) of the first water pixel
        first = max(0, a) if d in ("N", "W") else max(0, -a)
        h = _hash(300 + v * 4 + frame, t, {"N": 0, "E": 1, "S": 2, "W": 3}[d])
        rows = [(first, "surf")]
        if frame == 1 or h < 0.5:
            rows.append((first + 1, "sea6" if h < 0.7 else "surf"))
        if h > 0.85:
            rows.append((first + 3, "sea6"))
        for k, c in rows:
            if frame == 0 and h < 0.12:
                continue                     # broken, not ruled
            x, y = {"N": (t, k), "S": (t, T - 1 - k),
                    "W": (k, t), "E": (T - 1 - k, t)}[d]
            g[y][x] = c
    return g


def foam_tri(cut, frame, inside=False):
    """Surf along a cut corner, on the water side: in the cell that is water
    where the land took its corner, or (`inside`) in the cell that is land
    where the water did."""
    m = tri_mask(*cut)
    if inside:
        m = [[not v for v in row] for row in m]
    g = grid()
    for y in range(T):
        for x in range(T):
            if m[y][x]:
                continue
            near = any(0 <= x + dx < T and 0 <= y + dy < T and m[y + dy][x + dx]
                       for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
            if near:
                h = _hash(320 + frame, x, y)
                if frame == 0 and h < 0.12:
                    continue
                g[y][x] = "surf" if h < 0.8 else "sea6"
            elif frame == 1:
                # one pixel further out on the second frame
                near2 = any(0 <= x + dx < T and 0 <= y + dy < T and m[y + dy][x + dx]
                            for dx, dy in ((2, 0), (-2, 0), (0, 2), (0, -2)))
                if near2 and _hash(330, x, y) < 0.5:
                    g[y][x] = "sea6"
    return g


WASH_REACH = (2, 4, 6)     # px past the water's edge, per frame


def _wash_px(g, x, y, k, reach, frame, key):
    """One pixel of the run-up, k px past the water's edge: a sparse sea6
    film that lets the sand through (damp must not read as water),
    densest against the water, and a broken surf lip at its reach. No row
    is solid, and the film is scattered, not an ordered dither (which read
    as a net laid over the flats), so the water's own edge is the only
    line."""
    if k == reach - 1:
        if _hash(341 + frame, key, k) < 0.5:
            g[y][x] = "surf" if _hash(342, key, frame) < 0.4 else "sea6"
    elif _hash(343 + frame, x, y) < (0.3 if k < 2 else 0.1):
        g[y][x] = "sea6"


def wash(d, half, v, frame):
    """The run-up on dry ground the rising water will take, along half
    `half` of side d: it starts where the edge's wobble puts the water
    (edge variant v, as the ground pieces and the foam draw it) and runs
    in three reaches. The lip wanders so a run of cells is not ruled."""
    w = WOBBLE[v]
    g = grid()
    for t in range(T):
        if (t < 8) != (half == 0):
            continue
        a = w[t]
        k0 = max(0, a) if d in ("N", "W") else max(0, -a)
        r = WASH_REACH[frame] + int(round(1.2 * math.sin((t + 5 * frame) * 0.7)))
        r = max(1, min(T - 1 - k0, r))
        for k in range(r):
            x, y = {"N": (t, k0 + k), "S": (t, T - 1 - k0 - k),
                    "W": (k0 + k, t), "E": (T - 1 - k0 - k, t)}[d]
            _wash_px(g, x, y, k, r, frame, t * 4 + DIRS.index(d))
    return g


def wash_tri(cut, frame):
    """The run-up along a cut corner's diagonal, where the water holds the
    corner: the same film and lip, measured from the cut."""
    m = tri_mask(*cut)
    g = grid()
    reach = WASH_REACH[frame]
    cut = [(xx, yy) for yy in range(T) for xx in range(T) if m[yy][xx]]
    for y in range(T):
        for x in range(T):
            if m[y][x]:
                continue
            k = min(max(abs(x - xx), abs(y - yy)) for xx, yy in cut) - 1
            r = reach + int(round(1.2 * math.sin((x - y + 5 * frame) * 0.7)))
            if 0 <= k < r:
                _wash_px(g, x, y, k, r, frame, x * 16 + y)
    return g


# ------------------------------------------------------ foam round a wader --
#
# A person standing in water gets the flood edge's foam: a ring at the feet
# (row 15 of the figure's lower cell), its back arc drawn before the figure
# and its front arc after, two frames on the glints' clock.

def _ring(front, frame):
    g = grid()
    cx, cy, rx, ry = 7.5, 14.0, 6.5 + 0.5 * frame, 1.8
    for y in range(T):
        for x in range(T):
            dx, dy = (x + 0.5 - cx) / rx, (y + 0.5 - cy) / ry
            d = dx * dx + dy * dy
            if 0.55 < d < 1.35 and ((y + 0.5 >= cy) == front):
                h = _hash(360 + frame, x, y)
                if h < 0.85:
                    g[y][x] = "surf" if h < 0.6 else "sea6"
    return g


def splash(frame):
    """A step into water: spray thrown up and out round the feet, hollow in
    the middle so the boots still show; three frames, rising then falling."""
    g = grid()
    pts = {
        0: [(6, 10), (9, 10), (5, 11), (10, 11), (4, 12), (11, 12), (3, 13),
            (12, 13), (2, 14), (13, 14), (3, 15), (4, 15), (11, 15), (12, 15)],
        1: [(2, 6), (13, 6), (5, 9), (10, 9), (4, 10), (11, 10), (2, 11),
            (13, 11), (1, 12), (14, 12), (0, 13), (15, 13), (2, 15), (3, 15),
            (12, 15), (13, 15)],
        2: [(2, 8), (13, 8), (1, 10), (14, 10), (0, 12), (15, 12), (1, 14),
            (14, 14), (2, 15), (13, 15)],
    }[frame]
    for k, (x, y) in enumerate(pts):
        g[y][x] = "surf" if (k + frame) % 3 else "sea6"
        if frame < 2 and y + 1 < T and g[y + 1][x] is None and k % 2 == 0:
            g[y + 1][x] = "sea5"
    return g


# ------------------------------------------------- the season on the ground --
#
# Frost and snow on cold coasts in the dark season, on dry ground only (the
# tide takes it off the flats). Tufts and turf are drawn through the plant
# remap, so they green up and brown off with the grass and the reeds.

def frost(v):
    """Rime: single crystals and small stars of bone and stone5."""
    g = grid()
    for y in range(T):
        for x in range(T):
            h = _hash(400 + v, x, y)
            if h < 0.07:
                g[y][x] = "bone"
            elif h < 0.13:
                g[y][x] = "stone5"
    for k in range(3):
        x = 2 + int(_hash(410 + v, k, 0) * 12)
        y = 2 + int(_hash(411 + v, k, 0) * 12)
        for dx, dy in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1)):
            g[y + dy][x + dx] = "bone"
    return g


SNOW_N = 8     # variants, picked by tile hash


def snow(v):
    """Snow lying: solid bone, so a snowfield has no seams and nothing under
    it needs drawing. What breaks it up is placed by each variant's own
    hash anywhere in the tile, never at its middle by rule, so the field
    shows no grid: sparse stone5 grains, short wind-laid drift shadows, and
    in a few variants a stone or a stalk showing through."""
    g = grid("bone")
    for y in range(T):
        for x in range(T):
            if _hash(430 + v, x, y) < 0.03:
                g[y][x] = "stone5"
    for k in range(int(_hash(440 + v, 0, 0) * 3)):
        x = 1 + int(_hash(441 + v, k, 0) * 10)
        y = 1 + int(_hash(442 + v, k, 0) * 14)
        for i in range(2 + int(_hash(443 + v, k, 0) * 4)):
            g[y][x + i] = "stone5"
    if v in (2, 5):
        x = 2 + int(_hash(450 + v, 0, 0) * 11)
        y = 3 + int(_hash(451 + v, 0, 0) * 10)
        g[y][x] = "stone3"
        g[y][x + 1] = "stone4"
        g[y + 1][x] = "stone5"
        g[y + 1][x + 1] = "stone5"
    if v in (3, 6):
        x = 2 + int(_hash(452 + v, 0, 0) * 12)
        y = 4 + int(_hash(453 + v, 0, 0) * 10)
        for k in range(3):
            g[y - k][x + (k == 2)] = "wood2" if k else "stone4"
    return g


def _tuft(g, x, y, h, lean):
    """One grass tuft, three blades from a dark foot."""
    if 0 <= y < T:
        g[y][x] = "green1"
    for b, dx in ((0, -1), (1, 0), (2, 1)):
        for k in range(1, h + (b == 1)):
            xx = x + dx * (k + 1) // 2 + (lean if k == h - 1 else 0)
            yy = y - k
            if 0 <= xx < T and 0 <= yy < T:
                g[yy][xx] = "green4" if (k == h - 1 and dx <= 0) else (
                    "green3" if dx <= 0 else "green2")


def tufts(seed, n, hmin, hmax):
    g = grid()
    for k in range(n):
        x = 2 + int(_hash(seed, k, 0) * 12)
        y = 4 + int(_hash(seed, k, 1) * 11)
        h = hmin + int(_hash(seed, k, 2) * (hmax - hmin + 1))
        _tuft(g, x, y, h, (k % 3) - 1)
    return g


# ------------------------------------------------------------- the list --

def _rows(g):
    """16 rows of legend letters (see LETTER)."""
    return ["".join("." if c is None else LETTER[c] for c in r) for r in g]


# One letter per palette colour used here, for pack2bin's exact encoding.
LETTER = {}
_ALPHA = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
for _i, _n in enumerate(PAL):
    LETTER[_n] = _ALPHA[_i]
LEGEND = {v: k for k, v in LETTER.items()}


def sprites():
    """(NAME, rows) in atlas order; rows are LEGEND letters. The families
    first, FAM_STRIDE apart in FAMILIES order."""
    out = []
    for fam in FAMILIES:
        out += family_sprites(fam)
    out += [(f"GLINT_{f}", glint(i)) for i, f in enumerate("AB")]
    out += [(f"BED_{l}{f}", bed(li, fi)) for li, l in enumerate("AB")
            for fi, f in enumerate("AB")]
    out += [(f"SHEEN_{f}", sheen(i)) for i, f in enumerate("AB")]
    # foam: FOAM_E<dir><half><v><frame>, then FOAM_T<cut><frame> and
    # FOAM_I the same, for the land cell's side of a cut
    out += [(f"FOAM_E{d}{h}{v}{f}", foam_edge(d, h, v, f))
            for d in DIRS for h in range(2) for v in range(2) for f in range(2)]
    out += [(f"FOAM_{s}{cut_name(c)}{f}", foam_tri(c, f, s == "I"))
            for s in "TI" for c in CUTS for f in range(2)]
    # the wash: WASH_E<dir><half><v>_<frame>, frames inner (draw_world.c:
    # + ((((d * 2) + half) * 2) + v) * 3 + frame), then the corner cuts
    # WASH_T<cut>_<frame>
    out += [(f"WASH_E{d}{h}{v}_{f}", wash(d, h, v, i)) for d in DIRS
            for h in range(2) for v in range(2) for i, f in enumerate("ABC")]
    out += [(f"WASH_T{cut_name(c)}_{f}", wash_tri(c, i)) for c in CUTS
            for i, f in enumerate("ABC")]
    out += [(f"SPLASH_{f}", splash(i)) for i, f in enumerate("ABC")]
    out += [(f"WADE_BACK_{f}", _ring(False, i)) for i, f in enumerate("AB")]
    out += [(f"WADE_FRONT_{f}", _ring(True, i)) for i, f in enumerate("AB")]
    out += [(f"FROST_{f}", frost(i)) for i, f in enumerate("ABCD")]
    out += [(f"SNOW_{f}", snow(i)) for i, f in enumerate("ABCDEFGH"[:SNOW_N])]
    out += [(f"TURF_{f}", tufts(500 + i, 3, 2, 3)) for i, f in enumerate("ABC")]
    out += [(f"TUFT_{f}", tufts(520 + i, 6, 2, 4)) for i, f in enumerate("ABC")]
    return [(n, _rows(g)) for n, g in out]


# --------------------------------------------------- the lookup tables --
#
# All four are ramps, not filters: a colour moves along
# its own ramp or onto the sea's, and the tables are built here from the
# palette's names so the art and the lookups cannot disagree.

def _lin(c):
    c /= 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def lightness(rgb):
    """CIE L* of a 0xRRGGBB colour."""
    r, g, b = (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255
    y = 0.2126 * _lin(r) + 0.7152 * _lin(g) + 0.0722 * _lin(b)
    return 116.0 * (y ** (1.0 / 3.0)) - 16.0 if y > 0.008856 else 903.3 * y


def _ramp_of(name):
    base = name.rstrip("0123456789")
    if name == "bone":
        return "stone"
    return base


RAMPS = {}
for _n in PAL:
    RAMPS.setdefault(_ramp_of(_n), []).append(_n)
# a ramp is dark to light; bone tops the stone ramp
RAMPS["stone"] = [f"stone{k}" for k in range(6)] + ["bone"]
SEA = RAMPS["sea"]
FIXED = {"ink", "fire", "blood", "surf", "found"}    # never shifted


def _nearest_sea(L):
    return min(SEA, key=lambda n: abs(lightness(PAL[n]) - L))


# WET: (centre, slope) per level 1..6. Wading water (4) keeps the bed's
# structure, sand2 -> sea4 with sand3 and sand1 a step either side; water
# over your head (6) flattens to sea2, so the two differ in kind -- a bed
# you can see, or not -- and in shade: DARK MEANS DEEP, over every ground.
WET_LEVELS = ((66, 1.2), (62, 1.2), (58, 1.2), (55, 1.2), (50, 0.6), (38, 0.15))
SAND2_L = None
# Mud and rock are darker than sand by more than wading water is lighter than
# deep, so on the slope above a creek you can wade drew darker than the sea
# that drowns. Their beds keep to the water's sea4 and a step below it, and
# nothing else under it goes past that step: a darker patch would be a hole.
# Only an outline does, so wreckage in the shallows keeps its shape.
_WADE = {"mud3": "sea4", "mud2": "sea4",
         "stone3": "sea4", "stone2": "sea4", "stone1": "sea4",
         "sea4": "sea4", "sea3": "sea4", "ink": "sea2", "stone0": "sea2"}
_WADE_FLOOR = "sea3"
_WADE_BY_RGB = {PAL[k]: v for k, v in _WADE.items()}


def wet_index(rgb, level):
    """Palette name the colour becomes seen through `level` of water."""
    global SAND2_L
    if SAND2_L is None:
        SAND2_L = lightness(PAL["sand2"])
    if level < len(WET_LEVELS) and rgb in _WADE_BY_RGB:
        return _WADE_BY_RGB[rgb]
    c, k = WET_LEVELS[level - 1]
    L = c + k * (lightness(rgb) - SAND2_L)
    if level < len(WET_LEVELS):
        L = max(L, lightness(PAL[_WADE_FLOOR]))
    return _nearest_sea(L)


# DAMP: sand goes onto the mud ramp (the guide: damp is mud3, just
# uncovered mud2); mud steps down its own; anything else a step down at
# the wetter levels. Levels 1..6, 6 the wettest.
_SAND_DAMP = {
    1: {"sand4": "sand3", "sand3": "sand2", "sand2": "sand1", "sand1": "sand0", "sand0": "mud2"},
    3: {"sand4": "sand1", "sand3": "sand1", "sand2": "mud3", "sand1": "mud2", "sand0": "mud1"},
    5: {"sand4": "mud3", "sand3": "mud3", "sand2": "mud2", "sand1": "mud1", "sand0": "mud0"},
}


def _step(name, k):
    r = RAMPS[_ramp_of(name)]
    return r[max(0, r.index(name) - k)]


def damp_name(name, level):
    if name in FIXED or _ramp_of(name) in ("fire",):
        return name
    band = 1 if level <= 2 else (3 if level <= 4 else 5)
    if _ramp_of(name) == "sand":
        return _SAND_DAMP[band][name]
    if _ramp_of(name) == "mud":
        return _step(name, {1: 0, 3: 0, 5: 1}[band])
    return _step(name, 0 if band == 1 else 1)


# NIGHT (the guide: each colour two steps down its ramp and one hue toward
# the sea, at the deepest). Fractional steps interpolate between members;
# below a ramp's darkest it keeps darkening by the ramp's mean step. Fire
# and the three signals keep their day colours.
NIGHT_STEPS = (1.0, 1.8, 2.6, 3.2)   # darker again; was (0.8, 1.4, 2.0, 2.5)
# Water holds the sky's light after dark and wet ground does not, so the
# sea's ramp steps half as far: at night the water stays a step lighter than
# the mud beside it, and the tide's edge can still be found at night
# (damp must never become the colour of water).
NIGHT_RAMP_SCALE = {"sea": 0.5}
NIGHT_SEA = (0.05, 0.10, 0.15, 0.20)


def _mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))


def _rgb(c):
    return ((c >> 16) & 255, (c >> 8) & 255, c & 255)


def _sea_at(L):
    """The sea ramp's colour at lightness L, interpolated."""
    pts = [(lightness(PAL[n]), _rgb(PAL[n])) for n in SEA]
    if L <= pts[0][0]:
        return _mix((0, 0, 0), pts[0][1], max(0.0, L / pts[0][0]))
    for (l0, c0), (l1, c1) in zip(pts, pts[1:]):
        if L <= l1:
            return _mix(c0, c1, (L - l0) / (l1 - l0))
    return pts[-1][1]


def night_rgb(name, level):
    rgb = _rgb(PAL[name])
    if name in FIXED or _ramp_of(name) == "fire":
        return rgb
    r = RAMPS[_ramp_of(name)]
    pos = r.index(name) - NIGHT_STEPS[level - 1] * NIGHT_RAMP_SCALE.get(_ramp_of(name), 1.0)
    if pos >= 0:
        i = int(pos)
        f = pos - i
        lo = _rgb(PAL[r[i]])
        hi = _rgb(PAL[r[min(i + 1, len(r) - 1)]])
        out = _mix(lo, hi, f)
    else:
        dark = _rgb(PAL[r[0]])
        span = (lightness(PAL[r[-1]]) - lightness(PAL[r[0]])) / max(1, len(r) - 1) \
            if len(r) > 1 else 10.0
        L0 = lightness(PAL[r[0]])
        keep = max(0.25, (L0 + pos * span) / L0) if L0 > 0 else 1.0
        out = tuple(int(v * keep) for v in dark)
    L = lightness((out[0] << 16) | (out[1] << 8) | out[2])
    return _mix(out, _sea_at(L), NIGHT_SEA[level - 1])


# PLANTS: the season on grass, reeds and trees, as index remaps of
# the greens -- the guide's and the legacy art's -- onto palette members.
PLANT_KINDS = ("AS_DRAWN", "FRESH", "BROWN", "DULL", "DRY", "TREE_WARM",
               "TREE_DULL")
_G = [f"green{k}" for k in range(6)]
_PLANT_GUIDE = {
    "FRESH": dict(zip(_G, _G[1:] + ["green5"])),
    "BROWN": dict(zip(_G, ("wood0", "wood1", "ochre0", "ochre1", "ochre2", "sand3"))),
    "DULL": dict(zip(_G, ("mud0", "mud1", "mud2", "mud3", "sand1", "sand2"))),
    "DRY": dict(zip(_G, ("wood1", "ochre0", "ochre1", "ochre2", "sand3", "sand4"))),
    "TREE_WARM": dict(zip(_G, ("green0", "green1", "green2", "ochre1", "green4", "ochre2"))),
    "TREE_DULL": dict(zip(_G, ("green0", "green0", "green1", "green2", "green3", "green4"))),
}
# The legacy greens (older vegetation, until the objects wave redraws
# it): dark G1, the tent's G2, G3, G4, and the teal.
LEGACY_GREENS = (0x2C7550, 0x4BA86D, 0x60B87E, 0x7CC787, 0x3D905B)
_PLANT_LEGACY = {
    "FRESH": ("green2", "green4", "green5", "green5", "green3"),
    "BROWN": ("wood1", "ochre1", "ochre2", "sand3", "ochre0"),
    "DULL": ("mud1", "mud3", "sand1", "sand2", "mud2"),
    "DRY": ("ochre0", "ochre2", "sand3", "sand4", "ochre1"),
    "TREE_WARM": ("green1", "green3", "ochre2", "green5", "green2"),
    "TREE_DULL": ("green1", "green2", "green3", "green4", "green1"),
}


def plant_target(kind, rgb=None, name=None):
    """The palette name a colour becomes, or None to keep it."""
    if kind == "AS_DRAWN":
        return None
    if name is not None:
        return _PLANT_GUIDE[kind].get(name)
    if rgb in LEGACY_GREENS:
        return _PLANT_LEGACY[kind][LEGACY_GREENS.index(rgb)]
    return None


# ---------------------------------------------------------------- proof --

if __name__ == "__main__":
    import sys
    from PIL import Image
    spr = sprites()
    z, per = 4, 27
    cw = T * z + 2
    rows = (len(spr) + per - 1) // per
    im = Image.new("RGB", (per * cw, rows * cw), (40, 40, 44))
    for i, (_n, r) in enumerate(spr):
        ox, oy = (i % per) * cw, (i // per) * cw
        for y, line in enumerate(r):
            for x, ch in enumerate(line):
                if ch == ".":
                    continue
                c = PAL[LEGEND[ch]]
                im.paste(((c >> 16) & 255, (c >> 8) & 255, c & 255),
                         (ox + x * z, oy + y * z, ox + x * z + z, oy + y * z + z))
    im.save(sys.argv[1] if len(sys.argv) > 1 else "ground.png")
    print(len(spr), "sprites")
