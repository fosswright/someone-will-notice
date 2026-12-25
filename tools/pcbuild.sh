#!/bin/sh
# pcbuild.sh win|lin -- the PC builds, compiled in a container.
#
#   build/pc/win/   SomeoneWillNotice.exe, SDL2.dll
#   build/pc/lin/   someone-will-notice, lib/libSDL2-2.0.so.0
#
# The images are described in toolchain/pc/README.md. Linux is built on an old
# Debian so that it starts on any distribution from 2021 on.
set -eu
which=${1:?win or lin}
root=$(cd "$(dirname "$0")/.." && pwd)
out=build/pc/$which
mkdir -p "$root/$out"

common='-Isrc/game -Isrc/render -Isrc/ui -Isrc/audio -Isrc/platform -Isrc/core -Isrc/sim -Isrc/chronicle -std=c99 -Wall -Wextra -Wshadow -fno-common -O2 -ffile-prefix-map=/work=. -DTW_AUDIO_SDL'
srcs='src/game/*.c src/render/*.c src/ui/*.c src/audio/*.c src/core/*.c src/sim/*.c src/chronicle/*.c src/platform/plat_sdl.c src/platform/plat_audio_sdl.c'
ver="-DTW_PRODUCT_VERSION=\\\"$(cat "$root/VERSION")\\\""

case $which in
win) cmd="echo '1 ICON \"dist/pc/icon.ico\"' | x86_64-w64-mingw32-windres -O coff -o $out/icon.o &&
  x86_64-w64-mingw32-gcc $common $ver -D__USE_MINGW_ANSI_STDIO=1 \
  -I/opt/sdl2/x86_64-w64-mingw32/include/SDL2 $srcs $out/icon.o -s -mwindows -static \
  -Wl,--no-insert-timestamp -L/opt/sdl2/x86_64-w64-mingw32/lib -Wl,-Bdynamic -lSDL2 \
  -Wl,-Bstatic -lwinpthread -o $out/SomeoneWillNotice.exe &&
  cp /opt/sdl2/x86_64-w64-mingw32/bin/SDL2.dll $out/ &&
  cp /opt/sdl2/LICENSE.txt $out/SDL2-LICENSE.txt &&
  cp /usr/share/doc/mingw-w64-common/copyright $out/MINGW-W64-LICENSES.txt &&
  x86_64-w64-mingw32-objdump -p $out/SomeoneWillNotice.exe | grep 'DLL Name'" ;;
lin) cmd="gcc $common $ver -D_POSIX_C_SOURCE=200809L -I/opt/sdl2/include/SDL2 $srcs \
  -s -Wl,--build-id=none -L/opt/sdl2/lib -lSDL2 -Wl,-rpath,'\$ORIGIN/lib' \
  -o $out/someone-will-notice && mkdir -p $out/lib &&
  cp -L /opt/sdl2/lib/libSDL2-2.0.so.0 $out/lib/ && strip $out/lib/libSDL2-2.0.so.0 &&
  cp /opt/sdl2/LICENSE.txt $out/SDL2-LICENSE.txt &&
  objdump -T $out/someone-will-notice | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1" ;;
*) echo "pcbuild.sh: win or lin" >&2; exit 2 ;;
esac
exec docker run --rm --network none --user "$(id -u):$(id -g)" \
  -v "$root:/work" -w /work "notice-$which" sh -c "$cmd"
