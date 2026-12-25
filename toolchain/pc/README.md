# The desktop builds

`make pc-package` compiles both in containers and leaves the downloads in `dist/`. The images hold
the compilers and SDL 2.32.10; nothing is fetched while the game is built.

Put SDL's two archives from <https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10> beside
the Dockerfiles, check them against these SHA-256 sums, then build the images:

    5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165  SDL2-2.32.10.tar.gz
    83a5d74012311edc3c0d40ea6faecbe57ad692aa033fa5dc273cc937e3938ff2  SDL2-devel-2.32.10-mingw.tar.gz

    docker build -t notice-win -f win.Dockerfile .
    docker build -t notice-lin -f lin.Dockerfile .

Linux is built on an old Debian so that it starts on any distribution from about 2021 on.
