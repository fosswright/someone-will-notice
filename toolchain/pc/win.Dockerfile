FROM debian:trixie-slim
RUN apt-get update && apt-get install -y --no-install-recommends gcc-mingw-w64-x86-64-win32 make python3-minimal wine wine64 xvfb xauth x11-utils xdotool zip unzip ca-certificates && rm -rf /var/lib/apt/lists/*
COPY SDL2-devel-2.32.10-mingw.tar.gz /tmp/
RUN tar -xzf /tmp/SDL2-devel-2.32.10-mingw.tar.gz -C /opt && rm /tmp/*.gz && mv /opt/SDL2-2.32.10 /opt/sdl2
