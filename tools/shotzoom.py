#!/usr/bin/env python3
"""Crop and nearest-neighbour magnify a headless screenshot, for looking at it.

    tools/shotzoom.py IN.png OUT.png X Y W H [SCALE]

Exists because a 640x480 panel viewed as a whole hides exactly the things a
pixel artist has to check -- a one-pixel collision, a tick that never drew, a
label kerned into a coastline. No dependencies: the PNGs the shot pipeline
writes are 8-bit RGB, non-interlaced, which is the only case this handles.
"""
import struct
import sys
import zlib


def read_png(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos = 8
    idat = b""
    w = h = 0
    while pos < len(data):
        (ln,) = struct.unpack(">I", data[pos:pos + 4])
        typ = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + ln]
        if typ == b"IHDR":
            w, h, depth, colour, comp, filt, inter = struct.unpack(">IIBBBBB", body)
            assert (depth, colour, inter) == (8, 2, 0), "want 8-bit RGB, non-interlaced"
        elif typ == b"IDAT":
            idat += body
        pos += 12 + ln
    raw = zlib.decompress(idat)
    stride = w * 3
    out = bytearray(w * h * 3)
    prev = bytearray(stride)
    src = 0
    for y in range(h):
        ft = raw[src]
        src += 1
        line = bytearray(raw[src:src + stride])
        src += stride
        for i in range(stride):
            a = line[i - 3] if i >= 3 else 0
            b = prev[i]
            c = prev[i - 3] if i >= 3 else 0
            if ft == 1:
                line[i] = (line[i] + a) & 0xFF
            elif ft == 2:
                line[i] = (line[i] + b) & 0xFF
            elif ft == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 0xFF
            elif ft == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return w, h, out


def write_png(path, w, h, rgb):
    def chunk(typ, body):
        return (struct.pack(">I", len(body)) + typ + body
                + struct.pack(">I", zlib.crc32(typ + body) & 0xFFFFFFFF))

    raw = bytearray()
    for y in range(h):
        raw.append(0)
        raw += rgb[y * w * 3:(y + 1) * w * 3]
    open(path, "wb").write(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b""))


def main(argv):
    if len(argv) < 7:
        print(__doc__)
        return 2
    src, dst = argv[1], argv[2]
    x0, y0, cw, ch = (int(v) for v in argv[3:7])
    sc = int(argv[7]) if len(argv) > 7 else 3
    w, h, rgb = read_png(src)
    out = bytearray()
    for y in range(ch * sc):
        sy = min(h - 1, y0 + (y // sc))
        for x in range(cw * sc):
            sx = min(w - 1, x0 + (x // sc))
            o = ((sy * w) + sx) * 3
            out += rgb[o:o + 3]
    write_png(dst, cw * sc, ch * sc, out)
    print("%s  %dx%d" % (dst, cw * sc, ch * sc))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
