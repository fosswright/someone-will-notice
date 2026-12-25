#!/usr/bin/env python3
"""Convert headless screenshots (PPM) to PNG, deleting the PPM.

    ppm2png.py FILE.ppm...                 convert
    ppm2png.py --check-varied FILE.ppm     convert, and fail if the frame is
                                           (nearly) one colour -- a black or
                                           blank screen
"""
import os
import sys

from PIL import Image


def main(argv):
    check = False
    if argv and argv[0] == "--check-varied":
        check = True
        argv = argv[1:]
    if not argv:
        print(__doc__)
        return 2
    for path in argv:
        img = Image.open(path).convert("RGB")
        out = os.path.splitext(path)[0] + ".png"
        img.save(out)
        os.remove(path)
        if check:
            colours = img.getcolors(maxcolors=1 << 20) or []
            if len(colours) < 8:
                print(f"{out}: only {len(colours)} colours -- blank frame?")
                return 1
            print(f"   {out}: {len(colours)} colours")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
