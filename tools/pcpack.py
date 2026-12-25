#!/usr/bin/env python3
"""The desktop downloads, written straight from the built files.

usage: tools/pcpack.py          after tools/pcbuild.sh win and lin

  dist/SomeoneWillNotice-VERSION-windows.zip
  dist/someone-will-notice-VERSION-linux.tar.gz

One folder each: the program, its art, SDL, the readme and the licences.
Fixed times and sorted names keep an archive the same for the same build.
"""
import gzip
import io
import os
import tarfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WHEN = 946684800   # 2000-01-01 00:00:00 UTC

COMMON = [
    ("assets/sprites16.bin", "assets/sprites16.bin"),
    ("LICENSE", "licences/LICENSE.txt"),
    ("LICENSE-ART", "licences/LICENSE-ART.txt"),
    ("COPYRIGHT.md", "licences/COPYRIGHT.txt"),
    ("dist/pc/THIRD-PARTY.txt", "licences/THIRD-PARTY.txt"),
]
WIN = COMMON + [
    ("build/pc/win/SomeoneWillNotice.exe", "SomeoneWillNotice.exe"),
    ("build/pc/win/SDL2.dll", "SDL2.dll"),
    ("build/pc/win/SDL2-LICENSE.txt", "licences/SDL2-LICENSE.txt"),
    ("build/pc/win/MINGW-W64-LICENSES.txt", "licences/MINGW-W64-LICENSES.txt"),
    ("dist/pc/README-windows.txt", "README.txt"),
]
LIN = COMMON + [
    ("build/pc/lin/someone-will-notice", "someone-will-notice"),
    ("build/pc/lin/lib/libSDL2-2.0.so.0", "lib/libSDL2-2.0.so.0"),
    ("build/pc/lin/SDL2-LICENSE.txt", "licences/SDL2-LICENSE.txt"),
    ("dist/pc/README-linux.txt", "README.txt"),
    ("dist/pc/icon.png", "icon.png"),
]
RUNS = {"someone-will-notice", "lib/libSDL2-2.0.so.0", "SomeoneWillNotice.exe"}


def read(path):
    with open(os.path.join(ROOT, path), "rb") as f:
        return f.read()


def crlf(data):
    return data.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")


def main():
    version = read("VERSION").decode().strip()

    top = "SomeoneWillNotice-%s-windows" % version
    path = os.path.join(ROOT, "dist", top + ".zip")
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for src, name in sorted(WIN, key=lambda p: p[1]):
            data = read(src)
            info = zipfile.ZipInfo(top + "/" + name, (2000, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o100755 if name in RUNS else 0o100644) << 16
            z.writestr(info, crlf(data) if name.endswith(".txt") else data)
    print(":: pcpack " + os.path.relpath(path, ROOT))

    top = "someone-will-notice-%s-linux" % version
    path = os.path.join(ROOT, "dist", top + ".tar.gz")
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.USTAR_FORMAT) as t:
        for src, name in sorted(LIN, key=lambda p: p[1]):
            data = read(src)
            info = tarfile.TarInfo(top + "/" + name)
            info.size = len(data)
            info.mtime = WHEN
            info.mode = 0o755 if name in RUNS else 0o644
            t.addfile(info, io.BytesIO(data))
    with open(path, "wb") as f:
        with gzip.GzipFile(filename="", mode="wb", fileobj=f, mtime=0) as g:
            g.write(raw.getvalue())
    print(":: pcpack " + os.path.relpath(path, ROOT))


if __name__ == "__main__":
    main()
