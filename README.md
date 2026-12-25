# Someone Will Notice

Three people wake on a tidal island with nothing. Find fresh water, light a
fire, find each other, and build a camp above the water. The story ends on
the morning after the first big storm. The island goes on after it.

**This is an early access version.** It can be played from the first day to the
morning after the storm, and on from there. More is planned, and few people
have played it yet. New versions will open the colony you have now. This one
has been tested on a computer only: earlier ones ran on the Miyoo, but this one
hasn't yet.

A free colony sim for the Miyoo Mini Plus (OnionOS), Linux and Windows.
Made with AI tools. The downloads are under Releases, each with its instructions.

It is C99 with no allocation while it runs, and the simulation is integers
only, so a seed plays out the same on every machine.

Copyright (C) 2026 Fosswright. Code: GPL-3.0-or-later. Art, sound, music and
text: CC BY-SA 4.0. See `COPYRIGHT.md`.

## Building

    make              # host: tests, tools/simhash, headless and desktop game builds
    make check        # the gate (a few minutes): isolation, tests, asan, cross build,
                      # qemu smoke + ARM/x86 simhash agreement, simhash, shot smoke
    make run          # desktop build in a window (ARGS="--seed 42 --scale 3")
    make shot         # canned headless runs -> build/shots/*.png
    make playtest     # the game played by scripts, start to end -> build/playtest/*/shots
    make device       # cross build for the Miyoo (docker image miyoomini-toolchain)
    make deploy       # copy the game to $(DEVICE) over ssh (set DEVICE in local.mk)
    make package      # the SD-card zip under dist/
    make pc-package   # the Linux and Windows downloads under dist/ (toolchain/pc/README.md)
    make source       # the source zip under dist/
    make lint         # clang-tidy + cppcheck, advisory
    make deps         # SDL2 headers into .deps/ if libsdl2-dev is not installed

The desktop build needs SDL2 headers (`libsdl2-dev`, or `make deps`); without
them `make` skips it and says so. The device build never includes SDL.

## Running

    build/desktop/notice [--seed N] [--scale N]
    build/headless/notice [--seed N] --script SPEC --shot-at N[,M...] \
        [--shot-name NAME] [--shot-dir DIR] [--frames N]
    notice --simhash [TICKS]    # determinism report (same as build/host/simhash)
    notice --bench [N]          # N full redraws per zoom: draw, present and 16x sim us
    notice --smoke

Without `--seed` the seed is taken from the clock at the first button press
and printed. Run from the repo root (the game loads `assets/sprites16.bin`).

Desktop keys (`src/platform/plat_sdl.c`; a gamepad works too):

| Miyoo   | keyboard               |
|---------|------------------------|
| D-pad   | arrows or W A S D      |
| A       | Space or Enter         |
| B       | Esc or Backspace       |
| X       | F                      |
| Y       | R                      |
| L1 / R1 | Q / E                  |
| START   | P                      |
| SELECT  | Tab                    |
| L2      | F3, with `--dev-keys`  |

F11 or Alt+Enter fills the screen.

In game: D-pad walks the leader, A opens his menu on the faced tile, B stops
his work, R1 colony orders, SELECT people, Y chronicle, START pause/save/quit,
L1 zoom, X speed (1x/2x/4x).

### Headless scripts

`--script` takes comma-separated steps `BUTTONS[*FRAMES]`: `BUTTONS` is `_`
(nothing) or names joined by `+` (`UP DOWN LEFT RIGHT A B X Y L1 R1 L2 R2
SELECT START MENU`), `FRAMES` defaults to 1. `--script @file` reads a file
(whitespace and `#` comments allowed). Frame N is the N-th present; the clock
advances 16750 us per frame, so a seed and a script always give the same
pictures. The first frames show the title: A picks NEW (`_*2,A`), then A again
dismisses the waking card (`_*2,A,_*2,A`) to enter the world.
`--debug-card ENDURE|FALL_ALL|FALL_LEADER|SHOUT` opens that card (or a sample
critical shout) instead of the waking card, for screenshots. Example:

    build/headless/notice --seed 1234 --shot-at 60 \
        --script "_*2,A,_*2,A,_*6,RIGHT*30,_*30"
    python3 tools/ppm2png.py build/shots/*.ppm

### Playtests

`tools/scripts/*.txt` play parts of the game headlessly (`make playtest`, run
by `tools/playtest.sh` in a clean `build/playtest/NAME/`). They follow the sim
frame for frame, so a sim change can need a re-author; some are out of date.
`tools/autoplay.py SEED` plays a whole run off the game's own alarms and is the
better guide to whether a colony can reach the first spring tide (the highest
tides, near new and full moon).

## Layout

    src/game/      the game: loop, camera, drawing, menus, screens, input (see game.h)
    src/platform/  backends: plat_fbdev.c (device), plat_sdl.c, plat_headless.c
    src/core/      arena, rng, versioning, camera maths
    src/sim/       world, worldgen, tide, pawns, jobs, save
    src/chronicle/ event log and dossier
    src/render/    sprite atlas and font
    src/ui/        menus
    tools/         pack2bin.py (sprite atlas), simhash, screenshot conversion
    assets/        the built atlas (drawn by tools/*art.py)
    dist/          Onion OS port launcher
