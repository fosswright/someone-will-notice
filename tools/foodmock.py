"""Food-art mocks: the current cockle bed and samphire beside
three candidate looks each, drawn against the master palette (nothing
bright), rendered on damp sand at 1x (the far zoom), 2x (near) and 4x."""
import os, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import propart
from peopleart import PALETTE
from PIL import Image, ImageDraw
from propart import canvas, put, _hash, T

OUT = sys.argv[1]

def rgb(name):
    v = PALETTE[name]; return ((v >> 16) & 255, (v >> 8) & 255, v & 255)

# ---- cockle candidates -------------------------------------------------
def cockles_big(seed=801):
    """A. Fewer, bigger shells: 5x3 ribbed ovals, a dark seat in the mud."""
    g = canvas()
    for (x, y) in ((1, 3), (7, 2), (10, 7), (3, 9), (7, 12)):
        rows = (["stone5", "bone", "bone", "bone", "stone5"],
                ["stone4", "stone5", "stone3", "stone5", "stone4"],
                [None, "stone3", "stone4", "stone3", None])
        for j, r in enumerate(rows):
            for i, c in enumerate(r):
                if c: put(g, x + i, y + j, c)
        for i in range(1, 4): put(g, x + i, y + 3, "mud0")
    return g

def cockles_patch(seed=811):
    """B. The bed reads as a patch: a dark wet oval studded with pale shells."""
    g = canvas()
    for y in range(2, 14):
        for x in range(1, 15):
            dx = (x - 7.5) / 6.5; dy = (y - 7.5) / 5.5
            if dx * dx + dy * dy <= 1.0:
                put(g, x, y, "mud1" if _hash(seed, x, y) < 0.7 else "mud0")
    for k, (x, y) in enumerate(((3, 5), (8, 4), (12, 7), (5, 9), (9, 10), (6, 12), (11, 12))):
        put(g, x, y, "bone"); put(g, x + 1, y, "stone5")
        put(g, x, y + 1, "stone4")
    return g

def cockles_heap(seed=821):
    """C. A heap: shells piled on one side, two loose beside it."""
    g = canvas()
    heap = ["...bbs....", "..bsbsb...", ".sbsbsbs..", "sbs4s4sbs.", "4s4s4s4s4."]
    leg = {"b": "bone", "s": "stone5", "4": "stone4"}
    for j, row in enumerate(heap):
        for i, ch in enumerate(row):
            if ch in leg: put(g, 2 + i, 4 + j, leg[ch])
    for i in range(2, 11): put(g, i, 9, "mud0")
    for (x, y) in ((12, 11), (4, 12)):
        put(g, x, y, "bone"); put(g, x + 1, y, "stone5"); put(g, x, y + 1, "stone4")
    return g

# ---- samphire candidates -----------------------------------------------
def samphire_fat(seed=831):
    """A. A dense low clump of fat two-pixel stems, pale beads at the tips."""
    g = canvas()
    for k, (x, h) in enumerate(((2, 5), (5, 7), (8, 6), (11, 7), (13, 4))):
        for i in range(h):
            y = 13 - i
            put(g, x, y, "green3" if i % 3 != 2 else "green4")
            put(g, x + 1, y, "green2" if i % 3 != 2 else "green3")
        put(g, x, 13 - h, "green5"); put(g, x + 1, 13 - h, "green5")
    for x in range(1, 15):
        if g[13][x]: put(g, x, 14, "green1"); put(g, x, 15, "green0")
    return g

def samphire_dark(seed=841):
    """B. A dark mass with pale beads at every joint: reads as dots on dark."""
    g = canvas()
    for y in range(7, 14):
        for x in range(2, 14):
            dx = (x - 7.5) / 6.0; dy = (y - 11) / 4.0
            if dx * dx + dy * dy <= 1.0:
                put(g, x, y, "green1" if _hash(seed, x, y) < 0.6 else "green2")
    for (x, y) in ((3, 9), (6, 7), (9, 8), (12, 9), (5, 11), (10, 11)):
        put(g, x, y, "green5"); put(g, x, y - 1, "green4")
    for x in range(1, 15):
        if g[13][x]: put(g, x, 14, "green0")
    return g

def samphire_tinged(seed=851):
    """C. The fat clump with rust at the joints (touches the guide: rust is
    cloth there). Samphire really does turn red late in the year."""
    g = samphire_fat(seed)
    for y in range(16):
        for x in range(16):
            if g[y][x] == "green4": g[y][x] = "rust2"
            if g[y][x] == "green5" and y < 9: g[y][x] = "rust2"
    return g

# ---- ground and rendering ---------------------------------------------
def ground(seed, damp=True):
    g = canvas()
    for y in range(T):
        for x in range(T):
            h = _hash(seed, x, y)
            if damp:
                put(g, x, y, "mud3" if h < 0.8 else ("mud2" if h < 0.95 else "sand1"))
            else:
                put(g, x, y, "sand2" if h < 0.85 else ("sand3" if h < 0.95 else "sand1"))
    return g

def tile(sprite, gnd, scale):
    im = Image.new("RGB", (T * scale, T * scale))
    px = im.load()
    for y in range(T):
        for x in range(T):
            c = sprite[y][x] if sprite is not None else None
            c = c or gnd[y][x]
            col = rgb(c)
            for j in range(scale):
                for i in range(scale):
                    px[x * scale + i, y * scale + j] = col
    return im

def strip(sprite, neighbour, scale, damp):
    """Three tiles across: ground, the sprite, the neighbour (grass or holes)."""
    w = T * scale
    im = Image.new("RGB", (w * 3, w))
    im.paste(tile(None, ground(5, damp), scale), (0, 0))
    im.paste(tile(sprite, ground(6, damp), scale), (w, 0))
    im.paste(tile(neighbour, ground(7, damp), scale), (2 * w, 0))
    return im

def sheet(rows, neighbour, damp, path):
    """rows: [(label, sprite)]. Columns: label | 4x | 2x strip | 1x strip."""
    pad = 10; lab_w = 170
    col4 = T * 4; col2 = T * 2 * 3; col1 = T * 3
    W = lab_w + col4 + col2 + col1 + pad * 5
    H = pad + len(rows) * (col4 + pad)
    im = Image.new("RGB", (W, H), (28, 26, 32))
    d = ImageDraw.Draw(im)
    y = pad
    for label, spr in rows:
        d.text((pad, y + 24), label, fill=(226, 220, 203))
        x = lab_w + pad
        im.paste(tile(spr, ground(6, damp), 4), (x, y)); x += col4 + pad
        im.paste(strip(spr, neighbour, 2, damp), (x, y + 16)); x += col2 + pad
        im.paste(strip(spr, neighbour, 1, damp), (x, y + 24))
        y += col4 + pad
    d.text((lab_w + pad, 0), "4x", fill=(160, 158, 148))
    d.text((lab_w + pad * 2 + col4, 0), "near zoom (2x), beside its neighbour", fill=(160, 158, 148))
    d.text((lab_w + pad * 3 + col4 + col2, 0), "far (1x)", fill=(160, 158, 148))
    im.save(path)

os.makedirs(OUT, exist_ok=True)
sheet([("current (COCKLE_BED_A)", propart.COCKLE_BED_A),
       ("A  bigger ribbed shells", cockles_big()),
       ("B  dark patch, pale shells", cockles_patch()),
       ("C  a heap of shells", cockles_heap())],
      propart.COCKLE_BED_RAKED, True, os.path.join(OUT, "cockles.png"))
sheet([("current (SAMPHIRE_A)", propart.SAMPHIRE_A),
       ("A  fat clump, pale tips", samphire_fat()),
       ("B  dark mass, pale beads", samphire_dark()),
       ("C  fat clump, rust joints", samphire_tinged())],
      propart.TUSSOCK, True, os.path.join(OUT, "samphire.png"))
print("ok")

# ---- colour sheet: the shells out of the stone ramp ----------------------
COLOURINGS = [
    ("stone (as is)",       {}),
    ("cream, ochre ribs",   {"bone": "sand4", "stone5": "sand3", "stone4": "ochre2", "stone3": "ochre1"}),
    ("buff, rust ribs",     {"bone": "skinA2", "stone5": "skinA1", "stone4": "rust2", "stone3": "rust1"}),
    ("brown shells",        {"bone": "wood4", "stone5": "wood3", "stone4": "wood2", "stone3": "wood1"}),
]
def remap(g, m):
    return [[(m.get(c, c) if c else None) for c in row] for row in g]
rows = []
for name, m in COLOURINGS:
    rows.append(("B patch, " + name, remap(cockles_patch(), m)))
for name, m in COLOURINGS:
    rows.append(("A shells, " + name, remap(cockles_big(), m)))
sheet(rows, propart.ROCK[0], True, os.path.join(OUT, "cockle-colour.png"))
print("colour ok")
