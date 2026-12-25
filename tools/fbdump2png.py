#!/usr/bin/env python3
"""Turn a raw /dev/fb0 capture from the Miyoo into a PNG. Pure stdlib.

This is the instrument for measuring edge widths on the device: `dump2png.py` draws
TERRAIN FLATS from an ASCII dump and cannot see a rendered frame. Nothing in
this project could photograph the screen, and a photograph of a handheld in a
lit room cannot measure a pixel width.

A naive capture produces edge artefacts that look like a real screen-edge defect.

  1. STRIDE. `plat_fbdev.c` reads `line_length` from the driver and keeps
     `g_stride_px = line_length / 4`. IT IS NOT ASSUMED TO BE 640. If the
     device's line_length exceeds 640*4, a dump read as 640-wide rows SHEARS --
     each row starts a few pixels late, and the accumulated error shows up as a
     dark wedge down one side. THAT IS A BLACK BAND AT THE LEFT EDGE, produced
     entirely by the reader.
  2. ROTATION. `plat_fbdev.c:6` -- "The panel is mounted 180 degrees rotated.
     vinfo.rotate reports 0 and is not to be trusted... The reversal happens in
     present_rot() and nowhere else." SO THE FRAMEBUFFER HOLDS THE IMAGE UPSIDE
     DOWN relative to what a person sees. Converted without --rotate 180, the
     TOP margin appears at the BOTTOM, so an unrotated capture
     reports the wrong edge. Measured: raw says bottom 16, rotated says top
     16, and only the second is what a person sees.
  3. WHICH HALF. `plat_fbdev.c:9` -- "Two buffer halves at yoffset 0 and 480,
     flipped with FBIOPAN_DISPLAY". Capturing the first 480 rows may grab the
     half that is NOT on screen, which is one frame stale -- and a one-frame
     stale capture of a moving pawn is precisely the "catching up" reading
     under investigation.

SO THE STRIDE AND THE OFFSET ARE ARGUMENTS RATHER THAN DEFAULTS, and this tool
REFUSES to guess: pass them from what the device reports. Reasoning about a lag
from an image that a wrong offset made lag is the closed loop this whole project
keeps filing.

USAGE
    fbdump2png.py <raw> <out.png> --stride-px N [--width 640] [--height 480]
                                  [--yoffset 0|480] [--rotate 180]
"""
import sys
import zlib
import struct


def die(msg):
    sys.stderr.write("fbdump2png: %s\n" % msg)
    raise SystemExit(2)


def png(path, w, h, rows):
    """rows: list of h bytearrays, each 3*w bytes of RGB."""
    raw = b"".join(b"\x00" + bytes(r) for r in rows)

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        f.write(chunk(b"IEND", b""))


def main(argv):
    if len(argv) < 3:
        die("usage: fbdump2png.py <raw> <out.png> --stride-px N "
            "[--width 640] [--height 480] [--yoffset 0]")
    src, out = argv[1], argv[2]
    w, h, stride, yoff, rot = 640, 480, None, 0, 0
    i = 3
    while i < len(argv):
        a = argv[i]
        if a == "--stride-px":   stride = int(argv[i + 1]); i += 2
        elif a == "--width":     w = int(argv[i + 1]);      i += 2
        elif a == "--height":    h = int(argv[i + 1]);      i += 2
        elif a == "--yoffset":   yoff = int(argv[i + 1]);   i += 2
        elif a == "--rotate":    rot = int(argv[i + 1]);    i += 2
        else: die("unknown argument %r" % a)

    if stride is None:
        die("--stride-px is REQUIRED and is not defaulted to the width.\n"
            "  Read it on the device:  fbset -i | grep -i lin\n"
            "  or:  cat /sys/class/graphics/fb0/stride\n"
            "  then divide the byte figure by 4. See this file's header for "
            "why guessing it fabricates a black left edge.")
    if stride < w:
        die("stride %d px is narrower than width %d px -- one of them is wrong"
            % (stride, w))

    data = open(src, "rb").read()
    need = (yoff + h) * stride * 4
    if len(data) < need:
        die("capture is %d bytes, need %d for %dx%d at stride %d from yoffset "
            "%d.\n  A SHORT CAPTURE IS NOT A PARTIAL PICTURE, it is a wrong "
            "one -- refusing." % (len(data), need, w, h, stride, yoff))

    rows = []
    for y in range(h):
        base = ((yoff + y) * stride) * 4
        px = bytearray(3 * w)
        for x in range(w):
            o = base + x * 4
            # BGRA in memory (plat_fbdev writes 0xAARRGGBB little-endian).
            px[3 * x + 0] = data[o + 2]
            px[3 * x + 1] = data[o + 1]
            px[3 * x + 2] = data[o + 0]
        rows.append(px)
    if rot == 180:
        # 180 = reverse the row order AND each row's pixel order. Done here
        # rather than by the caller so the file on disk is what was SEEN.
        out_rows = []
        for r in reversed(rows):
            q = bytearray(3 * w)
            for x in range(w):
                sx = w - 1 - x
                q[3 * x + 0] = r[3 * sx + 0]
                q[3 * x + 1] = r[3 * sx + 1]
                q[3 * x + 2] = r[3 * sx + 2]
            out_rows.append(q)
        rows = out_rows
    elif rot != 0:
        die("--rotate accepts 0 or 180 only; the panel is 180 (plat_fbdev.c:6)")
    png(out, w, h, rows)
    sys.stdout.write("fbdump2png: wrote %s (%dx%d, stride %d px, yoffset %d, "
                     "rotate %d)\n" % (out, w, h, stride, yoff, rot))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
