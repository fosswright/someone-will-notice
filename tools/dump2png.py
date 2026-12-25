#!/usr/bin/env python3
"""Turn a flats dump into a PNG. Pure stdlib -- zlib and struct only.

The ASCII dump is the artifact; this is what makes it lookable. Both views are
drawn side by side from the SAME file, so they cannot drift apart.
"""
import sys, zlib, struct

# Thirty-six ramp steps, not sixteen: the band count is per-site and reaches
# 23, and the dump emits 0-9a-z, one column per tile whatever the count. The ramp is interpolated so a site with any number of bands reads as a
# ramp rather than as banding in the picture itself.
_LO, _HI = (8, 20, 40), (240, 232, 170)
BAND_COLS = [tuple(int(_LO[c] + (_HI[c] - _LO[c]) * i / 35.0) for c in range(3))
             for i in range(36)]
# SEEN alphabet: B both runs, O ordered only, U unordered only, . neither.
# O is the bright one because it is the thing the order bought.
FEAT_COLS = {'B':(90,96,104), 'O':(255,214,70), 'U':(60,110,150),
             '~':(20,70,120), '#':(70,70,78), '*':(230,180,60),
             'o':(150,60,140), ',':(60,120,150), '.':(120,124,120),
             '@':(255,255,255), 'r':(120,90,50)}

# The SEEN alphabet reuses '.': '.' is already a FEATURES glyph -- mid-grey open ground -- and a second entry in the
# same dict literal is simply overwritten by the first. The image rendered
# UNSEEN ground in the colour of ORDINARY ground, which read as "most of the map
# was seen by both" and is the opposite of what the pixels meant. Set here,
# after the literal, so it cannot be silently lost again.
SEEN_COLS = dict(FEAT_COLS)
SEEN_COLS['.'] = (16, 18, 22)
# Why a tile was never seen. B seen; R never seen and UNREACHABLE --
# they could not get there; O never seen and OUT OF SIGHT -- they could have and
# nobody went near; X reachable, stood beside, still unseen, which must not
# appear. R and O are deliberately far apart in hue: the whole question is
# whether the two form different SHAPES.
SEEN_COLS['R'] = (150, 55, 70)
SEEN_COLS['O'] = (255, 214, 70)
SEEN_COLS['X'] = (255, 0, 255)

def grids(path):
    lines = open(path).read().split('\n')
    band, feat, mode, seen = [], [], None, False
    for l in lines:
        if l.startswith('BANDS'):    mode='b'; continue
        if l.startswith('FEATURES'): mode='f'; continue
        # A SEEN section renders which runs saw each tile. Same
        # right-hand panel, a different alphabet -- added rather than a second
        # renderer, because two PNG writers is the parallel copy this project
        # keeps filing.
        if l.startswith('SEEN'):     mode='f'; seen=True; continue
        if not l: continue
        if len(l) != 96:
            # Complain, do not drop. This once silently discarded every row
            # when `terrain --dump` began emitting two characters for bands 16+
            # -- it kept 43 rows of 96 and drew them as a whole map, which was
            # read as evidence and reasoned from. A FILTER THAT QUIETLY DROPS
            # MALFORMED INPUT IS THE SAME SHAPE AS A GATE BEHIND A PIPE: the
            # failure arrives as a confident smaller answer.
            raise SystemExit(
                "dump2png: row %d is %d chars, expected 96 -- the dump is "
                "malformed and a partial image would look like an answer"
                % (len(band) + len(feat) + 1, len(l)))
        (band if mode=='b' else feat).append(l)
    return band, feat, seen

def png(path, rows, w, h):
    raw = b''.join(b'\x00' + bytes(r) for r in rows)
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t+d) & 0xffffffff)
    hdr = struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)
    open(path,'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR',hdr)
        + chunk(b'IDAT', zlib.compress(raw,9)) + chunk(b'IEND', b''))

def main(src, dst, scale=6, gap=12):
    band, feat, seen = grids(src)
    n = len(band)
    W = (96*2 + gap) * scale
    H = n * scale
    rows = []
    for y in range(H):
        ty = y // scale
        px = []
        for x in range(W):
            tx = x // scale
            if tx < 96:
                ch = band[ty][tx]
                px.extend(FEAT_COLS['~'] if ch=='~' else BAND_COLS[min(35,int(ch,36))])
            elif tx < 96 + gap:
                px.extend((0,0,0))
            else:
                ch = feat[ty][tx-96-gap]
                px.extend((SEEN_COLS if seen else FEAT_COLS).get(ch,(255,0,255)))
        rows.append(px)
    png(dst, rows, W, H)
    print(f"{dst}  {W}x{H}  bands+features, {n} rows each")

if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
