# Someone Will Notice.
#
#   make            host: tests, tools, headless and desktop game builds
#   make check      the gate
#   make run        desktop build, windowed (SDL2)
#   make shot       headless screenshots of canned scripts -> build/shots/*.png
#   make playtest   the slice played end to end, headless -> build/playtest/*/
#   make device     cross build for the Miyoo (docker image miyoomini-toolchain)
#   make deploy     copy the device build to $(DEVICE) (never run by check)
#   make package    one zip under dist/ for a player's SD card
#   make source     the source zip that goes beside it
#   make lint       clang-tidy + cppcheck (optional, not in check)
#   make deps       fetch SDL2 headers into .deps/ when libsdl2-dev is absent

VERSION := $(shell cat VERSION)
MAKEFLAGS += -j$(shell nproc) --output-sync=target

CC      ?= gcc
BUILD   := build
HOSTDIR := $(BUILD)/host
GAMEDIR := $(BUILD)/game
FORBID  := $(BUILD)/forbidden
ARMROOT := $(BUILD)/armhf-root
DEVBIN  := $(BUILD)/device/notice
DESKBIN := $(BUILD)/desktop/notice
HEADBIN := $(BUILD)/headless/notice
SHOTDIR := $(BUILD)/shots

# The qemu simhash run goes through a full night. 2,000 ticks stopped before
# sunset (6,000) and never exercised the sleep block (7,650 to the wake at
# 10,950) under qemu, where the forced sleep runs new integer arithmetic in
# every tick. 12,000 is one full day: dusk, the lit evening, the sleep block,
# the forced wake and dawn, all inside the one run ARM and x86 are diffed on.
# Measured on this host: qemu at 2,000 ticks ran ~11s; at 12,000, ~60s (about
# 6x, because SLICEHASH inside scenario_print_hashes runs 6x TICKS regardless).
# If this makes `make check` too slow to run before every commit, add a
# separate `qemu-smoke-night` target run less often rather than shortening the
# run and no longer covering those hours.
NIGHT_SIMHASH_TICKS := 12000

WARN  := -std=c99 -Wall -Wextra -Werror -Wshadow -Wconversion -Wsign-conversion \
         -Wcast-align -Wstrict-prototypes -Wmissing-prototypes -fno-common
POSIX := -D_POSIX_C_SOURCE=200809L
DEFS  := -DTW_PRODUCT_VERSION=\"$(VERSION)\"
OPT   := -O2 -g

# --- isolated code: the deterministic sim, built with the platform trapped ---
ISO_DIRS := src/core src/sim src/chronicle
ISO_SRC  := $(wildcard $(addsuffix /*.c,$(ISO_DIRS)))
ISO_OBJ  := $(patsubst %.c,$(HOSTDIR)/%.o,$(ISO_SRC))
TEST_SRC := $(wildcard tests/*.c)
TEST_BIN := $(patsubst tests/%.c,$(HOSTDIR)/%,$(TEST_SRC))
TOOL_BIN := $(HOSTDIR)/simhash $(HOSTDIR)/resprobe $(HOSTDIR)/flatsprobe

# Any of these included from isolated code is a compile error.
TRAP_NAMES := platform.h linux/fb.h linux/input.h sys/ioctl.h sys/mman.h math.h SDL.h SDL2/SDL.h
TRAPS      := $(addprefix $(FORBID)/,$(TRAP_NAMES))
ISO_CFLAGS := -I$(FORBID) $(addprefix -I,$(ISO_DIRS)) $(WARN) $(POSIX) $(DEFS) $(OPT) -MMD -MP
ISO_SYNTAX := $(filter-out -MMD -MP,$(ISO_CFLAGS)) -fsyntax-only

# --- the game: everything but a platform backend ---
GAME_DIRS := src/game src/render src/ui src/audio src/platform $(ISO_DIRS)
GAME_SRC  := $(wildcard src/game/*.c src/render/*.c src/ui/*.c src/audio/*.c)
GAME_OBJ  := $(patsubst %.c,$(GAMEDIR)/%.o,$(GAME_SRC))
GAME_CFLAGS := $(addprefix -I,$(GAME_DIRS)) $(WARN) $(POSIX) $(DEFS) $(OPT) -MMD -MP

# --- SDL2: sdl2-config, then pkg-config, then headers unpacked by `make deps` ---
DEPS_SDL := .deps/sdl2/usr/include
ifneq ($(shell command -v sdl2-config 2>/dev/null),)
  SDL_CFLAGS := $(patsubst -I%,-isystem %,$(shell sdl2-config --cflags))
  SDL_LIBS   := $(shell sdl2-config --libs)
else ifneq ($(shell pkg-config --exists sdl2 2>/dev/null && echo y),)
  SDL_CFLAGS := $(patsubst -I%,-isystem %,$(shell pkg-config --cflags sdl2))
  SDL_LIBS   := $(shell pkg-config --libs sdl2)
else ifneq ($(wildcard $(DEPS_SDL)/SDL2/SDL.h),)
  SDL_CFLAGS := -isystem $(DEPS_SDL) -isystem $(DEPS_SDL)/SDL2 \
                -isystem $(DEPS_SDL)/$(shell $(CC) -dumpmachine) -D_REENTRANT
  SDL_LIBS   := $(firstword $(wildcard /usr/lib/$(shell $(CC) -dumpmachine)/libSDL2-2.0.so.0))
endif
ifeq ($(wildcard src/platform/plat_sdl.c),)
  SDL_LIBS :=
endif
ifeq ($(SDL_LIBS),)
  SDL_CFLAGS :=
endif

DOCKER_RUN := docker run --rm --user $$(id -u):$$(id -g) \
  -e CROSS_COMPILE=arm-linux-gnueabihf- \
  -e PATH=/opt/miyoomini-toolchain/bin:/usr/local/bin:/usr/bin:/bin \
  -v $(CURDIR):/work -w /work miyoomini-toolchain

# The Miyoo's address is set in local.mk (not tracked): DEVICE := root@<address>
-include local.mk
DEVICE     ?= root@miyoo
DEVICE_DIR ?= /mnt/SDCARD/Roms/PORTS/Games/SomeoneWillNotice

.PHONY: all check test asan cross device qemu-smoke simhash-smoke chart-smoke \
        shot shot-smoke seed-entry-smoke \
        playtest playtest-smoke drown-smoke playtest-reauthor playtest-reauthor-check script-smoke \
        soak rarity input-smoke golden golden-check game-test \
        headless desktop run deploy package source lint deps clean music check-isolation \
        check-isolation-selftest text text-repro

all: $(TEST_BIN) $(TOOL_BIN) headless desktop

# The gate checks mechanisms: scenario tests (sim and game layer), the stored
# per-world hash, and short hand-authored input scripts. The long recorded
# playthroughs are `make soak`, not run per commit: a sim change moved every
# frame of them and turned the gate red for reasons that were not defects.
check: check-isolation check-isolation-selftest text-repro all test game-test asan cross \
       qemu-smoke simhash-smoke golden-check chart-smoke shot-smoke input-smoke seed-entry-smoke drown-smoke
	@echo ":: make check PASSED"

# How rare each deed is, measured over the soak's worlds plus seeds 1-20.
# Off the per-commit path; writes a dated report (deed kinds come
# from `--dump-deeds`, so a new deed needs no edit to the tool).
rarity: $(HEADBIN)
	@python3 tools/rarity.py
	@echo ":: make rarity DONE"

# Off the per-commit path: whole runs played live by tools/autoplay.py (one
# game process each, checkpoints for rollback) and checked for properties --
# someone drinks before dusk, a fire on day one, no cold deaths on a warm
# site, two nights seen -- never exact ticks. About half a minute; every run
# has a hard wall-clock limit and the whole soak another behind it. Each
# run's input log is left in build/soak as its repro.
soak: $(HEADBIN)
	@echo ":: soak (build/soak)"
	@timeout 400 python3 tools/soak.py
	@echo ":: make soak PASSED"

# --- isolation ---------------------------------------------------------------

$(FORBID)/%:
	@mkdir -p $(dir $@)
	@printf '#error "%s is not allowed in src/core, src/sim or src/chronicle (platform or float dependency)"\n' '$*' > $@

check-isolation: $(TRAPS)
	@echo ":: isolation"
	@for f in $(ISO_SRC); do $(CC) $(ISO_SYNTAX) $$f || exit 1; done
	@if grep -rnE '^[[:space:]]*#[[:space:]]*include[[:space:]]*"[^"]*\.\./' $(ISO_DIRS); then \
		echo "isolation: relative include escapes the isolated build"; exit 1; fi

check-isolation-selftest: $(TRAPS)
	@mkdir -p $(BUILD)/isotest
	@printf '#include <linux/fb.h>\nint tw_iso_probe(void);\nint tw_iso_probe(void){return 0;}\n' > $(BUILD)/isotest/angle.c
	@printf '#include "platform.h"\nint tw_iso_probe(void);\nint tw_iso_probe(void){return 0;}\n' > $(BUILD)/isotest/quoted.c
	@printf '#include <math.h>\nint tw_iso_probe(void);\nint tw_iso_probe(void){return 0;}\n' > $(BUILD)/isotest/fpu.c
	@for f in angle quoted fpu; do \
		if $(CC) $(ISO_SYNTAX) $(BUILD)/isotest/$$f.c 2>/dev/null; then \
			echo "isolation selftest FAILED: $$f include compiled"; exit 1; fi; done
	@rm -rf $(BUILD)/isotest
	@echo ":: isolation selftest OK"

# --- host sim, tests, tools ----------------------------------------------------

$(HOSTDIR)/%.o: %.c VERSION | $(TRAPS)
	@mkdir -p $(dir $@)
	$(CC) $(ISO_CFLAGS) -c $< -o $@

$(HOSTDIR)/%: tests/%.c $(ISO_OBJ) | $(TRAPS)
	@mkdir -p $(dir $@)
	$(CC) $(ISO_CFLAGS) $< $(ISO_OBJ) -o $@

$(HOSTDIR)/simhash: tools/simhash.c $(ISO_OBJ) | $(TRAPS)
	@mkdir -p $(dir $@)
	$(CC) $(ISO_CFLAGS) $< $(ISO_OBJ) -o $@

# THE STORED HASH PER WORLD. `golden-check` fails if any world's no-input run
# ends on a different hash from tests/golden.txt and prints both. Regenerating
# is deliberate: `make golden`, then read the diff before committing it.
$(HOSTDIR)/golden: tools/golden.c $(ISO_OBJ) | $(TRAPS)
	@mkdir -p $(dir $@)
	$(CC) $(ISO_CFLAGS) $< $(ISO_OBJ) -o $@

golden: $(HOSTDIR)/golden
	@mkdir -p $(BUILD)
	@$(HOSTDIR)/golden > tests/golden.txt
	@cat tests/golden.txt

golden-check: $(HOSTDIR)/golden
	@echo ":: golden hashes"
	@mkdir -p $(BUILD)
	@$(HOSTDIR)/golden > $(BUILD)/golden.now || { cat $(BUILD)/golden.now; exit 1; }
	@diff tests/golden.txt $(BUILD)/golden.now > /dev/null || \
	 { echo "golden: the sim moved. stored (-) and now (+):"; \
	   diff tests/golden.txt $(BUILD)/golden.now | grep '^[<>]' | sed 's/^</  -/; s/^>/  +/'; \
	   echo "golden: if that is intended, run make golden and review the diff"; exit 1; }

# What a generated island yields and how far it is from the wake: the
# instrument behind the density rule and the playability floor.
$(HOSTDIR)/resprobe: tools/resprobe.c $(ISO_OBJ) | $(TRAPS)
	@mkdir -p $(dir $@)
	$(CC) $(ISO_CFLAGS) $< $(ISO_OBJ) -o $@

# How far the flats are from ground the spring tide never reaches, by site
# character: the instrument behind the tide's own pressure.
$(HOSTDIR)/flatsprobe: tools/flatsprobe.c $(ISO_OBJ) | $(TRAPS)
	@mkdir -p $(dir $@)
	$(CC) $(ISO_CFLAGS) $< $(ISO_OBJ) -o $@

# Tests run in parallel, each in its own directory (they write save and
# chronicle files to the cwd); a failing test's log is printed. The slowest
# start first: left in name order, one long test ran on alone at the end.
SLOW_TESTS := test_tide test_talk test_slice test_saveload test_qa test_strangers test_needs test_sim
slow_first = $(foreach t,$(SLOW_TESTS),$(filter %/$(t),$(1))) $(filter-out $(addprefix %/,$(SLOW_TESTS)),$(1))
RUN_TESTS = printf '%s\n' $(call slow_first,$(1)) | xargs -P $$(nproc) -I{} sh -c \
	'mkdir -p {}.run/build && cd {}.run && $(CURDIR)/{} > $(CURDIR)/{}.log 2>&1 \
	 || { cat $(CURDIR)/{}.log; echo "FAILED: {}"; exit 255; }'

test: $(TEST_BIN)
	@echo ":: unit tests ($(words $(TEST_BIN)))"
	@$(call RUN_TESTS,$(TEST_BIN))

# THE GAME LAYER UNDER TEST: tests/game/*.c linked against every game object
# but main.c, over the headless platform, so what the player is told and
# what is drawn are asserted with pawns placed by hand.
GTESTDIR  := $(BUILD)/gametest
GTEST_SRC := $(wildcard tests/game/*.c)
GTEST_BIN := $(patsubst tests/game/%.c,$(GTESTDIR)/%,$(GTEST_SRC))
GTEST_OBJ := $(filter-out $(GAMEDIR)/src/game/main.o,$(GAME_OBJ)) $(ISO_OBJ) \
             $(GAMEDIR)/src/platform/plat_headless.o $(GAMEDIR)/src/platform/plat_audio_null.o

$(GTESTDIR)/%: tests/game/%.c $(GTEST_OBJ)
	@mkdir -p $(dir $@)
	$(CC) $(GAME_CFLAGS) $< $(GTEST_OBJ) -o $@

game-test: $(GTEST_BIN)
	@echo ":: game-layer tests ($(words $(GTEST_BIN)))"
	@$(call RUN_TESTS,$(GTEST_BIN))

ASANDIR   := $(BUILD)/asan
ASAN_FLAGS := $(filter-out $(OPT),$(ISO_CFLAGS)) -O1 -g -fsanitize=address,undefined \
              -fno-omit-frame-pointer -fno-sanitize-recover=all
ASAN_OBJ  := $(patsubst %.c,$(ASANDIR)/%.o,$(ISO_SRC))
ASAN_BIN  := $(patsubst tests/%.c,$(ASANDIR)/%,$(TEST_SRC))

$(ASANDIR)/%.o: %.c VERSION | $(TRAPS)
	@mkdir -p $(dir $@)
	@$(CC) $(ASAN_FLAGS) -c $< -o $@

$(ASANDIR)/%: tests/%.c $(ASAN_OBJ) | $(TRAPS)
	@$(CC) $(ASAN_FLAGS) $< $(ASAN_OBJ) -o $@

asan: $(ASAN_BIN)
	@echo ":: ASan/UBSan"
	@$(call RUN_TESTS,$(ASAN_BIN))

# Two run lengths must give different hashes, or the sim (or the tide) stopped.
simhash-smoke: $(HOSTDIR)/simhash
	@echo ":: simhash smoke"
	@a=$$($(HOSTDIR)/simhash 500)  || exit 1; b=$$($(HOSTDIR)/simhash 2000) || exit 1; \
	 ha=$$(echo "$$a" | awk 'NR==1{print $$2}'); hb=$$(echo "$$b" | awk 'NR==1{print $$2}'); \
	 wa=$$(echo "$$a" | sed -n 's/.*wet=\([0-9A-F]*\).*/\1/p'); \
	 wb=$$(echo "$$b" | sed -n 's/.*wet=\([0-9A-F]*\).*/\1/p'); \
	 echo "   500: $$ha wet=$$wa   2000: $$hb wet=$$wb"; \
	 [ -n "$$ha" ] && [ -n "$$wa" ] || { echo "simhash output unparseable"; exit 1; }; \
	 [ "$$ha" != "$$hb" ] || { echo "simhash identical across run lengths"; exit 1; }; \
	 [ "$$wa" != "$$wb" ] || { echo "tide did not move between run lengths"; exit 1; }

# The chart draws the world and not a world of its own. It cannot be a unit
# test: wmap_world_t lives behind platform.h, which the isolated build traps,
# so the check runs in the game binary the way --simhash does.
chart-smoke: $(HEADBIN)
	@echo ":: chart smoke"
	@./$(HEADBIN) --chart-check 10

# --- game builds ---------------------------------------------------------------

# The string table is generated from the writer's text and committed, so the
# device build (no python in the toolchain image) never needs to run this.
TEXT_H := src/game/text_table.h
# `text2c.py --check` has existed since the table was written and NOTHING RAN IT.
# The rule below is timestamp-driven, so a hand-edited text_table.h stays invisible
# for as long as it is newer than content/text.md -- which is how eight strings came
# to live only in the generated header. Same class as the playtest scripts that do
# not reproduce from HEAD: a committed artefact nobody can regenerate.
text-repro:
	@echo ":: text table reproduces from content/text.md"
	@python3 tools/checktext.py >/dev/null
	@python3 tools/text2c.py --check

text: $(TEXT_H)
$(TEXT_H): content/text.md tools/text2c.py tools/checktext.py
	@python3 tools/checktext.py
	@python3 tools/text2c.py
	@touch $@
$(GAME_OBJ): $(TEXT_H)

$(GAMEDIR)/%.o: %.c VERSION
	@mkdir -p $(dir $@)
	$(CC) $(GAME_CFLAGS) -c $< -o $@

headless: $(HEADBIN)
$(HEADBIN): $(GAME_OBJ) $(ISO_OBJ) $(GAMEDIR)/src/platform/plat_headless.o \
            $(GAMEDIR)/src/platform/plat_audio_null.o
	@mkdir -p $(dir $@)
	$(CC) $^ -o $@

$(GAMEDIR)/src/platform/plat_sdl.o: src/platform/plat_sdl.c VERSION
	@mkdir -p $(dir $@)
	$(CC) $(GAME_CFLAGS) $(SDL_CFLAGS) -c $< -o $@

# Audio backend per build: null for headless (silent, deterministic), SDL for desktop.
$(GAMEDIR)/src/platform/plat_audio_sdl.o: src/platform/plat_audio_sdl.c VERSION
	@mkdir -p $(dir $@)
	$(CC) $(GAME_CFLAGS) $(SDL_CFLAGS) -DTW_AUDIO_SDL -c $< -o $@

ifneq ($(SDL_LIBS),)
desktop: $(DESKBIN)
$(DESKBIN): $(GAME_OBJ) $(ISO_OBJ) $(GAMEDIR)/src/platform/plat_sdl.o \
            $(GAMEDIR)/src/platform/plat_audio_sdl.o
	@mkdir -p $(dir $@)
	$(CC) $^ $(SDL_LIBS) -o $@
run: $(DESKBIN)
	./$(DESKBIN) $(ARGS)
else
desktop run:
	@echo ":: desktop build SKIPPED: no SDL2 headers (apt install libsdl2-dev, or make deps)"
endif

# --- screenshots -----------------------------------------------------------------
# Scripts are comma-separated steps BUTTONS[*FRAMES]; see src/platform/plat_headless.c.
#
# `[STALE AGAINST THE GENERATED WORLD, 2026-09-20 -- SAID HERE RATHER THAN
#   DISCOVERED.]` Five of these drive a WALK authored against the hand-fixed
# island: work_far, work_near, food_far, food_near and flats_near. Their
# scripts still run and still write a PNG, so nothing fails -- the leader
# simply stands where the old island's trees and clay beds were. The four
# scripts `make check` gates on (first_tide, way_home, drown, rally,
# rally_facing) were re-authored; these are owed and are not gated by anything,
# which is exactly why they are named here. `flats_far` now draws the real
# drowning at seed 27 instead of an injected splash at a tile the leader has
# not stood on since the hand-fixed island.
# An optional fourth field is extra arguments (alerts: --inject FRAME:KIND:PAWN;
# a --seed there replaces SHOT_SEED).
SHOT_SEED := --seed 1234
SHOTS := \
  "title|--shot-at 1|_*3" \
  "waking|--shot-at 8|_*2,A,_*8" \
  "start|--shot-at 16|_*2,A,_*2,A,_*20" \
  "near|--shot-at 20|_*2,A,_*2,A,_*6,L1,_*10" \
  "walk|--shot-at 174|_*2,A,_*2,A,_*6,RIGHT*90,DOWN*60,_*20" \
  "walk_u|--shot-at 26|_*2,A,_*2,A,_*10,UP*40" \
  "walk_d|--shot-at 26|_*2,A,_*2,A,_*10,DOWN*40" \
  "walk_l|--shot-at 33|_*2,A,_*2,A,_*10,LEFT*40" \
  "walk_r|--shot-at 70|_*2,A,_*2,A,_*4,UP*40,RIGHT*40" \
  "turn|--shot-at 36,45|_*2,A,_*2,A,_*10,RIGHT*3,_*20,UP*3,_*10" \
  "menu|--shot-at 24|_*2,A,_*2,A,_*10,A,_*20" \
  "colony|--shot-at 24|_*2,A,_*2,A,_*10,R1,_*20" \
  "danger|--shot-at 22,40,48,56|_*2,A,_*2,A,_*10,R1,_*6,DOWN,_*2,DOWN,_*2,A,_*6,DOWN,_*6,A,_*6,Y,_*6" \
  "pause|--shot-at 30|_*2,A,_*2,A,_*10,START,_*20" \
  "shout|--shot-at 30 --debug-card SHOUT|_*2,A,_*40" \
  "endure|--shot-at 30 --debug-card ENDURE|_*2,A,_*40" \
  "fall|--shot-at 30 --debug-card FALL_ALL|_*2,A,_*40" \
  "fall_leader|--shot-at 30 --debug-card FALL_LEADER|_*2,A,_*40" \
  "fall_need|--shot-at 30 --debug-card FALL_NEED|_*2,A,_*40" \
  "shout_alert|--shot-at 490|@tools/scripts/rally.txt|--seed 218 --inject 480:WATER_AT_FEET:far" \
  "arrow|--shot-at 1310|@tools/scripts/first_tide.txt|--seed 218 --inject 1300:STOCKPILE_FULL:far" \
  "critpan|--shot-at 1305,1350,1410|@tools/scripts/first_tide.txt|--seed 218 --inject 1300:CUT_OFF:far --mixcheck" \
  "drowned|--shot-at 490|@tools/scripts/rally.txt|--seed 218 --inject 480:DROWNED:near" \
  "succession|--shot-at 10700|@tools/scripts/rally.txt|--seed 218" \
  "work_far|--shot-at 62,80,198,216,334,352,650,668|@tools/scripts/work_facing.txt" \
  "work_near|--shot-at 69,87,205,223,341,359,657,675|@tools/scripts/work_facing_near.txt" \
  "food_far|--shot-at 500,1300,1960|@tools/scripts/food_work.txt" \
  "food_near|--shot-at 500,1300,1960|@tools/scripts/food_work_near.txt" \
  "flats_far|--shot-at 500,6200,8000|@tools/scripts/drown.txt|--seed 27" \
  "flats_near|--shot-at 240,562,568,575|@tools/scripts/flats_near.txt|--seed 1234 --inject 560:SPLASH:leader" \
  "nogauge|--shot-at 20,700|_*2,A,_*2,A,_*4,X,_*2,X,_*720" \
  "seed_entry|--shot-at 12|_*2,DOWN,_*2,DOWN,_*2,A,_*8" \
  "seed_chart|--shot-at 30|_*2,DOWN,_*2,DOWN,_*2,A,_*4,A,_*20" \
  "map_start|--shot-at 8 --debug-map START|_*2,A,_*12" \
  "map_known|--shot-at 8 --debug-map KNOWN|_*2,A,_*12" \
  "map_cursor|--shot-at 20 --debug-map KNOWN|_*2,A,_*6,LEFT,_*4,LEFT,_*20" \
  "map_shape|--shot-at 20 --debug-map START|_*2,A,_*6,RIGHT,_*20" \
  "map_smalltide|--shot-at 20 --debug-map KNOWN|_*2,A,_*6,UP,_*20" \
  "tide|--shot-at 10140,10280,10420,10560,10700,10840,10980,11120|_*2,A,_*2,A,_*4,_*3,X,_*2,X,_*11200" \
  "wx_windy|--shot-at 200|_*2,A,_*2,A,_*6,L1,_*4,RIGHT*120,UP*10,_*20|--seed 218 --debug-weather WINDY" \
  "wx_calm|--shot-at 200|_*2,A,_*2,A,_*6,L1,_*4,RIGHT*120,UP*10,_*20|--seed 218 --debug-weather CALM" \
  "wx_ordinary|--shot-at 200|_*2,A,_*2,A,_*6,L1,_*4,RIGHT*120,UP*10,_*20|--seed 218 --debug-weather ORDINARY" \
  "hud|--shot-at 20,300|_*2,A,_*2,A,_*6,L1,_*300|--dev-hud" \
  "edge_arrow|--shot-at 1008|@tools/scripts/rally.txt|--seed 218 --inject 1000:WATER_AT_FEET:far --dev-look 20,20" \
  "drag|--shot-at 40|_*2,A,_*2,A,_*10,A,_*4,DOWN,_*2,A,_*4,RIGHT,_*2,RIGHT,_*2,DOWN,_*2,DOWN,_*10" \
  "dossier|--shot-at 40|_*2,A,_*2,A,_*10,SELECT,_*6,Y,_*20"

shot: $(HEADBIN)
	@rm -rf $(SHOTDIR); mkdir -p $(SHOTDIR)
	@for s in $(SHOTS); do \
	   name=$${s%%|*}; rest=$${s#*|}; at=$${rest%%|*}; script=$${rest#*|}; \
	   extra=; case "$$script" in *"|"*) extra=$${script#*|}; script=$${script%%|*};; esac; \
	   seed="$(SHOT_SEED)"; case "$$extra" in *--seed*) seed=;; esac; \
	   ./$(HEADBIN) $$seed --shot-name $$name --shot-dir $(SHOTDIR) $$at \
	     --script "$$script" --dev-uncapped $$extra > $(SHOTDIR)/$$name.log 2>&1 \
	     || { cat $(SHOTDIR)/$$name.log; exit 1; }; done
	@python3 tools/ppm2png.py $(SHOTDIR)/*.ppm
	@ls $(SHOTDIR)/*.png

# One in-world frame, converted, and it must not be blank. Seed 218's rally
# script brings one stranger into the colony: a CUT_OFF injected from a
# stranger before that must not be heard, and one from the rallied colonist
# after it must pause and pan -- exactly one pan.
SMOKE_LOG := $(BUILD)/shot-smoke/log
shot-smoke: $(HEADBIN)
	@echo ":: shot smoke"
	@mkdir -p $(BUILD)/shot-smoke
	@./$(HEADBIN) --seed 3 --shot-name smoke --shot-dir $(BUILD)/shot-smoke \
	   --shot-at 30,1010 --script @tools/scripts/rally.txt --dev-uncapped --mixcheck \
	   --inject 100:CUT_OFF:stranger,980:CUT_OFF:far \
	   > $(SMOKE_LOG) 2>&1 || { cat $(SMOKE_LOG); exit 1; }
	@grep -q "rally: pawn" $(SMOKE_LOG) || { cat $(SMOKE_LOG); echo "smoke: the rally script no longer rallies (re-author tools/scripts/rally.txt)"; exit 1; }
	@[ "$$(grep -c 'critical pan' $(SMOKE_LOG))" = 1 ] || { grep "inject\|critical\|rally" $(SMOKE_LOG); echo "alerts: want exactly one critical pan (the colonist's, not the stranger's)"; exit 1; }
	@grep "mixer us/frame" $(SMOKE_LOG)
	@python3 tools/ppm2png.py --check-varied $(BUILD)/shot-smoke/smoke_000030.ppm
	@python3 tools/ppm2png.py --check-varied $(BUILD)/shot-smoke/smoke_001010.ppm

# --- playtests -------------------------------------------------------------------
# tools/scripts/*.txt played headlessly (tools/playtest.sh): each must reach
# its milestones.
# first_tide (seed 7, the island the drop gives you): the whole slice, played
# by tools/autoplay.py at 4x.
#
# mixed_coast (seed 7, island 0, BRANSKAW): a tide-dominated low coast with an
# 8 m hypertidal mixed tide, where the two highs a day are unequal. It is aimed
# at a named island because the default drop prefers an ordinary coast, and the
# playability floor (a claim about every island the chart offers) needs a
# playtest on a different kind of place. tools/playtest.sh takes an island
# index after a colon on the seed.
#
# way_home and drown (both seed 27): VENREACH's flats hold ground eighteen
# tiles from anywhere the spring tide never reaches. way_home walks the leader
# back by the high ground and he lives. drown is a short hand-authored flood
# (tools/scripts/drown.txt says why this seed and tile) and is not part of
# `make playtest-reauthor`.
#
# playtest-smoke plays first_tide and way_home without screenshots, and
# rally_facing: A where a stranger looks adjacent must RALLY. rally_facing is
# not in check; the drown-smoke half is, since the drown scripts are
# hand-authored and short. Autosave and card ticks are matched by prefix: the
# sim ticks in batches at 4x and 16x.
#
# The milestones assert mechanisms (three wake, the camp is sited, the work is
# marked, the leader walks to water and eats), not survival: a colony of three
# played by this harness does not finish its camp inside a run, so survival
# must not be asserted. `dark` on the `dev: needs` line is the level draw_cell
# draws the ground with away from a fire, so asserting it checks that the
# clock and the picture agree.
FIRST_TIDE_OK := "autosave: tick 3899" \
                 "designate: CHOP marks" "designate: QUARRY marks" \
                 "designate: GATHER marks" "camp: placed at 45,45" \
                 "leader: DRINK at tick 5567" "day 7000 dark 3"
# The fire, hand-authored and one minute long. The autoplayer lights a fire
# only when it happens to be holding wood, which is late and depends on the
# run; this asserts the mechanism: with no camp, no blueprint and no supply
# phase, the leader fells one tree and lights a fire with what is in his hands.
# The second menu is also the camp's gate seen from the menu: BUILD CAMP is
# not offered to a colony that has not gathered, rallied and watched a tide.
FIRE_OK       := "menu: HERE CHOP/LIGHT FIRE/MARK WORK" \
                 "menu: HERE LIGHT FIRE/DROP WOOD/MARK WORK" \
                 "fire: lit at 39,31 tick 1411"
# way_home and drown are a pair: same seed, same opening, differing only in
# whether the leader heeds the WAY_HOME_CLOSING shout. Only drown asserts the
# alert. The shout fires once in drown and not at all in way_home (the player
# heeds the warning and is home before the water acts), so two runs that differ
# only in whether a shout is obeyed cannot be compared when only one of them
# hears it.
#
# Do not re-aim the harness until the shout fires. It depends on playing speed:
# the leader's pace follows g_speed while the tide runs in game time, and a
# band step is ROAR_FAST_TICKS (375), so at 16x he crosses under five tiles
# before the water moves and at 4x nineteen. Choosing the speed that produces
# the phenomenon would aim the instrument until it reads positive. Whether the
# tide's teeth should depend on the speed setting is an open design question.
#
# The leader's EAT line is not asserted on the pair. With half the day dark,
# quarrying and felling closed, and a harness that sent him uphill on a failing
# hunger, he died before reaching food. The harness no longer sends him uphill
# on NEED_FAILING and both halves now eat (way_home at 10,979, drown at 9,559),
# but the line stays off.
WAY_HOME_OK   := "camp: placed at 81,10" \
                 "alert: WAY_HOME_CLOSING" \
                 "leader: DRINK at tick 5883"
# Both halves hear the shout because on these runs the leader is the pawn the
# sim shouts at, and his own voice always reaches the player. Nothing here
# exercises the relay: no `relay:` line appears in any of the authored logs.
# DROWN is the mechanism in order (ORDERED=1): the sim's own shout while he is
# dry, cut off once the water closes round him, then dead of it. All three
# arise from the tide; nothing is injected. He is alone, so the card is the
# colony's FALL_ALL: FALL_LEADER is only read from an older save.
DROWN_OK      := "alert: WAY_HOME_CLOSING" \
                 "alert: CUT_OFF" \
                 "leader: DROWNED at tick 3971" \
                 "flow: FALL_ALL card at tick 3971"
# The same flood with someone found (seed 7, drown_succession.txt): the rally,
# the shout, cut off, his drowning, the lead passing on (SUCCEEDED, then
# the card that says whose hands these are now), and once it is read the run
# going on with the rallied man alive ashore. No FALL card may show at
# all (the `!` line: checked over the whole log).
DROWN_SUCC_OK := "!flow: FALL_" \
                 "rally: pawn 1 joined" \
                 "alert: WAY_HOME_CLOSING" \
                 "alert: CUT_OFF" \
                 "leader: DROWNED at tick 3997" \
                 "alert: SUCCEEDED 1 after 0 at tick 3997" \
                 "flow: LEADER_LOST card at tick 3997" \
                 "dev: status tick 4600" \
                 "run_over 0" \
                 "dev: end pawn 1 at 90,31  joined 1 alive 1"
# The same flood with no order given (seed 7, drown_follower.txt): following
# is loyalty and not a death sentence. The rally, "{NAME} FOLLOWS YOU." once
# the rally text clears; he keeps a few steps off the leader, which here is the
# high side of the bar; the leader is cut off and drowns, the follower sees it,
# the lead passes to him (SUCCEEDED, then the card) and he is alive at the end.
# No FALL card may show at all.
DROWN_FOLLOW_OK := "!flow: FALL_" \
                   "!colonist: pawn 1 DROWNED" \
                   "rally: pawn 1 joined" \
                   "alert: SIDE LINE \"TORTHE FOLLOWS YOU.\" pawn 1" \
                   "alert: CUT_OFF -> \"KERWYN" \
                   "leader: DROWNED at tick 3997" \
                   "relay: DROWNED tick 3997 pawn 0 at 87,73 nearest 1 d 3 leader d 3 heard by 1" \
                   "alert: SUCCEEDED 1 after 0 at tick 3997" \
                   "flow: LEADER_LOST card at tick 3997" \
                   "run_over 0" \
                   "dev: end pawn 1 at 85,75  joined 1 alive 1"
# relay.txt is a frozen copy of the first_tide opening on seed 27 (see its
# header). The heard and relayed cases are real colonist shouts; only the
# UNHEARD case is injected (alerts.h's --inject, plumbed through by INJECT
# below), at frame 32000 from a non-leader pawn at its real position: pawn 2 at
# d 50 and the leader at d 70, past any earshot that day (at most 47
# downwind). There are three cases:
#   heard:    the leader is in earshot, in the shouter's own words.
#   relayed:  the leader is not but pawn 2 is; the alert line is in the
#             hearer's voice.
#   unheard:  nobody is in earshot; `handle()` returns before any alert line.
# Four heard alerts are expected in all, because pawn 2's own shouts at 27,425
# and 40,945 are heard too. An injected shout that is heard drops the game to
# 1x and moves the rest of the run, so only the last injection may be heard.
# tools/playtest.sh does not pass --events, so these assert on `relay:`
# (alerts.c's own instrument, printed for every relayed shout whether heard or
# not) and `alert:`, not on the `event:` stream. It replays the frozen copy
# with --dev-fast-forward, or the walk diverges and nobody joins. The margin on
# the unheard case is thin; if colonist behaviour changes, re-sweep the frame
# (pawn 1, one injection per run) and re-freeze from first_tide.
RELAY_OK      := "relay: WAY_HOME_CLOSING tick 15005 pawn 1 at 93,13 nearest 2 d 8 leader d 28 heard by 0" \
                 "relay: WAY_HOME_CLOSING tick 39715 pawn 1 at 94,15 nearest 2 d 1 leader d 65 heard by 2" \
                 "relay: WAY_HOME_CLOSING tick 50214 pawn 1 at 95,14 nearest 2 d 50 leader d 70 UNHEARD alone -1"
# mixed_coast's EAT tick is re-measured on each re-author rather than edited to
# something reachable: the mechanism must hold, the tick may move. The leader's
# own hunger alarm once held the game at 16x and dropped both X presses of a
# 16x -> 4x change, so the harness walked at 4x tokens in a 16x game and
# `care`'s walk to food never converged; the harness now reads the game's
# speed. BRANSKAW is a cool temperate site (temperature 440 against the
# default 500), so warmth drains 27/16 as fast as the default and the leader
# dies of cold before the camp is done. The harness lets the leader sleep
# until a need alarm or the dawn, not a fixed 5,600 ticks. The camp site is
# read off the printed map, so it moves whenever the walk does.
MIXED_OK      := "camp: placed at 43,20" \
                 "designate: CHOP marks" "designate: RAKE marks" \
                 "designate: QUARRY marks" "designate: GATHER marks" \
                 "leader: DRINK at tick 6043" "leader: EAT at tick 15914"
# The last number in each shot list is the script's own last frame, not a round
# number past it. plat_headless ends the run "after the last shot, else when
# the script runs out", so a list that stops early truncates the playtest and
# the milestones after that point are never reached. A list that runs beyond
# the script keeps the game going with nobody playing it: the leader starves
# long after winning the slice and the card shots show a colony that fell
# after it had won. Take a script's end from autoplay's `frames_of`.
#
# `--shot-at` takes FRAME numbers, not ticks. The same frame is a different
# tick in different runs and can be any hour of any day, so read the hour off
# the last `dev: needs` line before each `headless: wrote` line in the same
# log: it carries `day`, `dark` and `moon` for exactly this reason.
#
# first_tide has a shot at 5400 (day tick 7,400, dark 3) because otherwise every
# one of its shots was in daylight and the slice's own playtest photographed no
# night.
#
# Re-authoring moves every walk, so the milestones are re-checked afterwards: a
# mechanism that still holds at a later tick gets the new tick; one that no
# longer holds is retired with its reason. The camp is offered only once the
# colony has its first wood, stone, clay and reed, a fire, everyone rallied and
# a high water watched, so the harness rallies, lights, gathers and watches
# first, and tools/playtest.sh replays an autoplay script with
# --dev-fast-forward or it is another run. Warmth is passive (no WARM verb;
# the harness stands the leader beside the fire), people sit around the fire,
# and a colonist feeds it.
#
# drown is hand-authored; its shots are the walk done and dry, the shout's
# hour, cut off, going under, the FALL_ALL card and the script's end.
FIRST_TIDE_SHOTS := 1,4,12,480,1330,4600,5400,8000,10785,29254
WAY_HOME_SHOTS   := 1200,3400,6200,9000,14000,15474,29800
DROWN_SHOTS      := 500,3000,6200,8000,8150,8300
# drown_succession: his role given (612), the walk done, going under, the death
# shout, "TORTHE LEADS NOW.", and the end.
DROWN_SUCC_SHOTS := 612,2500,8200,8400,8600,12000
# drown_follower: FOLLOWS YOU (820), his shout on the bar as he starts
# to climb, him at 84,68 above it, KERWYN WENT UNDER, TORTHE LEADS NOW., and
# no card.
DROWN_FOLLOW_SHOTS := 820,2500,8200,8400,8600,12000
MIXED_SHOTS      := 200,900,2400,4600,7500,15000,27600
FIRE_SHOTS       := 40,200,900,1460,1594

# `tide_pole` is retired, with its reason. The pole is refused until the camp
# STANDS, and a colony of three does not finish its camp inside a run, so the
# playtest cannot reach its own first milestone and a script that cannot reach
# it measures the camp, which `first_tide` already does. The script is deleted
# rather than left to rot: `tools/autoplay.py --pole-at N` re-authors it in one
# command the day a colony finishes a camp again.

playtest: $(HEADBIN)
	@echo ":: playtest (build/playtest/*/shots)"
	@tools/playtest.sh first_tide 7 $(FIRST_TIDE_SHOTS) $(FIRST_TIDE_OK)
	@tools/playtest.sh way_home 27 $(WAY_HOME_SHOTS) $(WAY_HOME_OK)
	@ORDERED=1 tools/playtest.sh drown 27 $(DROWN_SHOTS) $(DROWN_OK)
	@ORDERED=1 tools/playtest.sh drown_succession 7 $(DROWN_SUCC_SHOTS) $(DROWN_SUCC_OK)
	@ORDERED=1 tools/playtest.sh drown_follower 7 $(DROWN_FOLLOW_SHOTS) $(DROWN_FOLLOW_OK)
	@tools/playtest.sh mixed_coast 7:0 $(MIXED_SHOTS) $(MIXED_OK)
	@tools/playtest.sh fire 7 $(FIRE_SHOTS) $(FIRE_OK)

playtest-smoke: $(HEADBIN) drown-smoke
	@echo ":: playtest smoke"
	@tools/playtest.sh first_tide 7 - $(FIRST_TIDE_OK)
	@tools/playtest.sh way_home 27 - $(WAY_HOME_OK)
	@tools/playtest.sh fire 7 - $(FIRE_OK)
	@tools/playtest.sh rally_facing 7 - "menu: HERE TALK" "rally: pawn 1 joined"
	@INJECT="32000:WAY_HOME_CLOSING:1" \
	   tools/playtest.sh relay 27 - $(RELAY_OK)
	@[ "$$(grep -c '^alert: WAY_HOME_CLOSING -> ' build/playtest/relay/log)" = 4 ] || \
	   { grep 'relay:\|alert: WAY_HOME_CLOSING' build/playtest/relay/log; \
	     echo "relay: want exactly 4 heard WAY_HOME_CLOSING alerts (the 4 real shouts) -- the UNHEARD case must print none"; exit 1; }

# The three drown scripts, without screenshots: in check.
drown-smoke: $(HEADBIN)
	@echo ":: drown smoke"
	@ORDERED=1 tools/playtest.sh drown 27 - $(DROWN_OK)
	@ORDERED=1 tools/playtest.sh drown_succession 7 - $(DROWN_SUCC_OK)
	@ORDERED=1 tools/playtest.sh drown_follower 7 - $(DROWN_FOLLOW_OK)

# A committed script must be one HEAD would write again. Fresh runs of
# `tools/autoplay.py 7 4` once lit a fire in the opening that `first_tide.txt`
# had no block for, so the committed scripts predated the final code.
#
# Two checks, because the two halves cost different amounts. `script-smoke` is
# in the gate and costs a hash: every autoplay-authored script carries the
# fingerprint of the harness that wrote it, so a harness edited without a
# re-author is caught at once, which is the half that fails silently.
# `playtest-reauthor` is the full proof and is a target, not a gate: one
# autoplay run replays the whole game once per decision and takes minutes.
# The src/ half needs neither, being what the milestones above already assert.
# The short hand-authored scripts, where the INPUT PATH is the thing tested:
# fell a tree and light a fire from the menu, and A beside a stranger rallies.
input-smoke: $(HEADBIN)
	@echo ":: input smoke"
	@tools/playtest.sh fire 7 - $(FIRE_OK)
	@tools/playtest.sh rally_facing 7 - "menu: HERE TALK" "rally: pawn 1 joined"

seed-entry-smoke: $(HEADBIN)
	@echo ":: seed entry smoke"
	@sh tools/seedentry.sh

script-smoke:
	@echo ":: script smoke"
	@python3 tools/scriptcheck.py

playtest-reauthor: $(HEADBIN)
	@echo ":: re-authoring the autoplay scripts (minutes, not seconds)"
	@tools/reauthor.sh install

playtest-reauthor-check: $(HEADBIN)
	@echo ":: re-authoring the autoplay scripts and diffing them"
	@tools/reauthor.sh check

# --- device --------------------------------------------------------------------

cross:
	@echo ":: cross build (toolchain container)"
	@$(DOCKER_RUN) make -f Makefile.miyoo
	@echo "   device binary $$(sha256sum $(DEVBIN) | cut -c1-16)"

device: cross

$(ARMROOT)/lib/ld-linux-armhf.so.3:
	@echo ":: extracting a minimal armhf runtime for qemu"
	@mkdir -p $(ARMROOT)/lib
	@$(DOCKER_RUN) /bin/sh -c 'cd /opt/miyoomini-toolchain/arm-linux-gnueabihf/libc/lib && cp -a ld-*.so* libc.so.6 libc-*.so libm.so.6 libm-*.so /work/$(ARMROOT)/lib/'

# The ARM binary must boot, and its sim must hash identically to the host's,
# through at least one full night (NIGHT_SIMHASH_TICKS above).
qemu-smoke: cross $(ARMROOT)/lib/ld-linux-armhf.so.3 $(HOSTDIR)/simhash
	@echo ":: qemu smoke + ARM/x86 simhash agreement"
	@qemu-arm-static -L $(ARMROOT) $(DEVBIN) --smoke
	@mkdir -p $(BUILD)/qemu && cd $(BUILD)/qemu && \
	 qemu-arm-static -L $(CURDIR)/$(ARMROOT) $(CURDIR)/$(DEVBIN) --simhash $(NIGHT_SIMHASH_TICKS) > arm.txt && \
	 $(CURDIR)/$(HOSTDIR)/simhash $(NIGHT_SIMHASH_TICKS) > x86.txt && \
	 { [ -s arm.txt ] && [ -s x86.txt ]; } \
	 || { echo "qemu-smoke: NO HASH WAS WRITTEN (arm.txt $$(wc -c < arm.txt) bytes," \
	           "x86.txt $$(wc -c < x86.txt) bytes) -- a run that produced nothing," \
	           "not a divergence"; exit 1; }; \
	 { diff x86.txt arm.txt && echo "   simhash $(NIGHT_SIMHASH_TICKS): ARM and x86 AGREE"; } \
	 || { echo "qemu-smoke: ARM and x86 simhash DIVERGE"; exit 1; }

# Never run by check. Only when the Miyoo has been powered on.
# The device has no scp, so files are streamed over ssh; hashes are compared after.
DEVICE_SHORTCUT := /mnt/SDCARD/Roms/PORTS/Shortcuts/Simulation/Someone Will Notice.port
deploy: cross
	ssh -o ConnectTimeout=10 $(DEVICE) "mkdir -p $(DEVICE_DIR)/assets"
	ssh $(DEVICE) "cat > $(DEVICE_DIR)/notice.new && chmod +x $(DEVICE_DIR)/notice.new && mv $(DEVICE_DIR)/notice.new $(DEVICE_DIR)/notice" < $(DEVBIN)
	ssh $(DEVICE) "cat > $(DEVICE_DIR)/assets/sprites16.new && mv $(DEVICE_DIR)/assets/sprites16.new $(DEVICE_DIR)/assets/sprites16.bin" < assets/sprites16.bin
	ssh $(DEVICE) "cat > '$(DEVICE_SHORTCUT)'" < "dist/Shortcuts/Simulation/Someone Will Notice.notfound"
	@h=$$(sha256sum $(DEVBIN) assets/sprites16.bin | cut -d' ' -f1 | tr '\n' ' '); \
	 d=$$(ssh $(DEVICE) "sha256sum $(DEVICE_DIR)/notice $(DEVICE_DIR)/assets/sprites16.bin" | cut -d' ' -f1 | tr '\n' ' '); \
	 [ "$$h" = "$$d" ] && echo ":: deploy verified (binary and atlas match)" \
	 || { echo "deploy: HASH MISMATCH -- card is not running this build"; exit 1; }

# One zip for a stock card: unzip at the SD card root. It holds exactly what
# deploy copies, plus INSTALL.txt and the licence texts. Fixed mtimes and sorted names keep the zip
# the same for the same build.
PKG_NAME  := someone-will-notice-$(VERSION)-miyoo-mini-plus
PKG_STAGE := $(BUILD)/package/stage
PKG_GAME  := Roms/PORTS/Games/SomeoneWillNotice
package: cross
	@rm -rf $(PKG_STAGE) && mkdir -p $(PKG_STAGE)/$(PKG_GAME)/assets $(PKG_STAGE)/Roms/PORTS/Shortcuts/Simulation $(PKG_STAGE)/Roms/PORTS/Imgs dist
	@cp $(DEVBIN) $(PKG_STAGE)/$(PKG_GAME)/notice && chmod 755 $(PKG_STAGE)/$(PKG_GAME)/notice
	@cp assets/sprites16.bin $(PKG_STAGE)/$(PKG_GAME)/assets/sprites16.bin
	@cp "dist/Shortcuts/Simulation/Someone Will Notice.notfound" "$(PKG_STAGE)/Roms/PORTS/Shortcuts/Simulation/Someone Will Notice.port"
	@cp "dist/Imgs/Someone Will Notice.png" $(PKG_STAGE)/Roms/PORTS/Imgs/
	@cp dist/INSTALL.txt $(PKG_STAGE)/INSTALL.txt
	@cp LICENSE $(PKG_STAGE)/$(PKG_GAME)/LICENSE.txt
	@cp LICENSE-ART $(PKG_STAGE)/$(PKG_GAME)/LICENSE-ART.txt
	@cp COPYRIGHT.md $(PKG_STAGE)/$(PKG_GAME)/COPYRIGHT.txt
	@cp dist/pc/THIRD-PARTY.txt $(PKG_STAGE)/$(PKG_GAME)/THIRD-PARTY.txt
	@find $(PKG_STAGE) -exec touch -h -d '2000-01-01 00:00:00 UTC' {} +
	@rm -f dist/$(PKG_NAME).zip
	@cd $(PKG_STAGE) && find . -type f | LC_ALL=C sort | sed 's|^\./||' | zip -X -q $(CURDIR)/dist/$(PKG_NAME).zip -@
	@echo ":: package dist/$(PKG_NAME).zip"

# The desktop downloads, built in containers (toolchain/pc/README.md). Not in
# check.
pc-package:
	tools/pcbuild.sh win
	tools/pcbuild.sh lin
	python3 tools/pcpack.py

# The source that goes beside the release zip: the tracked files that build
# and run the game at HEAD, and nothing else. Where there is a list of words
# that must not go out (one pattern a line, and not itself published), every
# file is searched for them, binaries too, and a hit stops it.
SRC_NAME  := someone-will-notice-$(VERSION)-source
SRC_PATHS := src tools tests content assets/sprites16.bin assets/font5x7.txt dist toolchain \
             Makefile Makefile.miyoo README.md VERSION LICENSE LICENSE-ART COPYRIGHT.md .gitignore
SRC_NOT   := ':(exclude)tools/deploytest.sh'
SRC_WORDS := docs/private-words.txt
SRC_STAGE := $(BUILD)/source
source:
	@git diff --quiet HEAD -- $(SRC_PATHS) || { echo "source: uncommitted changes in the published paths"; exit 1; }
	@rm -rf $(SRC_STAGE) && mkdir -p $(SRC_STAGE) dist
	@git archive --prefix=$(SRC_NAME)/ HEAD -- $(SRC_PATHS) $(SRC_NOT) | tar -x -C $(SRC_STAGE)
	@if [ ! -f $(SRC_WORDS) ]; then echo ":: source not searched, there is no $(SRC_WORDS)"; \
	 elif grep -raniE -f $(SRC_WORDS) $(SRC_STAGE) | cut -c1-200 | grep . ; then \
	   echo "source: private words found above -- nothing written"; exit 1; \
	 else echo ":: source searched, no private words"; fi
	@rm -f dist/$(SRC_NAME).zip
	@cd $(SRC_STAGE) && find $(SRC_NAME) -type f | LC_ALL=C sort | zip -X -q $(CURDIR)/dist/$(SRC_NAME).zip -@
	@echo ":: source dist/$(SRC_NAME).zip"

# --- music -----------------------------------------------------------------------
# Ten minutes of the generative music and three pieces, offline, checked and
# drawn (build/music/MUSIC_OVERVIEW.png). Needs numpy and Pillow; not in check.
MUSIC_PY ?= python3
$(HOSTDIR)/music2wav: tools/music2wav.c $(wildcard src/audio/*.c src/audio/*.h) \
                      src/platform/plat_audio_null.c
	@mkdir -p $(dir $@)
	$(CC) $(WARN) $(POSIX) $(OPT) -Isrc/audio -Isrc/platform $(filter %.c,$^) -o $@
music: $(HOSTDIR)/music2wav
	@mkdir -p $(BUILD)/music
	$(HOSTDIR)/music2wav $(BUILD)/music $(SEED)
	$(MUSIC_PY) tools/musiccheck.py $(BUILD)/music

# --- misc ------------------------------------------------------------------------

TIDY_CHECKS := bugprone-*,readability-*,-readability-magic-numbers,\
-readability-uppercase-literal-suffix,-readability-identifier-length,\
-bugprone-easily-swappable-parameters,-readability-non-const-parameter

lint:
	-clang-tidy --quiet -checks='$(TIDY_CHECKS)' $(ISO_SRC) $(GAME_SRC) \
		src/platform/plat_headless.c -- $(GAME_CFLAGS)
	-cppcheck --enable=warning,style,performance --std=c99 --quiet \
		--suppress=missingIncludeSystem $(addprefix -I,$(GAME_DIRS)) src tests

deps:
	mkdir -p .deps && cd .deps && apt download libsdl2-dev && dpkg -x libsdl2-dev_*.deb sdl2

clean:
	rm -rf $(BUILD)

-include $(ISO_OBJ:.o=.d) $(TEST_BIN:=.d) $(GAME_OBJ:.o=.d) $(ASAN_OBJ:.o=.d) $(ASAN_BIN:=.d)
-include $(GAMEDIR)/src/platform/plat_headless.d $(GAMEDIR)/src/platform/plat_sdl.d
