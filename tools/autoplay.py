#!/usr/bin/env python3
"""THE HARNESS PLAYER: a headless run played by something that heeds the alarms.

    tools/autoplay.py SEED [SPEED] [--ticks N] [--out DIR] [--tag NAME]

Earlier autoplayers ignored the game's shouts. They marked work, walked out,
walked back, and topped the leader's needs up BETWEEN trips -- so the only
deaths were neglect, the tide killed nobody, and we could not tell whether the daily round on the flats ever costs a life. This one
plays off the event stream:

  * WAY_HOME_CLOSING for the leader, or CUT_OFF, or water at his feet: it
    stops what it is doing and walks him to ground the spring tides never
    reach, by the shortest way that is not through water.
  * NEED_LOW / NEED_FAILING naming the leader, or any need under CARE_PCT: it
    takes him to the hearth to EAT and SLEEP, or to a pile to eat raw before
    the camp stands; cold, it stands him beside a lit fire (warmth has no
    verb -- being near the fire is what warms).
  * It marks food and materials, goes out on the ebb, and comes home.
  * It carries: his own dug clay and cut reed ride home in his hands and
    are DELIVERed to the camp or the stockpile.

HOW IT PLAYS AT ALL. One live headless game (`--pipe`, plat_headless.c) is fed
the script a segment at a time, and after each the harness reads what the game
printed: it sees what a player would see at that moment and nothing more, and
a reaction lands within a segment rather than within a tick -- a second or two
of game time, like a player's. It used to replay the whole run from tick 0 for
every decision, 30-50 minutes a run; one pass is seconds.

TRYING SOMETHING AND TAKING IT BACK is a checkpoint (`mark`) and a `rollback`:
the game forks a sleeping copy of itself and a rollback wakes it, so the run
after a rollback is exactly the run a fresh replay of the kept script gives --
walking paths included, which a save file does not carry. The script written
at the end therefore replays the run exactly with `--script`, and is its
repro.

WHAT IT READS, all on stdout:
  --events        `event: tick N KIND pawn P tile C,R other O`, every event
  --dev-where     `dev: status` / `dev: needs` every 200 ticks, and the end
                  block (where everyone is, and the island around him)
  --dev-fullmap   the whole island as worldgen made it, once

  --ignore KIND[,KIND]  a player who does NOT heed those shouts. This is the
                  other half of the instrument and it is what makes the first
                  half mean anything: a harness that only ever heeds cannot
                  tell a tide with teeth from a tide without them, because
                  both look like "nobody drowned". `--ignore WAY_HOME_CLOSING`
                  keeps him marking until his work is done and only then walks
                  him back, which is exactly the player the shout is for.

It writes <out>/<tag>_<seed>_<speed>.{log,script,txt} and prints a one-line
summary plus a SUMMARY dict.
"""
import argparse
import collections
import hashlib
import heapq
import os
import re
import select
import signal
import subprocess
import sys
import time
import weakref

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SELF = os.path.abspath(__file__)
BIN = os.environ.get("TWBIN", os.path.join(ROOT, "build", "headless", "notice"))
TRACE = None               # --trace: a file the decision trace is written to
# 16x is not in the player's X cycle (a player cannot steer at it), so this
# harness's fast waits need the game started with the one door still open to
# it -- a command-line flag, not a key, so a player's own X presses still stop
# at 4x. Every invocation below carries it; only this harness ever does.
DEV_FAST_FORWARD = "--dev-fast-forward"

DIRS = {"UP": (0, -1), "DOWN": (0, 1), "LEFT": (-1, 0), "RIGHT": (1, 0)}
# Characters of the printed map a person cannot walk onto.
BLOCKED = set("#v~W")
# fullmap: '.' is band 8+, which no spring tide reaches. Digits are bands.
SAFE = "."
CARE_PCT = 55              # TUNE: he sees to a need at or below this
START_FACING = "DOWN"      # the way the leader is turned before anything is pressed
# TUNE (harness): how long he spends on a need, in TICKS. A day is 12,000.
# "WARM" is time stood beside a lit fire: there is no WARM verb any more.
# SLEEP has no fixed length: see `sleep`.
NEED_TICKS = {"EAT": 1600, "WARM": 2000, "DRINK": 1200}
# How often a sleeping leader is looked at: the cadence the game
# prints `dev: needs` at, so every look carries a fresh `dark`.
SLEEP_LOOK_TICKS = 200     # TUNE (harness)
NEED_ALERTS = ("alert: NEED_LOW ", "alert: NEED_FAILING ")
# Top the loose fire up before it goes out. No colonist hauls wood to it --
# FEED FIRE is the leader's own verb, offered by the game (menus.c) whenever he
# stands at it holding wood -- and `make_fire` only lights a NEW one
# once `n["fire"] < 0`, by which point it has already been cold for a while.
# SIM_HEARTH_WOOD_TICKS is 1500 (sim.h); feeding below twice that leaves
# margin for the walk to the stockpile and back before the fire dies.
FIRE_FEED_BELOW = 3000     # TUNE (harness)
# Why FEED FIRE was once never pressed, measured with --trace on seed 27: the
# `live` loop's fire branch ran THREE times in 16,000 ticks (each pass spends
# thousands of ticks on flats trips, marking and `care`), and twice `care` had
# already taken the turn. `care`'s own feed only fired once warmth was under
# CARE_PCT -- and warmth sat at 58-61% while the fuel ran 1,571 -> 0. So the
# fire is tended at the top of every `care` call now, whatever warmth reads,
# unless a need is below this line (no firewood errands while starving).
FIRE_TEND_UNLESS = 30      # TUNE (harness): % a need must exceed to feed first
# Wood for the fire, not only for the camp. `live` marked CHOP only
# while the camp was unbuilt, so on seed 7 a camp finished at 17,000 was the
# last wood anyone cut: the stockpile ran to nothing, WE NEED MORE WOOD was
# shouted 171 times to nobody, and the hearth went out at 30,816. A player
# marks trees when he sees the pile empty, the fire low, or hears the shout.
# What he sees: STOCK WOOD on the stockpile line (`stock` on `dev: status`),
# the hearth's and loose fire's fuel (`hearth`, `fire` on `dev: needs`), and
# the NEED_MATERIAL shout or the hearth's own HEARTH_LOW. The lines are
# the sim's own: the hearth burns a wood per SIM_HEARTH_WOOD_TICKS (1,500), 8 a
# day, and its haulers top it up below SIM_HEARTH_LOW_WOOD (5 wood).
WOOD_STOCK_LOW = 8         # TUNE (harness): stock under a day of hearth -> CHOP
HEARTH_LOW = 5 * 1500      # TUNE (harness): hearth fuel the haulers refill at
WOOD_MARK_EVERY = 3000     # TUNE (harness): ticks a wood marking gets to be felled
WOOD_MARK_TREES = 8        # TUNE (harness): trees marked per wood marking
ITEM_WOOD = 2              # world.h: NEED_MATERIAL's `other` for wood
CARD_WAIT = 40             # frames a mid-play card ignores A for (CARD_MIN_MS)

# The clock every number in this file is measured against.
#
# The game ticks in BATCHES: one batch every TICK_US (50,000 us) of real time,
# `g_speed` sim ticks long. A headless frame is FRAME_US (16,750 us), so a
# batch lands every THIRD frame at every speed -- measured, not assumed: 300
# frames is 100 ticks at 1x, 400 at 4x and 1,600 at 16x.
#
# The leader's legs used to run on that BATCH clock: `leader_pace` was `g_speed`, so a dry tile cost
# SIM_MOVE_TICKS *batches* -- 5 ticks at 1x, 20 at 4x, 80 at 16x (measured,
# seed 7) -- while his colonists spent `move_wait` per SIM TICK and crossed a
# tile in 5 at any speed. That was dropped: the tide runs in game time, so
# a body paced by real time meets a different sea at every setting of the
# speed knob. A dry tile is now FIVE SIM TICKS, at every speed, measured the
# same way: 5 / 5 / 5 against 5 / 20 / 80.
#
# WHAT THAT COSTS THIS FILE: a tile is no longer a whole number of frames. At
# 4x it is 3.75, so a token's length has to be computed from the RUNNING TOTAL
# of ticks rather than per tile -- see `_emit`. And at 16x a batch is sixteen
# ticks against a five-tick tile, so the SMALLEST WALK THE HARNESS CAN COMMAND
# THERE IS FOUR TILES; tile-exact walking needs 4x or slower, which is what
# WALK_SPEED_MAX enforces.
FRAMES_PER_BATCH = 3       # TICK_US / FRAME_US, measured
SIM_MOVE_TICKS = 5         # sim.h
WADE_MULT = 3              # SIM_WATER_MOVE_MULT: a step INTO water costs three
# The fastest speed at which one token is still one tile: a batch must not be
# longer than the cheapest step (SIM_MOVE_TICKS), or one batch buys several.
WALK_SPEED_MAX = 4
RALLY_REACH = 2            # SIM_RALLY_REACH
CHOP_TICKS = 24 * 20       # SIM_CHOP_WORK x SIM_CHOP_BLOW_EVERY, one tree
POLE_TICKS = 20 * 24       # SIM_POLE_WORK x SIM_POLE_BLOW_EVERY
# `game_speed`'s probe: 150 frames is 50 batches, and a critical shout's hold
# (1.5 s, about 90 frames) can eat up to 30 of them. 16x then passes at least
# 320 ticks, 4x at most 200 and at least 80, 1x at most 50: no overlap.
PROBE_FRAMES = 150
HOLD_FRAMES = 90           # ALERT_PAN_MS + ALERT_HOLD_MS in 16,750 us frames
PROBE_16X = 250
PROBE_4X = 60
# HARD LIMITS, so a stuck harness stops rather than running for ever (one
# replay-per-decision run once hung for three hours).
MAX_SYNCS = 40000          # looks at the live run
SYNC_TIMEOUT = 60          # seconds the game may take to answer one look
WALL_LIMIT = 240           # seconds for the whole run (--timeout)
# The shouts that send him to high ground: the SEA's. A failing need or a
# death by one is not among them -- thirst was carved out of this list inside
# `react` and left hunger in, so a starving leader (or a leader whose colonist
# was starving) was walked uphill and `live` counted the turn spent without
# reaching `care`. High ground answers no need.
ALARM = ("WAY_HOME_CLOSING", "CUT_OFF", "DROWNED")
CHARS = {"CHOP": "T", "QUARRY": "#", "DIG": "v", "CUT": "r", "RAKE": "c", "GATHER": "s"}
# A rallied stranger joins with no roles, and that makes it a general hand: it
# takes any designated job in the queue. The scripted player therefore never
# opens the ROLES screen (no grant of MINER + HAULER at rally), and the soak's `rallied_works` property is what
# proves a roleless newcomer works.


# ---------------------------------------------------------------- the reading


RE_EVENT = re.compile(r"event: tick (\d+) (\w+) pawn (-?\d+) tile (-?\d+),(-?\d+)"
                      r" other (-?\d+)")
RE_STATUS = re.compile(r"dev: status tick (\d+) camp (\d) have (\d+)/(\d+)/(\d+)/(\d+) "
                       r"progress (\d+) stock (\d+)/(\d+)/(\d+)/(\d+)\s+joined (\d+)"
                       r"\s+wet (\d+)\s+leader (-?\d+),(-?\d+) depth (\d+)"
                       r" safe (\d+)\s+goal (\d)")
RE_LEDGER = re.compile(r"dev: status tick (\d+).*wood cut (\d+) drift (\d+) camp (\d+)"
                       r" hearth (\d+) burnt (\d+)")
RE_TIDE = re.compile(r"dev: tide tick (\d+) regime (\d+) stage (\d+) tides (\d+)"
                     r" springs (\d+) days (\d+) mark (\d+) seen (\d+) watch (\d+)"
                     r" safe (\d+) wrong (\d+) beaten (\d+)"
                     r"\s+pole (\d+) at (-?\d+) band (\d+) have (\d+)/(\d+)"
                     r" read (\d+)/(\d+)")
RE_NEEDS = re.compile(r"dev: needs tick (\d+) leader (\d+)/(\d+)/(\d+)/(\d+)  hud (\d+)"
                      r"  food (\d+)/(\d+)  hearth (\d+)"
                      r"  died (\d+)/(\d+)/(\d+)/(\d+)/(\d+)  weary (\d+)  flats (\d+)"
                      r"  told low (\d+) failing (\d+)"
                      r"  fire (-?\d+)/(\d+)  seep (-?\d+),(-?\d+)/(\d+)"
                      r"  chow (-?\d+),(-?\d+)  wood (-?\d+),(-?\d+)"
                      r"(?:  day (\d+) dark (\d+)(?: moon (\d+))?)?")
# Dev lines printed once or rarely, kept with the game's other messages so a
# prefix search does not walk the per-tick timeline.
DEV_MISC = ("dev: leader ", "dev: stranger ", "dev: nearest ", "dev: campsite ",
            "dev: site ", "dev: drink ", "dev: gate")


def _event(m):
    return dict(tick=int(m.group(1)), kind=m.group(2), pawn=int(m.group(3)),
                tile=(int(m.group(4)), int(m.group(5))), other=int(m.group(6)))


def _status(m):
    v = [int(x) for x in m.groups()]
    return dict(tick=v[0], camp=v[1], wood=v[2], clay=v[3], reed=v[4],
                stone=v[5], prog=v[6], sw=v[7], sc=v[8], sr=v[9],
                ss=v[10], joined=v[11], wet=v[12], lc=v[13], lr=v[14],
                depth=v[15], safe=v[16], goal=v[17])


def _ledger(m):
    v = [int(x) for x in m.groups()]
    return dict(tick=v[0], cut=v[1], drift=v[2], to_camp=v[3],
                to_hearth=v[4], burnt=v[5])


def _tide(m):
    """`dev: tide`: what the colony has watched of the sea, and the
    pole it reads the water on."""
    v = [int(x) for x in m.groups()]
    return dict(tick=v[0], regime=v[1], stage=v[2], tides=v[3],
                springs=v[4], days=v[5], mark=v[6], seen=v[7],
                watch=v[8], safe=v[9], wrong=v[10], beaten=v[11],
                pole=v[12], pole_at=v[13],
                pole_band=v[14], pole_wood=v[15],
                pole_stone=v[16], read=v[17], bands=v[18])


def _needs(m):
    v = [int(x) if x is not None else -1 for x in m.groups()]
    return dict(tick=v[0], h=v[1], w=v[2], r=v[3], t=v[4], hud=v[5],
                food=v[6] + v[7], cockles=v[6], samphire=v[7],
                hearth=v[8], drowned=v[9], hunger=v[10], cold=v[11],
                exhaust=v[12], thirst=v[13], weary=v[14], flats=v[15],
                told_low=v[16], told_fail=v[17],
                fire=v[18], fire_fuel=v[19],
                seep=(v[20], v[21]) if v[20] >= 0 else None,
                seeps=v[22],
                chow=(v[23], v[24]) if v[23] >= 0 else None,
                wood=(v[25], v[26]) if v[25] >= 0 else None,
                day=v[27], dark=v[28], moon=v[29])


class Log:
    """EVERYTHING THE LIVE RUN HAS PRINTED, PARSED ONCE, AS IT ARRIVES. The
    old harness re-read the whole log of a fresh replay for every look; one
    live run prints each line once, so each is parsed once and filed. A
    rollback cuts every list back to its length at the checkpoint -- by
    making new lists, so a State taken before the cut still reads what it
    read."""

    KINDS = ("lines", "misc", "events", "status", "ledger", "tide", "needs")

    def __init__(self):
        for k in self.KINDS:
            setattr(self, k, [])

    def sizes(self):
        return tuple(len(getattr(self, k)) for k in self.KINDS)

    def cut(self, sizes):
        for k, n in zip(self.KINDS, sizes):
            setattr(self, k, getattr(self, k)[:n])

    def add(self, line):
        self.lines.append(line)
        if line.startswith("event: "):
            m = RE_EVENT.match(line)
            if m:
                self.events.append(_event(m))
            return
        if line.startswith("dev: status "):
            m = RE_STATUS.match(line)
            if m:
                self.status.append(_status(m))
            m = RE_LEDGER.search(line)
            if m:
                self.ledger.append(_ledger(m))
            return
        if line.startswith("dev: tide "):
            m = RE_TIDE.match(line)
            if m:
                self.tide.append(_tide(m))
            return
        if line.startswith("dev: needs "):
            m = RE_NEEDS.match(line)
            if m:
                self.needs.append(_needs(m))
            return
        if not line.startswith("dev: ") or line.startswith(DEV_MISC):
            self.misc.append(line)


class Where:
    """The `dev: end` block: where everyone is, and the island around the
    leader, as the live run stood at one sync."""

    def __init__(self, lines):
        self.pawns = {}
        self.map = {}
        self.tick = 0
        x0 = None
        for line in lines:
            m = re.match(r"dev: end pawn (\d+) at (\d+),(\d+)\s+joined (\d) alive (\d)"
                         r"\s+job (-?\d+) carry (\d+)", line)
            if m:
                self.pawns[int(m.group(1))] = dict(
                    pos=(int(m.group(2)), int(m.group(3))), joined=int(m.group(4)),
                    alive=int(m.group(5)), job=int(m.group(6)), carry=int(m.group(7)))
                continue
            m = re.match(r"dev: end tick (\d+)", line)
            if m:
                self.tick = int(m.group(1))
                continue
            if line.startswith("dev: map "):
                x0 = int(line.split()[2].split("..")[0].split(",")[0])
                continue
            if x0 is not None and line.startswith("dev: "):
                try:
                    row = int(line[5:8])
                except ValueError:
                    continue
                for i, ch in enumerate(line[9:]):
                    self.map[(x0 + i, row)] = ch


class State:
    """The live run at one sync: the log up to that point and the end block."""

    def __init__(self, log, where):
        self._log = log
        self._n = dict(zip(Log.KINDS, log.sizes()))
        self._lists = {k: getattr(log, k) for k in Log.KINDS}
        self.pawns = where.pawns
        self.map = where.map
        self.tick = where.tick

    def _list(self, kind):
        return self._lists[kind][:self._n[kind]]

    @property
    def log(self):
        return "\n".join(self._list("lines")) + "\n"

    @property
    def leader(self):
        return self.pawns[0]["pos"]

    @property
    def carry(self):
        return self.pawns.get(0, {}).get("carry", 0)

    @property
    def alive(self):
        return self.pawns.get(0, {}).get("alive", 1) != 0

    def lines(self, prefix):
        if prefix.startswith("dev: ") and \
                not prefix.startswith(tuple(p.rstrip() for p in DEV_MISC)):
            src = self._list("lines")
        else:
            src = self._list("misc")
        return [l for l in src if l.startswith(prefix)]

    def events(self, since=-1):
        return [e for e in self._list("events") if e["tick"] > since]

    def status(self):
        return self._list("status")

    def tide(self):
        return self._list("tide")

    def ledger(self):
        """The wood ledger off the status line: where the trees went."""
        return self._list("ledger")

    def needs(self):
        return self._list("needs")


def harness_id():
    """WHICH HARNESS WROTE THIS SCRIPT. Stamped into every script this
    tool authors and checked by `make script-smoke`, because a committed script
    that the current code would not write again is a measurement nobody can
    repeat -- and that is exactly what was found: fresh runs of seed 7 lit a
    fire in `opening()` and the committed `first_tide.txt` had no such block,
    so the scripts predated the final code.

    IT IS THE HARNESS HALF AND IT SAYS SO. A change in `src/` can move a script
    too; that half is caught loudly by the playtest milestones, which replay
    the committed script against the current game. This catches the half that
    is SILENT -- somebody edits this file and does not re-author."""
    with open(SELF, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()[:12]


def frames_of(seg):
    n = 0
    for tok in re.split(r"[,\s]+", seg.strip()):
        if not tok:
            continue
        n += int(tok.split("*")[1]) if "*" in tok else 1
    return n


class Fallen(Exception):
    """The run is over: the leader died, or the colony did."""


class Interrupted(Exception):
    """An alarm took the leader away from what he was doing. Deliberately not
    a RuntimeError: a caller that shrugs off "I could not get there" must not
    also shrug off "he is running for his life"."""


class Timeout(Exception):
    """A hard limit ran out. Not a RuntimeError either: the walks shrug those
    off and try again, and a run out of time must stop."""


class Mark:
    """A CHECKPOINT OF THE LIVE RUN: a sleeping copy of the game process
    (plat_headless.c `!mark`), and what the harness knew at that moment. A
    rollback wakes it, so what comes after is exactly what a fresh replay of
    the kept script would give -- walking paths, alerts and menus included,
    which a save file would not carry. Dropped when the harness lets go of it
    (CPython frees it as the caller's local goes out of scope)."""

    def __init__(self, play, mid, nsegs, sizes, state):
        self.play = play
        self.id = mid
        self.nsegs = nsegs
        self.sizes = sizes
        self.state = state
        self.dead = False

    def __del__(self):
        if not self.dead:
            self.play._drops.append(self.id)


class Play:
    """A script being written by playing it."""

    def __init__(self, seed, out, verbose=True, island=None, ignore=(),
                 play_speed=4, timeout=WALL_LIMIT):
        self.seed = seed
        # The speed this run is PLAYED at: what a walk costs is a function of
        # it (see at_play_speed), so it is a property of the run and not an
        # argument threaded through the phases.
        self.play_speed = play_speed
        # Shouts this player does not act on. Everything else is unchanged,
        # including his needs -- the question is whether the TIDE kills him,
        # so a run that starves instead answers nothing.
        self.ignore = frozenset(ignore)
        # `--island N` lands on a chosen island instead of the default drop, so
        # the harness can be pointed at an awkward coast rather than only at the
        # ordinary one the default drop prefers.
        self.island = [] if island is None else ["--island", str(island)]
        self.out = out
        # EACH SEGMENT CARRIES THE SPEED IN FORCE AFTER IT, and
        # `speed` is READ OFF THE LAST ONE, so a rollback cannot leave the
        # harness believing a speed its script does not have. `[S27a]` AND
        # SO DOES THE FACING, for the same reason. DERIVED FROM THE SCRIPT IS
        # NOT THE SAME AS TRUE IN THE GAME: a press the game drops never
        # happened, so the speed is measured after it is changed (`set_speed`).
        self.segs = []
        self._kept = None         # rollback floor: the mark after a need seen to
        self._endure_seg = None   # segs count once the ENDURE card was dismissed
        self._cards = []          # (which, segs by then) for each later card dismissed
        self.verbose = verbose
        self._drinking = False
        self.notes = []
        self._dir = os.path.join(out, "run%d_%d" % (seed, os.getpid()))
        if not os.path.isdir(self._dir):
            os.makedirs(self._dir)
            os.symlink(os.path.join(ROOT, "assets"), os.path.join(self._dir, "assets"))
        self._fullmap = {}
        # THE LIVE RUN. One game process for the whole run, fed a segment at a
        # time (plat_headless.c --pipe); `_sent` is how many segments it has.
        self._proc = None
        self._buf = b""
        self._sent = 0
        self._log = Log()
        self._st = None           # the State at the last sync, while nothing is unsent
        self._last = None
        self._here = None         # a Mark at exactly the current point, if any
        self._marks = {}          # id -> Mark (weakly: a Mark dies with its holder)
        self._drops = []
        self._next_mark = 1
        self._next_sync = 1
        self.syncs = 0
        self.rollbacks = 0
        self._t0 = time.monotonic()
        self._limit = timeout

    # -- the live run ------------------------------------------------------
    def _start(self):
        for f in ("save.dat", "chronicle.bin"):
            q = os.path.join(self._dir, f)
            if os.path.exists(q):
                os.remove(q)
        err = open(os.path.join(self._dir, "stderr"), "w")
        # Its own session, so one killpg takes every checkpoint with it.
        self._proc = subprocess.Popen(
            [BIN, "--seed", str(self.seed)] + self.island
            + ["--pipe", "--dev-where", "--dev-fullmap", "--events", DEV_FAST_FORWARD],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=err,
            cwd=self._dir, start_new_session=True, bufsize=0)
        err.close()

    def close(self):
        """End the live run: quit, read what is left, and kill the session
        whatever happened."""
        if self._proc is None:
            return
        try:
            self._proc.stdin.write(b"!quit\n")
            self._proc.stdin.close()
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                r, _, _ = select.select([self._proc.stdout], [], [], 1.0)
                if r and not os.read(self._proc.stdout.fileno(), 65536):
                    break
        except OSError:
            pass
        finally:
            try:
                os.killpg(self._proc.pid, signal.SIGKILL)
            except OSError:
                pass
            self._proc = None

    def _send(self, text):
        if self._proc is None:
            self._start()
        if self._drops:
            drops, self._drops = self._drops, []
            text = "".join("!drop %d\n" % d for d in drops
                           if d in self._marks) + text
            for d in drops:
                self._marks.pop(d, None)
        self._proc.stdin.write(text.encode())

    def _read_until(self, marker):
        """Lines up to `marker`, bounded in wall time: a harness that waits
        for ever on a game that stopped answering is the three-hour hang."""
        out = []
        fd = self._proc.stdout.fileno()
        deadline = time.monotonic() + SYNC_TIMEOUT
        while True:
            while b"\n" in self._buf:
                line, self._buf = self._buf.split(b"\n", 1)
                s = line.decode("utf-8", "replace")
                if s == marker or s.startswith(marker + " "):
                    return out
                out.append(s)
            left = deadline - time.monotonic()
            if left <= 0:
                raise Timeout("the game did not answer %r in %ds" % (marker, SYNC_TIMEOUT))
            r, _, _ = select.select([fd], [], [], left)
            if not r:
                continue
            chunk = os.read(fd, 1 << 16)
            if not chunk:
                raise Fallen("the game exited")
            self._buf += chunk

    def _sync(self):
        """Send what is unsent, and read the run up to now."""
        self.syncs += 1
        if self.syncs > MAX_SYNCS:
            raise Timeout("too many looks (%d): giving up" % self.syncs)
        if time.monotonic() - self._t0 > self._limit:
            raise Timeout("wall-clock limit (%ds)" % self._limit)
        text = "".join(g[0] + "\n" for g in self.segs[self._sent:])
        self._sent = len(self.segs)
        tag = "pipe: sync %d" % self._next_sync
        self._send(text + "!where\n!sync %d\n" % self._next_sync)
        self._next_sync += 1
        lines = self._read_until(tag)
        # The end block is the last thing before the sync; the frames' own
        # output comes before it.
        at = max((i for i, l in enumerate(lines) if l.startswith("dev: end tick")),
                 default=len(lines))
        for l in lines[:at]:
            if l.startswith("fullmap:"):
                m = re.match(r"fullmap:\s+(\d+) (.*)$", l)
                if m:
                    r = int(m.group(1))
                    for c, ch in enumerate(m.group(2)):
                        self._fullmap[(c, r)] = ch
                continue
            self._log.add(l)
            # THE GAME DROPS ITSELF TO 1X ON A CRITICAL SHOUT and
            # says so. The speed this harness believes is the last
            # segment's; corrected here, the next X count starts from the
            # truth instead of pressing past it.
            if l.startswith("speed: 1x") and self.segs:
                self.segs[-1] = self.segs[-1][:2] + (1,) + self.segs[-1][3:]
        self._st = State(self._log, Where(lines[at:]))
        self._last = self._st
        return self._st

    def add(self, seg, comment=None, speed=None, facing=None):
        self.segs.append((seg, comment,
                          self.speed if speed is None else speed,
                          self.facing if facing is None else facing,
                          self.seen_tick))
        self._st = None
        self._here = None

    @property
    def speed(self):
        return self.segs[-1][2] if self.segs else 1

    @property
    def facing(self):
        return self.segs[-1][3] if self.segs else START_FACING

    # AND SO DOES `seen_tick`, the third field of that shape: `react` set it
    # and no rollback put it back, so events in the ticks a discarded walk had
    # covered were treated as already answered when the replacement walk
    # covered them again -- a WAY_HOME_CLOSING raised there went unheeded.
    # It is stamped onto the last segment, so a rollback restores it.
    @property
    def seen_tick(self):
        return self.segs[-1][4] if self.segs else -1

    @seen_tick.setter
    def seen_tick(self, tick):
        if self.segs:
            self.segs[-1] = self.segs[-1][:4] + (tick,)

    def mark(self):
        """A checkpoint here, to roll back to."""
        st = self.run()
        if self._here is not None and not self._here.dead:
            return self._here
        m = Mark(self, self._next_mark, len(self.segs), self._log.sizes(), st)
        self._next_mark += 1
        self._send("!mark %d\n" % m.id)
        self._marks[m.id] = weakref.ref(m)
        self._here = m
        return m

    def rollback(self, m):
        """Back to checkpoint `m` -- but never past a need already seen to.
        `react` fetches food and water from inside a walk, and the callers
        that give up on that walk used to delete the meal along with it: the
        harness had fed him, noted it, and handed the game a script in which
        he never ate."""
        if self._kept is not None and self._kept.nsegs > m.nsegs:
            m = self._kept
        if m.dead:
            raise RuntimeError("rollback to a checkpoint that is gone (%d)" % m.id)
        if len(self.segs) == m.nsegs and self._sent == m.nsegs:
            if self._st is None:
                self._st = m.state
            self._here = m
            return
        self.rollbacks += 1
        keep = []
        for mid, ref in list(self._marks.items()):
            mk = ref()
            if mk is None or mk.dead:
                self._marks.pop(mid, None)
            elif mid < m.id:
                keep.append(mid)
            elif mid > m.id:
                mk.dead = True
                self._marks.pop(mid, None)
        self._send("!rollback %d %s\n" % (m.id, " ".join(str(k) for k in keep)))
        del self.segs[m.nsegs:]
        if self._endure_seg is not None and m.nsegs < self._endure_seg:
            self._endure_seg = None   # the dismissal went with the rollback
        self._cards = [c for c in self._cards if c[1] <= m.nsegs]
        self._sent = m.nsegs
        self._log.cut(m.sizes)
        self._st = m.state
        self._here = m

    def keep_need(self):
        """The rollback floor: a need just seen to stays seen to."""
        self._kept = self.mark()

    def script(self):
        return ",".join(g[0] for g in self.segs)

    def frames(self):
        return sum(frames_of(g[0]) for g in self.segs)

    def run(self, extra=None):
        """The run as it stands after every segment so far; with `extra`,
        after those frames too, which are then taken back."""
        if extra:
            m = self.mark()
            self.add(extra)
            st = self.run()
            self.rollback(m)
            return st
        if self._st is None:
            self._sync()
        # THE ENDURE CARD IS DISMISSED, OR THE RUN ENDS THERE. The
        # game opens it over play at the First Tide goal (the camp stands,
        # a spring tide survived, everyone found: day 4-5 in the soak
        # worlds), and a card takes only A or START. Until this the harness
        # knew the waking card and the FALL cards; every walk and speed
        # press after the goal went into the card, the leader stood where
        # he was, and hunger and thirst killed him a day and a half later.
        # That is the "all die before day 7" case. The card
        # ignores A for CARD_MIN_MS (600 ms, screens.c) after it opens, so
        # a wait goes first; CARD_WAIT is frames at the headless 16.75 ms.
        if self._endure_seg is None and self._st.lines("flow: ENDURE"):
            self.add("_*%d,A,_*2" % CARD_WAIT, "the ENDURE card: A")
            self._endure_seg = len(self.segs)
            self._sync()
        # AND THE CARDS SINCE: a death's card takes one A; the storm's takes
        # one to bring its lines up and one to turn it, and THE END the same.
        for key, press in (("flow: LEADER_LOST", 1), ("flow: COMPANION", 1),
                           ("flow: STORM", 4)):
            while len(self._st.lines(key)) > sum(1 for k, _ in self._cards if k == key):
                self.add(",".join(["_*%d,A,_*2" % CARD_WAIT] * press), key[6:] + " card: A")
                self._cards.append((key, len(self.segs)))
                self._sync()
        return self._st

    def last_tick(self):
        return self._last.tick if self._last is not None else -1

    def final(self):
        """The run as it ended, past any limit (the limits stop the playing,
        not the reading), and the process closed."""
        self._limit = float("inf")
        try:
            st = self.run()
        except (Timeout, Fallen, OSError):
            st = self._last
        self.close()
        return st

    def fullmap(self):
        """The island as worldgen made it: bands and props, water and fog
        aside. Printed once at the start of the live run."""
        if not self._fullmap:
            self.run()
        return self._fullmap

    def say(self, *a):
        if self.verbose:
            print(*a, file=sys.stderr)

    def trace(self, *a):
        """DEV TRACE (--trace): one line per decision, tick-stamped. It exists
        because "he never ate" is a silence, and a silence has to be made to
        say which branch it came out of."""
        if TRACE is None:
            return
        try:
            t = self.run().tick
        except Exception:
            t = -1
        print("trace: tick %s %s" % (t, " ".join(str(x) for x in a)), file=TRACE)
        TRACE.flush()

    def note(self, what, st=None):
        self.notes.append((what, (st or self.run()).tick))
        self.say("  %s" % what)

    # -- actions ---------------------------------------------------------
    def game_speed(self):
        """THE SPEED THE GAME IS AT, MEASURED: ticks passed over a probe of
        frames appended to the script and not kept. None if the clock did not
        move at all (a menu or a card is up)."""
        t0 = self.run().tick
        d = self.run(extra="_*%d" % PROBE_FRAMES).tick - t0
        if d <= 0:
            return None
        return 16 if d > PROBE_16X else (4 if d > PROBE_4X else 1)

    def set_speed(self, want):
        """X IS PRESSED, AND THEN THE GAME IS ASKED WHETHER IT TOOK.
        A critical shout holds the game for 1.5 s and DROPS every press made
        while it holds (`alerts_hold` in main.c), X included. The speed the
        harness had derived from its own script was then not the game's:
        on BRANSKAW the leader's own hunger alarm swallowed both X's of a
        16x -> 4x change at tick 15,470, every walk after it emitted 4x tokens
        into a 16x game, he overran and oscillated (eleven identical legs that
        never moved him), and `care`'s walk to food "did not converge" with
        hunger at 0. The record carries what the game says, not what was
        pressed. A press that did not take is pressed again after a wait,
        because the hold that dropped it is still up."""
        for tries in range(8):
            if tries:
                self.wait(HOLD_FRAMES // 2, "wait out the shout's hold")
            seq = []
            at = self.speed
            while at != want:
                seq.append("X,_*2")
                # THE CYCLE X NOW WALKS: 1 -> 2 -> 4 -> 16 -> 1. The
                # top step only exists because every run here carries
                # DEV_FAST_FORWARD; a player's own game stops at 4.
                if at < 2:
                    at = 2
                elif at < 4:
                    at = 4
                elif at < 16:
                    at = 16
                else:
                    at = 1
            if not seq:
                return
            self.add(",".join(seq), "speed %dx" % want, speed=want)
            got = self.game_speed()
            if got is None or got == want:
                return
            self.segs[-1] = self.segs[-1][:2] + (got,) + self.segs[-1][3:]
            self.trace("SPEED wanted %dx, the game is at %dx: pressing again"
                       % (want, got))
        raise RuntimeError("the game would not go to %dx" % want)

    def wait(self, frames, comment=None):
        self.add("_*%d" % frames, comment)

    def spend(self, ticks, comment=None):
        """A WAIT IN GAME TIME, NOT IN FRAMES. Seeing to a need waited
        a fixed number of FRAMES, and `live` plays at 16x: SLEEP's 1200 frames
        is 19,200 ticks, a day and a half in bed. It never showed while the
        rest of this harness was stealing his turn; the moment `care` could
        reach SLEEP, seed 7's leader lay down at tick 17,113 with thirst at
        57% and died of it without waking.

        AND THE CONVERSION WAS OUT BY A FACTOR OF THREE THE OTHER
        WAY. It divided ticks by the speed, but a frame is a THIRD of a tick
        batch -- `speed` ticks pass every three frames, not every one -- so
        every need was paid for in a third of the time it was meant to take:
        SLEEP's 5,600 ticks bought 1,866. Measured: 300 frames is 1,600 ticks
        at 16x, not 4,800."""
        frames = (ticks * FRAMES_PER_BATCH) // max(1, self.speed)
        self.wait(max(1, frames), comment)

    def sleep(self):
        """HE SLEEPS UNTIL SOMETHING WAKES HIM, AS A PLAYER LETS HIM.
        The hold was a fixed 5,600 ticks, and what used to cut it short was
        the hunger alarm dropping the game to 1x under a 16x wait. With one
        meal a day that alarm no longer comes in the night, nothing else
        ended the hold before the thirst alarm at 15,664, and the morning's
        flats trip went to day 3. A player lets him lie until the HUD shouts
        about a need or the light comes back, so this does the same off what
        the game shows: a NEED_LOW or NEED_FAILING alert printed since he lay
        down, or `dark` falling (the dawn). Dawn comes within a day of any
        lie-down, so the hold is bounded by one day."""
        st = self.run()
        told = sum(len(st.lines(a)) for a in NEED_ALERTS)
        ns = st.needs()
        dark = ns[-1]["dark"] if ns else -1
        day = ns[-1]["day"] if ns else -1
        until = st.tick + DAY_TICKS
        while st.tick < until:
            self.spend(SLEEP_LOOK_TICKS, "sleeping")
            st = self.run()
            if not st.alive:
                return
            if sum(len(st.lines(a)) for a in NEED_ALERTS) > told:
                self.trace("SLEEP woken by a need alarm at %d" % st.tick)
                return
            ns = st.needs()
            if not ns:
                continue
            if (0 <= ns[-1]["dark"] < dark) or (0 <= ns[-1]["day"] < day):
                self.trace("SLEEP woken at dawn at %d" % st.tick)
                return
            dark, day = ns[-1]["dark"], ns[-1]["day"]

    def at_play_speed(self):
        """HE DROPS OUT OF FAST-FORWARD TO WALK, WHICH IS WHAT 16x IS
        FOR. `live` cranks to 16x to pass idle time and then reacted, cared and
        drank from inside that -- so every walk the leader took to water, to
        food or away from the tide was played at four times the speed his
        marking trips were played at, and at 16x a tile costs him 78 ticks
        against 19 at 4x. Nothing chose that: it leaked out of the wait. The
        speed a walk is played at is the run's own speed, named once."""
        want = min(self.play_speed, WALK_SPEED_MAX)
        # AND HE COMES BACK UP AFTER A SHOUT. The game drops itself
        # to 1x on a critical shout (heard in `_sync`); a player presses X
        # again once he has answered it, and so does this. Without it every
        # walk after the leader's first low need ran at 1x on 4x tokens.
        if self.speed != want:
            self.set_speed(want)

    def turn(self, d):
        if d != self.facing:
            self.add("%s,_*3" % d, facing=d)

    def _holding(self):
        """Whether the last segment ends with a direction held: a press
        rolled on from one is never held back for a turn."""
        if not self.segs:
            return False
        last = self.segs[-1][0].split(",")[-1].split("*")[0]
        return any(b in DIRS for b in last.split("+"))

    def burning(self, st):
        """Tiles a fire burns on: the loose fire while it is lit, and the
        camp's hearth (one east of its centre) while that is."""
        out = []
        ns = st.needs()
        n = ns[-1] if ns else None
        if n is None:
            return out
        if n["fire"] >= 0:
            lit = st.lines("fire: lit at ")
            if lit:
                c, r = lit[-1].split()[3].split(",")
                out.append((int(c), int(r)))
        if n["hearth"] > 0:
            placed = st.lines("camp: placed at ")
            if placed:
                c, r = placed[-1].split()[3].split(",")
                out.append((int(c) + 1, int(r)))
        return out

    def _path(self, grid, src, goals, avoid_wet=True):
        dist = {src: 0}
        prev = {src: None}
        pq = [(0, src)]
        while pq:
            d, cur = heapq.heappop(pq)
            if cur in goals:
                path = []
                while cur != src:
                    path.append(cur)
                    cur = prev[cur]
                return list(reversed(path))
            if d > dist.get(cur, 1 << 30):
                continue
            for dx, dy in DIRS.values():
                nxt = (cur[0] + dx, cur[1] + dy)
                ch = grid.get(nxt, "#")
                if ch in BLOCKED:
                    continue
                cost = 1 + ((20 if ch == "w" else (2 if ch == "," else 0))
                            if avoid_wet else 0)
                nd = d + cost
                if nd < dist.get(nxt, 1 << 30):
                    dist[nxt] = nd
                    prev[nxt] = cur
                    heapq.heappush(pq, (nd, nxt))
        return None

    def _reach(self, grid, src):
        seen = {src}
        q = collections.deque([src])
        while q:
            cur = q.popleft()
            for dx, dy in DIRS.values():
                nxt = (cur[0] + dx, cur[1] + dy)
                if nxt in seen or grid.get(nxt, "#") in BLOCKED:
                    continue
                seen.add(nxt)
                q.append(nxt)
        return seen

    def step_ticks(self):
        """WHAT A DRY STEP COSTS HIM NOW, off the game's own `leader
        step` lines. It is SIM_MOVE_TICKS fresh and half again when a need is
        low (`SIM_NEED_SLOW_*`), and a hold charged at five ticks a tile
        against a seven-tick step drifted him off the end of every walk."""
        for l in reversed(self.run().lines("leader step: ")[-8:]):
            m = re.match(r"leader step: (\d+) ticks, begun on depth 0", l)
            if m and int(m.group(1)) < 2 * SIM_MOVE_TICKS:
                return int(m.group(1))
        return SIM_MOVE_TICKS

    def settle(self):
        """Hands off the pad for one wading step and a batch: long enough for
        a step under way to land."""
        speed = min(self.speed, WALK_SPEED_MAX)
        ticks = self.step_ticks() * WADE_MULT
        self.add("_*%d" % ((-(-ticks // speed) + 1) * FRAMES_PER_BATCH))

    def _emit(self, path, start, grid=None):
        """ONE TOKEN PER TILE, THE DIRECTION HELD FOR THE STEP'S OWN
        LENGTH -- which is what a thumb on a D-pad does and what this did not.

        IT TAPPED. `DIR,_*17` put one press every 18 frames, and a dry step
        takes 5 batches = 15 frames, so every tile in every script cost SIX
        batches where the leader wants FIVE: 20% on every step of every walk
        this project has ever measured. Measured on seed 7, the same 19 tiles:
        92.8 ticks a tile tapped against 77.7 held at 16x, 23.2 against 19.4
        at 4x, 5.7 against 4.8 at 1x.

        HELD, NOT TAPPED, AND THE PARSER MAKES IT ONE PRESS: plat_headless
        joins a button held in two consecutive steps into a single press, so a
        run of tiles in one direction is one continuous hold and a turn is the
        thumb rolling over. Measured equal to a single long hold at 1x, 4x and
        16x, and exactly one tile per token over 30 tiles and across turns.

        A TILE IS NO LONGER A WHOLE NUMBER OF FRAMES, AND THE FIX IS A
        RUNNING TOTAL RATHER THAN A ROUNDED PER-TILE COST. The leader walks on
        sim time now: a dry tile is 5 TICKS at every speed, which at 4x is 3.75
        frames. Rounding that per tile loses or doubles a step every fourth
        tile; charging each token the batches that carry the walk's running
        tick total to the step it owns does not. Verified: exactly one tile per
        token over a 30-tile walk and across turns, at 1x and 4x.

        WADING COSTS WHAT WADING COSTS. A step INTO standing water is
        SIM_WATER_MOVE_MULT times as long; held for a dry step's 15 frames the
        player would LET GO mid-step and the step would be cancelled, so he
        would stand in the shallows pressing and not moving. The printed map
        says which tile is wet, so the hold is charged for it."""
        steps = []
        at = start
        face = self.facing
        speed = min(self.speed, WALK_SPEED_MAX)
        dry = self.step_ticks()
        ticks = 0        # sim ticks the walk has been charged so far
        batches = 0      # batches already emitted for it
        for nxt in path:
            d = [k for k, v in DIRS.items() if v == (nxt[0] - at[0], nxt[1] - at[1])][0]
            wet = (grid or {}).get(nxt) == "w"
            # The step onto this tile is TAKEN at tick `ticks`, so the hold has
            # to reach that tick and stop short of the next one. Batches land
            # every `speed` ticks, so `ticks // speed + 1` of them is the least
            # that covers it -- and the running total is what keeps 3.75 frames
            # a tile from rounding into a lost or a doubled step.
            want = (ticks // speed) + 1
            steps.append("%s*%d" % (d, (want - batches) * FRAMES_PER_BATCH))
            batches = want
            ticks += dry * (WADE_MULT if wet else 1)
            face = d
            at = nxt
        return steps, face

    def walk(self, dst, face=None, tries=6, comment=None, leg=20, react=True,
             grid=None):
        """Walk to dst (or next to `face`, turned to it), a leg at a time,
        looking at the world again after each. Short legs while he is out on
        the flats, so an alarm is answered promptly.

        `grid`, when given, is pathed over where the printed window has no
        tile: the window is 49 tiles square around him, and a target past
        its edge used to read as rock, so the walk went to the nearest tile
        it could see and gave up there. The window still wins inside itself,
        because it carries the water and the full map does not."""
        leg_from = None    # where the last leg was pressed from
        for _ in range(tries * 4):
            # Every leg, not once per walk: a critical shout can drop
            # the game to 1x between legs, and a leg's tokens are cut for
            # the speed the game is at.
            self.at_play_speed()
            st = self.run()
            if not st.alive:
                raise Fallen("the leader died on the way")
            here = st.leader
            # A STEP STILL UNDER WAY IS NOT A STEP NOT TAKEN. At 4x a one-tile
            # leg is held one batch (4 ticks) against a 5-tick step, so he
            # still reads as where he was; pressed again, the two holds join
            # and carry him a tile past, and back, until the walk gives up
            # (seed 7 day 5: eight EATs in a row at the camp's door). When a
            # leg shows no progress, let the step land and look again.
            if leg_from is not None and here == leg_from:
                self.settle()
                st = self.run()
                if not st.alive:
                    raise Fallen("the leader died on the way")
                here = st.leader
            leg_from = None
            g = st.map
            if grid is not None:
                g = dict(grid)
                g.update(st.map)
            # A BURNING TILE IS NOT GROUND HE CAN STEP ON (the game refuses the
            # step), and the printed map does not draw it: the hearth beside
            # the camp's centre stood in the way into the camp.
            fires = [t for t in self.burning(st) if t != here and g.get(t) is not None]
            if fires:
                g = dict(g)
                for t in fires:
                    g[t] = "#"
            if face is not None:
                goals = {(face[0] + dx, face[1] + dy) for dx, dy in DIRS.values()}
                goals = {t for t in goals if g.get(t, "#") not in BLOCKED}
            else:
                goals = {dst}
            if here in goals:
                if face is not None:
                    d = [k for k, v in DIRS.items()
                         if v == (face[0] - here[0], face[1] - here[1])][0]
                    self.turn(d)
                # STOOD STILL BEFORE HE ACTS. He is often still
                # finishing a step when he reaches the goal, and a menu opened
                # then offered DRINK at the seep and took it two tiles past
                # it. Let go until any step under way is done, then look again:
                # a turn toward a tile he can stand on (a seep) steps him onto
                # it, which is arm's reach too.
                self.settle()
                st = self.run()
                if st.leader == here or st.leader == face:
                    return st
                continue
            path = self._path(g, here, goals)
            if path is None:
                tgt = face or dst
                reach = self._reach(g, here)
                best = min(reach, key=lambda t: abs(t[0] - tgt[0]) + abs(t[1] - tgt[1]))
                if best == here:
                    raise RuntimeError("stuck at %s toward %s" % (here, tgt))
                path = self._path(g, here, {best})
                if path is None:
                    raise RuntimeError("no path from %s toward %s" % (here, tgt))
            # FROM A STANDSTILL A PRESS HE IS NOT FACING ONLY TURNS HIM (the
            # game holds it back six frames), and a one-batch token is shorter
            # than that: the leg's first step was lost and the next direction,
            # rolled onto, went where the path never meant. Turn first.
            first = (path[0][0] - here[0], path[0][1] - here[1])
            d0 = [k for k, v in DIRS.items() if v == first][0]
            if not self._holding():
                self.turn(d0)
            # NOT `face`: that is the TILE this walk is aimed at, and the
            # emitter hands back a DIRECTION.
            steps, face_dir = self._emit(path[:leg], here, g)
            self.add(",".join(steps), comment, facing=face_dir)
            leg_from = here
            comment = None
            if react and self.react():
                raise Interrupted("an alarm, part-way to %s" % (face or dst,))
        raise RuntimeError("walk did not converge")

    def menu(self, want, open_seg="A,_*6"):
        """Open HERE and pick `want`. False (and undone) if it is not offered."""
        n0 = self.mark()
        # A MENU THIS PRESS OPENED, not the last one in the log: an A dropped
        # by a critical shout's hold opens nothing, and reading the previous
        # menu's line then pressed its DOWNs and A on the open map.
        had = len(self.run().lines("menu: "))
        self.add(open_seg)
        st = self.run()
        menus = st.lines("menu: ")[had:]
        if not menus:
            self.rollback(n0)
            self.trace("MENU want=%s at=%s -> NO MENU" % (want, st.leader))
            return False
        items = menus[-1].split(" ", 2)[2].rsplit(" (tick", 1)[0].split("/")
        if want in ("DROP", "PICK UP"):   # named by what: DROP WOOD, PICK UP REED
            want = next((i for i in items if i.startswith(want)), want)
        if want not in items:
            self.rollback(n0)
            self.trace("MENU want=%s at=%s offered=%s -> NOT OFFERED"
                       % (want, st.leader, "/".join(items)))
            return False
        self.trace("MENU want=%s at=%s offered=%s -> TAKEN"
                   % (want, st.leader, "/".join(items)))
        k = items.index(want)
        self.add(",".join(["DOWN,_*3"] * k + ["A,_*6"]),
                 "%s: %s" % (menus[-1].split()[1], want))
        return True

    def rally(self, who, tries=16):
        """A stranger goes about its day and stops only once he is in
        rally reach, so the approach is short walks at where it is NOW. The
        chase is bounded: `tries` looks, each at most four legs of six."""
        for _ in range(tries):
            st = self.run()
            if st.pawns[who]["joined"]:
                return True
            there = st.pawns[who]["pos"]
            if max(abs(there[0] - st.leader[0]), abs(there[1] - st.leader[1])) > RALLY_REACH:
                try:
                    # Over the full map: a stranger starts well past the
                    # window's edge, and the chase used to depend on it
                    # wandering in.
                    self.walk(None, face=there, tries=1, leg=6,
                              comment="to stranger %d" % who,
                              grid=self.fullmap())
                except RuntimeError:
                    pass   # it moved on, or is out of reach for now: look again
                continue
            n0 = self.mark()
            if self.menu("TALK"):
                st = self.run(extra="_*30")
                if any(("rally: pawn %d" % who) in l for l in st.lines("rally:")):
                    self.add("_*30", "rallied %d" % who)
                    return True
                self.rollback(n0)
            self.add("B,_*3,_*10")
        raise RuntimeError("could not rally %d" % who)

    def drag(self, dx, dy, verb):
        """Facing the anchor tile already: DESIGNATE, stretch the cursor by
        dx,dy, apply `verb`."""
        if not self.menu("MARK WORK"):
            return False
        moves = []
        for _ in range(abs(dx)):
            moves.append(("RIGHT" if dx > 0 else "LEFT") + ",_*2")
        for _ in range(abs(dy)):
            moves.append(("DOWN" if dy > 0 else "UP") + ",_*2")
        if moves:
            self.add(",".join(moves) + ",_*4")
        if not self.menu(verb):
            self.add("B,_*3,B,_*3")
            return False
        return True

    # -- heeding the alarms ----------------------------------------------
    def alarms(self, st):
        """Alarms raised since the last look that are the leader's business:
        his own way home closing or feet in the water, and any critical shout
        near enough to matter."""
        out = []
        # A COLONIST'S SHOUT REACHES THE PLAYER ONLY IF SOMEBODY HEARD
        # IT, and the event stream is the sim's truth, heard or not. The relay
        # says which were heard; the unheard ones this player never learns of.
        unheard = set()
        for l in st.lines("relay: "):
            m = re.match(r"relay: (\w+) tick (\d+) pawn (-?\d+) .* UNHEARD", l)
            if m:
                unheard.add((m.group(1), int(m.group(2)), int(m.group(3))))
        for e in st.events(self.seen_tick):
            if e["kind"] in self.ignore:
                continue
            if (e["kind"], e["tick"], e["pawn"]) in unheard:
                continue
            if e["kind"] in ALARM and (e["pawn"] == 0 or e["kind"] != "WAY_HOME_CLOSING"):
                out.append(e)
            elif e["kind"] == "WATER_AT_FEET" and e["pawn"] == 0 and e["other"] >= 1:
                out.append(e)
        return out

    def safe_ground(self, st, here):
        """The nearest tile the spring tides never reach, by the printed map
        first (it knows where the water is now) and the island otherwise."""
        goals = {t for t, ch in st.map.items() if ch == "."}
        if goals:
            path = self._path(st.map, here, goals)
            if path:
                return path
        g = self.fullmap()
        goals = {t for t, ch in g.items()
                 if ch == SAFE and abs(t[0] - here[0]) + abs(t[1] - here[1]) < 40}
        return self._path(g, here, goals) if goals else None

    def on_safe_ground(self, st):
        """THE GAME'S OWN ANSWER (`dev: status ... safe N`), because
        THE PRINTED MAP CANNOT GIVE ONE. `dev_map` draws the pawns and the
        props over the ground, so the leader's own tile always reads '@' and
        this was `'@' == '.'` -- false wherever he stood, on any island, in
        every run this harness has ever played. The cost was not a wrong walk:
        every alarm sent him on twelve legs of `home` that could not finish,
        `react` returned True, and `live` went round again without reaching
        `care`. The leader then died of hunger having never been offered
        food, with fifteen samphire in the store."""
        ss = st.status()
        if ss:
            return ss[-1]["safe"] != 0
        return st.map.get(st.leader, ",") == "."

    def react(self):
        """Look at what has happened since the last look and answer it.
        Returns True if it did something."""
        st = self.run()
        if not st.alive or st.lines("flow: FALL"):
            raise Fallen("the run ended")
        alarms = self.alarms(st)
        self.seen_tick = st.tick
        did = False
        # A FAILING NEED IS NOT ANSWERED BY HIGH GROUND. The answer to
        # thirst is somewhere else on the map, so a low thirst is fetched from
        # wherever he stands; hunger, warmth and rest are `care`'s, which
        # `live` reaches as soon as this returns False (see `alarms`).
        ns = st.needs()
        if ns and (ns[-1].get("t", 100) <= CARE_PCT) and \
                (ns[-1].get("seep") is not None):
            # AND A DRINK DOES NOT ABORT THE ERRAND HE WAS ON. `walk` treats a
            # True from here as an interruption and gives up on where it was
            # going; that is right for the tide and wrong for water, which is
            # a detour and not an emergency. Measured: with the drink counted
            # as an alarm, seed 7's opening lost its marking and its rally and
            # took 14,300 ticks. `walk` re-paths from wherever he now stands,
            # so falling through is all it takes.
            self.drink(ns[-1]["seep"])
            st = self.run()
            alarms = self.alarms(st)
        if alarms:
            self.trace("REACT alarms=%s at=%s ch=%r safe=%s"
                       % (",".join("%s/p%d@%d" % (a["kind"], a["pawn"], a["tick"])
                                   for a in alarms),
                          st.leader, st.map.get(st.leader), self.on_safe_ground(st)))
        if alarms and not self.on_safe_ground(st):
            kinds = sorted({a["kind"] for a in alarms})
            self.note("ALARM %s at %s: he heads for high ground"
                      % (",".join(kinds), st.leader), st)
            self.home(st)
            did = True
        return did

    def home(self, st=None, tries=12):
        """Walk him to ground the spring tides never reach. This is the whole
        point of the harness: it is what a player who ignored the shouts never did."""
        self.at_play_speed()
        for _ in range(tries):
            st = self.run()
            if not st.alive:
                raise Fallen("drowned on the way home")
            if self.on_safe_ground(st):
                return True
            path = self.safe_ground(st, st.leader)
            if not path:
                self.say("  no way home from %s" % (st.leader,))
                self.wait(40, "nowhere to go: wait for the ebb")
                continue
            # THE SAME TURN `walk` TAPS: from a standstill a press he
            # is not facing only turns him, so a leg's first step was lost.
            first = (path[0][0] - st.leader[0], path[0][1] - st.leader[1])
            d0 = [k for k, v in DIRS.items() if v == first][0]
            if not self._holding():
                self.turn(d0)
            steps, face_dir = self._emit(path[:8], st.leader, st.map)
            self.add(",".join(steps), "home, out of the water", facing=face_dir)
        ok = self.on_safe_ground(self.run())
        self.trace("HOME gave up=%s at=%s ch=%r"
                   % (not ok, self.run().leader, self.run().map.get(self.run().leader)))
        return ok

    def care(self, camp, low=CARE_PCT, force=False):
        """His own needs. At the camp he EATs (cooked) and SLEEPs, and is warmed
        by standing in it while its hearth burns; with no camp he eats raw at a
        stockpile, sleeps where he stands, and warms by standing at the fire."""
        st = self.run()
        ns = st.needs()
        ss = st.status()
        if not ns or not ss:
            return False
        n, s = ns[-1], ss[-1]
        if (camp is not None and s["camp"] != 2 and n["fire"] >= 0
                and n["fire_fuel"] < FIRE_FEED_BELOW
                and min(n["h"], n["w"], n["r"], n.get("t", 100)) > FIRE_TEND_UNLESS):
            if self.feed_fire(camp, n):
                st = self.run()
                ns, ss = st.needs(), st.status()
                if not ns or not ss:
                    return True
                n, s = ns[-1], ss[-1]
                if min(n["h"], n["w"], n["r"], n.get("t", 100)) > low and not force:
                    return True
        # THE NEEDIEST FIRST, WHICH IS WHAT THE SIM ITSELF DOES. A colonist's
        # `need_destination` takes "the neediest need with a place" and this
        # took a FIXED order: water, then hunger, then warmth, then rest. Every
        # one of those is wrong in the same way, and thirst made it fatal --
        # water came up every 0.45 of a day and its trip is the long one, so
        # `care` spent the run walking to the seep and returning True, and the
        # leader starved on the way. Measured on seed 27 four times over, the
        # same three notes and the same FALL_LEADER card at tick 28,009, with
        # fourteen food in the store: a fixed order is a priority nobody chose.
        jobs = [(n[k], v) for k, v in (("h", "EAT"), ("w", "WARM"), ("r", "SLEEP"))
                if n[k] <= low]
        if n.get("t", 100) <= low and n.get("seep") is not None:
            jobs.append((n["t"], "DRINK"))
        jobs.sort()
        want = [v for _, v in jobs]
        self.trace("CARE needs h=%d w=%d r=%d t=%d camp=%d want=%s food=%d chow=%s"
                   % (n["h"], n["w"], n["r"], n.get("t", -1), s["camp"],
                      ",".join(want), n["food"], n.get("chow")))
        if not want and not force:
            return False
        if s["camp"] != 2 or camp is None:
            # WARMTH DOES NOT WAIT ITS TURN. The loop
            # below picks ONE verb -- the neediest -- and returns the moment
            # it succeeds, so WARM only ever ran when it was strictly the
            # most critical of whatever was in `want` that call. Measured on
            # `way_home`: warmth sat under 55% for the 8,000-tick stretch
            # that fed the loose fire down to zero (tick 8,000 to 16,000),
            # and EAT, DRINK or SLEEP won every single one of the nine
            # `care()` calls landing in that window -- WARM never got a
            # turn, `menu("WARM")` was never even reached, and the fire went
            # out unfed with 17 wood sitting in the stockpile the whole
            # time. No colonist hauls wood to a loose fire (FEED FIRE is the
            # leader's own verb), so tending it has to run whenever
            # warmth is under the line, not only when warmth is the WINNER --
            # it is one cheap trip and it does not cost hunger or thirst
            # their own turn below.
            if "WARM" in want:
                if n["fire"] < 0:
                    if self.make_fire(camp, n):
                        return True
                elif n["fire_fuel"] < FIRE_FEED_BELOW:
                    if self.feed_fire(camp, n):
                        return True
            for verb in want:
                if verb == "DRINK":
                    if self.drink(n["seep"]):
                        return True
                elif verb == "EAT":
                    if self.eat_somewhere(camp, st, n):
                        return True
                    self.trace("CARE EAT failed (no camp)")
                elif verb == "WARM":
                    # WARMTH AT THE FIRE, WITH NO CAMP -- and with no
                    # verb: standing beside a lit fire is what warms him.
                    if n["fire"] < 0:
                        continue
                    if self.warm_by_fire(camp, st):
                        return True
                else:
                    n0 = self.mark()
                    if self.menu("SLEEP"):
                        self.note("SLEEP in the open", st)
                        self.sleep()
                        return True
                    self.rollback(n0)
            return False
        if "DRINK" in want and want[0] == "DRINK" and self.drink(n["seep"]):
            return True
        want = [v for v in want if v != "DRINK"]
        if not want:
            return False
        try:
            self.walk((camp[0], camp[1] - 1), comment="into the camp", react=False)
        except (RuntimeError, Interrupted) as e:
            self.trace("CARE walk into the camp failed: %s: %s" % (type(e).__name__, e))
            return False
        did = False
        for verb in want:
            if verb == "WARM":
                # No verb: standing in the camp while its hearth burns warms him.
                if n["hearth"] > 0:
                    self.note("WARM in the camp", st)
                    self.spend(NEED_TICKS["WARM"], "warming")
                    did = True
                continue
            n0 = self.mark()
            self.turn("DOWN")
            if self.menu(verb):
                self.note(verb, st)
                if verb == "SLEEP":
                    self.sleep()
                else:
                    self.spend(NEED_TICKS[verb], verb.lower())
                did = True
            else:
                self.rollback(n0)
        return did

    def eat_somewhere(self, camp, st, n):
        """Raw where he stands, else AT THE FOOD THE GAME POINTS AT.

        The game prints the nearest food he could eat on its own `dev: needs`
        line (`chow C,R`), exactly as it prints the nearest water. It did not
        before, and this walked to four guessed tiles beside the camp instead:
        when the stockpile was not where the guess said, the errand failed
        silently and the leader starved with food in the world. A harness that
        has to reconstruct where a thing is will reconstruct it wrongly."""
        # HE MAY ALREADY BE STANDING ON FOOD. Tried first because it costs no
        # walk, and a leader out on the flats with cockles at his feet should
        # not walk home to eat them.
        n0 = self.mark()
        if self.menu("EAT"):
            self.note("EAT where he stands", st)
            self.spend(NEED_TICKS["EAT"], "eating")
            self.keep_need()
            return True
        self.rollback(n0)
        if n.get("chow") is None:
            self.trace("EAT no chow tile")
            return False
        n0 = self.mark()
        try:
            self.walk(None, face=n["chow"], comment="to the food", react=False)
        except (RuntimeError, KeyError, Interrupted) as e:
            self.rollback(n0)
            self.trace("EAT walk to chow %s failed: %s: %s"
                       % (n["chow"], type(e).__name__, e))
            return False
        if self.menu("EAT"):
            self.note("EAT raw", st)
            self.spend(NEED_TICKS["EAT"], "eating")
            self.keep_need()
            return True
        # STANDING ON IT AND NOT OFFERED IT: lift it and eat from his hands
        # (C89a), which is what a person does with food at his feet.
        if self.menu("PICK UP") and self.menu("EAT"):
            self.note("EAT what he picked up", st)
            self.spend(NEED_TICKS["EAT"], "eating")
            self.keep_need()
            return True
        self.rollback(n0)
        self.trace("EAT reached chow %s and could not eat there" % (n["chow"],))
        return False

    def drink(self, at):
        """Walk to the seep and drink. The tile comes from the game's
        own `dev: needs` line, so the harness is reading what the colony can
        reach rather than guessing where water might be."""
        # `react=False`, AND IT IS NOT A SHORTCUT. `react()` calls this, and
        # `walk(react=True)` calls `react()`: a thirst trip that reacted would
        # re-enter itself for as long as thirst stayed low, which is a harness
        # that walks to the water for ever and never plays. The trip IS the
        # reaction, and `_drinking` stops the other direction of the same loop.
        if self._drinking:
            return False
        n0 = self.mark()
        self._drinking = True
        try:
            self.walk(None, face=at, comment="to the water", react=False)
        except (RuntimeError, KeyError, Interrupted):
            self.rollback(n0)
            return False
        finally:
            self._drinking = False
        if self.menu("DRINK"):
            self.note("DRINK", self.run())
            self.spend(NEED_TICKS["DRINK"], "drinking")
            self.keep_need()
            return True
        self.rollback(n0)
        return False

    def picked_up(self, since=0):
        """What the PICK UP after `since` earlier ones lifted (`leader:
        PICKED UP WOOD at ...`), or None if it lifted nothing."""
        got = self.run().lines("leader: PICKED UP ")
        return got[-1].split()[3] if len(got) > since else None

    def lit_fire(self, since=0):
        """IS THERE A FIRE? `menu("LIGHT FIRE")` only says the verb
        was OFFERED and pressed; the sim refuses it when he is not holding
        wood, and says so on the screen and nowhere in the log. Taking the
        press for the fire once cost a run its whole second half: `make_fire`
        returned True on a refusal, `live` took that as a turn spent and went
        round again, and the leader -- who was starving -- was sent back for
        firewood instead of food until he died. `dev: needs` reads `fire -1/0`
        on every line of that run."""
        return len(self.run().lines("fire: lit ")) > since

    def fetch_wood(self, n):
        """WOOD OFF WHATEVER TILE THE GAME NAMES, not a
        guessed offset from the camp. `make_fire` and `feed_fire` used to walk
        a fixed set of candidate tiles (`camp[0]+dx, camp[1]+2`) looking for
        the stockpile, which is the defect already fixed for
        food: a harness that reconstructs where a thing is will reconstruct
        it wrongly, and it did, almost always -- `leader: PICKED UP WOOD`
        never appears in two of three runs. `dev: needs` now
        reads `wood C,R` the way it already reads `chow C,R` and `seep`, off
        `sim_nearest_wood` (src/sim/sim.c), which no sim rule reads."""
        if (n is None) or (n.get("wood") is None):
            self.trace("WOOD no wood tile")
            return False
        n0 = self.mark()
        try:
            self.walk(None, face=n["wood"], comment="to the wood", react=False)
        except (RuntimeError, KeyError, Interrupted) as e:
            self.rollback(n0)
            self.trace("WOOD walk to %s failed: %s: %s" % (n["wood"], type(e).__name__, e))
            return False
        # PICK UP LIFTS WHAT LIES UPPERMOST, and on a stockpile that is often
        # stone: he sets it down at his feet and reaches again, as a person
        # moves the stone to get at the wood under it.
        for _ in range(3):
            had = len(self.run().lines("leader: PICKED UP "))
            if not self.menu("PICK UP"):
                break
            got = self.picked_up(had)
            if got == "WOOD":
                return True
            if got is None or not self.menu("DROP"):
                break
        self.rollback(n0)
        return False

    def make_fire(self, camp, n=None):
        """A FIRE ON THE FIRST EVENING. Wood off the stockpile, carried
        to the ground beside the camp site, and lit. It is three wood and one
        walk, which is what "a fire is the baseline" has to cost if it is to be
        the thing that keeps a slow colony alive."""
        n0 = self.mark()
        # HIS OWN HANDS FIRST (his yield goes into them and nothing hauls
        # for him), then the tile the game names. A leader who has just felled
        # a tree is holding the wood a fire wants. A pile of one or two is
        # not a fire: he goes on to the next the game names.
        for _ in range(3):
            if self.run().carry >= 3:
                break
            if not self.fetch_wood(n):
                break
            self.spend(210, "for the game to name the next pile")
            ns = self.run().needs()
            n = ns[-1] if ns else n
        if self.run().carry < 3:
            self.rollback(n0)
            return False
        if self.light_near(camp):
            return True
        self.rollback(n0)
        return False

    def light_near(self, camp):
        """Light the fire on open ground beside the camp. `camp[0] + 2` was
        the only place ever tried, and where that tile was rock (seed 3) the
        game refused every fire he carried wood to."""
        st = self.run()
        ring = [(camp[0] + dc, camp[1] + dr) for dc in (-2, -1, 0, 1, 2)
                for dr in (-2, -1, 0, 1, 2) if max(abs(dc), abs(dr)) == 2]
        ring = [t for t in ring if st.map.get(t) in (".", ",")] or \
            [(camp[0] + 2, camp[1])]
        ring.sort(key=lambda t: (t != (camp[0] + 2, camp[1]),
                                 abs(t[0] - st.leader[0]) + abs(t[1] - st.leader[1])))
        for at in ring[:3]:
            m = self.mark()
            try:
                self.walk(None, face=at, comment="the fire's place", react=False)
            except (RuntimeError, KeyError, Interrupted):
                self.rollback(m)
                continue
            had = len(self.run().lines("fire: lit "))
            if self.menu("LIGHT FIRE") and self.lit_fire(had):
                self.note("LIGHT FIRE", self.run())
                return True
            self.rollback(m)
        return False

    def fire_at(self, camp):
        """The tile the game lit, else where `make_fire` aims; None with neither."""
        lit = self.run().lines("fire: lit at ")
        if lit:
            c, r = lit[-1].split()[3].split(",")
            return (int(c), int(r))
        return None if camp is None else (camp[0] + 2, camp[1])

    def warm_by_fire(self, camp, st):
        """Warmth has no verb: he walks to stand beside the lit fire and stays."""
        at = self.fire_at(camp)
        if at is None:
            return False
        n0 = self.mark()
        try:
            self.walk(None, face=at, comment="to the fire, to warm", react=False)
        except (RuntimeError, KeyError, Interrupted):
            self.rollback(n0)
            return False
        self.note("WARM beside the fire", st)
        self.spend(NEED_TICKS["WARM"], "warming")
        return True

    def feed_fire(self, camp, n=None):
        """MORE WOOD ON THE FIRE, FROM HIS OWN HANDS. A colonist also
        keeps it fed now; this is the player doing it himself. Same fetch as
        `make_fire`, to the same tile it always lights on (`camp[0] + 2,
        camp[1]`), but cheaper: a single load is plenty, where lighting one
        wants three, and there is no fresh tile to check."""
        if camp is None:
            return False
        self.trace("FEED fuel=%d carry=%d wood=%s" % (n["fire_fuel"], self.run().carry, n.get("wood")))
        n0 = self.mark()
        if self.run().carry < 1:
            self.fetch_wood(n)
        if self.run().carry < 1:
            self.rollback(n0)
            return False
        # THE TILE THE GAME LIT, not the one we aimed at: FEED FIRE is
        # offered only facing the fire itself (menus.c).
        at = self.fire_at(camp)
        try:
            self.walk(None, face=at,
                      comment="the fire, to feed it", react=False)
        except (RuntimeError, KeyError, Interrupted):
            self.rollback(n0)
            return False
        if self.menu("FEED FIRE"):
            self.note("FEED FIRE", self.run())
            return True
        self.rollback(n0)
        return False

    def deliver(self, camp):
        """What he is carrying goes to the camp, or to the stockpile."""
        if self.run().carry == 0 or camp is None:
            return False
        for face, where in (((camp[0], camp[1]), "the camp"),
                            ((camp[0], camp[1] + 2), "the stockpile")):
            n0 = self.mark()
            try:
                self.walk(None, face=face, comment="carrying, to %s" % where,
                          react=False)
            except (RuntimeError, Fallen, Interrupted):
                self.rollback(n0)
                continue
            if self.menu("DELIVER"):
                self.note("DELIVER to %s" % where)
                self.wait(6)
                return True
            if self.menu("DROP"):
                self.note("DROP by %s" % where)
                self.wait(6)
                return True
            self.rollback(n0)
        return False

    def write(self, path, header=""):
        with open(path, "w") as f:
            f.write(header)
            for s, c, _, _, _ in self.segs:
                if c:
                    f.write("# %s\n" % c)
                f.write(s + "\n")


# ---------------------------------------------------------------- the playing


QUADS = [(6, 6), (-6, 6), (6, -6), (-6, -6), (4, 4), (-4, 4), (4, -4), (-4, -4)]


def mark(p, near, kind, want, covered, reach=None, use_fullmap=False):
    """Mark about `want` targets of one kind near `near`, a box at a time."""
    got = 0
    for _ in range(4):
        st = p.run()
        g = p.fullmap() if use_fullmap else st.map
        tg = [t for t, ch in g.items() if ch == CHARS[kind] and t not in covered]
        if reach is not None:
            tg = [t for t in tg if abs(t[0] - near[0]) + abs(t[1] - near[1]) <= reach]
        if not tg:
            return got
        tg.sort(key=lambda t: abs(t[0] - near[0]) + abs(t[1] - near[1]))
        t0 = tg[0]
        try:
            p.walk(None, face=t0, comment="%s at %d,%d" % (kind, t0[0], t0[1]), leg=8)
        except Interrupted:
            raise
        except (RuntimeError, KeyError):
            covered.add(t0)
            continue

        def box(q):
            return [t for t in tg if min(0, q[0]) <= t[0] - t0[0] <= max(0, q[0])
                    and min(0, q[1]) <= t[1] - t0[1] <= max(0, q[1])]

        best = max(QUADS, key=lambda q: (len(box(q)), -abs(q[0])))
        n0 = p.mark()
        if p.drag(best[0], best[1], kind):
            covered.update(box(best))
            got += len(box(best))
        else:
            p.rollback(n0)
            p.add("B,_*3,B,_*3")
            covered.add(t0)
        if got >= want:
            break
    return got


def toward(p, kind, tries=5, near=None):
    """Walk out until targets of `kind` are within sight, the nearest first
    (to him, or to `near`)."""
    g = p.fullmap()
    tg = [t for t, ch in g.items() if ch == CHARS[kind]]
    if not tg:
        return None
    here = p.run().leader
    at = near if near is not None else here
    tg.sort(key=lambda t: abs(t[0] - at[0]) + abs(t[1] - at[1]))
    tried = []
    for target in tg:
        if any(abs(target[0] - u[0]) + abs(target[1] - u[1]) < 8 for u in tried):
            continue
        tried.append(target)
        if len(tried) > tries:
            break
        n0 = p.mark()
        try:
            for _ in range(10):
                here = p.run().leader
                if abs(target[0] - here[0]) <= 6 and abs(target[1] - here[1]) <= 6:
                    return target
                p.walk(None, face=target, leg=6,
                       comment="out toward %d,%d" % target)
        except Interrupted:
            raise
        except (RuntimeError, KeyError):
            p.rollback(n0)
            continue
    return None


def on_the_ebb(p, waits=40):
    """Set out as the tide turns, not into a flood: wait for the next
    TIDE_TURNING, which is heard everywhere."""
    base = p.run().tick
    for _ in range(waits):
        st = p.run()
        if any(e["kind"] == "TIDE_TURNING" for e in st.events(base)):
            return True
        p.wait(40, "wait for the tide to turn before going out")
    return False


def flats_trip(p, camp, covered, kinds=("DIG", "RAKE", "GATHER", "CUT")):
    """Out on the ebb, mark what is wanted, carry home what he digs, and heed
    the way home closing on the way."""
    mark_colony_work(p, camp, covered)
    on_the_ebb(p)
    marked = 0
    try:
        for kind in kinds:
            t = toward(p, kind)
            if t is None:
                continue
            marked += mark(p, t, kind, 6, covered[kind], reach=14, use_fullmap=True)
            if p.react():
                break
    except Interrupted:
        p.note("the trip is cut short: the way home is closing")
    except RuntimeError as e:
        p.say("trip:", e)
    p.home()
    try:
        p.walk(None, face=(camp[0], camp[1] - 2), comment="back to the camp", leg=12)
    except (RuntimeError, Interrupted):
        pass   # an alarm on the way back has already been answered by `react`
    p.deliver(camp)
    return marked


def camp_sites(st, home):
    """Where to put the camp, nearest first.

    TWO PLAYERS, AND THE DIFFERENCE IS WHAT THE SECOND ONE CANNOT SEE.
    The default reads the printed band of every tile and will only stand on
    `.` -- band 8+, ground no spring tide reaches -- which is a player holding
    a survey. The map does not state height, so that player does not exist,
    and the difference matters: safe ground is what the
    COLONY has watched, and a colony that has watched nothing refuses nothing.
    `--camp-low` (`camp_sites_low`, below) is the honest half: the lowest open
    3x3 within a walk of home, offered to the game, which accepts or refuses on
    the colony's own belief. It is the player who camps by the water because
    the water looks a long way off.

    AND THEY COME FROM THE GAME, NOT OFF THE PRINTED MAP. That map is
    a window around the leader, so the sites this chose -- and with them the
    colony's whole food supply -- turned on where the camera happened to be.
    `dev: campsite` lists the nearest sites to the landing over the whole
    island, on the same terms (dry 3x3 no spring reaches, ground below for the
    stockpile, and the game's own check), printed once at the start."""
    out = []
    for l in st.lines("dev: campsite "):
        m = re.match(r"dev: campsite (\d+),(\d+) dist (\d+)", l)
        if m:
            out.append((int(m.group(1)), int(m.group(2))))
    return out


def camp_sites_low(g, home):
    """THE TRAP THE COLONY'S BELIEF OPENS, AIMED AT ON PURPOSE: the lowest open 3x3 within a
    walk of home with at least one cell the SPRING tides reach.

    `tide_bands` is 8 at every site this generator makes, so a cell
    below band 8 is one a spring covers and nothing else does. Ground like that
    is dry through every neap and every ordinary high: it is exactly where a
    person who has worked the shore for a day and never seen a spring would
    happily camp, because the water has not once come near it.

    THE HARNESS AIMS THE EXPERIMENT; THE GAME DECIDES. Reading the island's
    bands here is an instrument reading, not a player's knowledge -- what is
    under test is whether `sim_camp_check` lets the camp stand, and that
    question is answered by the colony's own watched mark and nothing else."""
    cands = []
    for (c, r), ch in g.items():
        cells = [g.get((c + dc, r + dr), "#")
                 for dc in (-1, 0, 1) for dr in (-1, 0, 1)]

        if g.get((c, r + 2), "#") in BLOCKED:
            continue
        if any((x in BLOCKED) or not (x == SAFE or x.isdigit()) for x in cells):
            continue
        bands = [8 if x == SAFE else int(x) for x in cells]
        if min(bands) > 7:                  # nothing here for a spring to take
            continue
        d = abs(c - home[0]) + abs(r - home[1])
        if d > 40:                          # he has to be able to walk there
            continue
        # HIGHEST such ground first, which is both the nearest to home and the
        # most tempting: the very edge of the dry shelf, where only the top of
        # a spring reaches. Deeper sites exist and are a walk across the flats
        # that the way-home shout interrupts, which is the tide doing its job.
        cands.append((8 - min(bands), d, (c, r)))
    cands.sort()
    return [c for _, _, c in cands]


def first_fire(p, camp, trees):
    """The colony's first fire: he fells one of the trees he has just
    marked, and the wood goes straight from his hands onto the ground beside
    the camp. `SIM_CHOP_YIELD` is 3 and `SIM_FIRE_LIGHT_WOOD` is 3, so one
    tree is exactly one fire -- which is the price of a first fire.

    ANY TREE STILL STANDING, not only the marked ones: where trees are few the
    colonists have felled every marked one by the time he comes for it, and
    he walked to four stumps and lit nothing (seeds 3 and 5)."""
    # FROM THE SITE, so the live map he reads is the one around it.
    try:
        p.walk(None, face=(camp[0], camp[1] - 2), comment="to the site, to look for a tree",
               react=False)
    except (RuntimeError, KeyError, Interrupted):
        pass
    seen = p.run().map
    standing = {t for t, ch in seen.items() if ch == "T"}
    trees = standing | {t for t in trees if seen.get(t, "T") == "T"}
    # AND THE ISLAND'S TREES PAST THE WINDOW: with the camp now last,
    # the colonists have often felled every tree near the site before he
    # comes for one. Worldgen's map, less what the live map shows is gone.
    trees |= {t for t, ch in p.fullmap().items() if ch == "T" and seen.get(t, "T") == "T"
              and abs(t[0] - camp[0]) + abs(t[1] - camp[1]) <= 30}
    p.trace("FIRE first: %d trees in view or marked, he is at %s" % (len(trees), p.run().leader))
    for tree in sorted(trees, key=lambda t: abs(t[0] - camp[0]) + abs(t[1] - camp[1]))[:6]:
        n0 = p.mark()
        try:
            p.walk(None, face=tree, comment="a tree, for the fire", react=False)
        except (RuntimeError, KeyError, Interrupted):
            p.rollback(n0)
            continue
        ch = p.run().map.get(tree, "T")
        if ch != "T" and ch != "@" and not ch.isdigit():   # felled before he got there
            p.trace("FIRE tree %s is gone (%r)" % (tree, ch))
            p.rollback(n0)
            continue
        if not p.menu("CHOP"):
            p.rollback(n0)
            continue
        # THE WORK RUNS ON SIM TIME, SO THE WAIT FOR IT DOES TOO. This
        # was 700 FRAMES: 233 ticks at 1x -- half a tree -- and 3,733 at 16x,
        # a third of a day standing over a tree that was felled in 480.
        p.spend(CHOP_TICKS + (CHOP_TICKS // 4), "felling it")
        # A CRITICAL SHOUT MID-FELL DROPS THE GAME TO 1X, and the
        # wait above was counted at the speed it started at: stand over the
        # tree a little longer before calling it lost.
        for _ in range(3):
            if p.run().carry >= 3:
                break
            p.spend(CHOP_TICKS // 2, "still felling it")
        if p.run().carry < 3:
            p.rollback(n0)
            continue
        if p.light_near(camp):
            return True
        p.rollback(n0)
    return False


# THE CAMP IS GATED: BUILD CAMP is not offered until the colony
# has produced its first wood, stone, clay and reed, lit a fire, rallied
# everyone on the island and watched one high water. The harness reads each
# off what the game prints: the FIRST_* and FIRE_LIT events, `joined` on every
# `dev: end` pawn, and `mark` on `dev: tide`.
GATE_FIRSTS = ("FIRST_WOOD", "FIRST_STONE", "FIRST_CLAY", "FIRST_REED", "FIRE_LIT")
GATE_FLATS = {"FIRST_CLAY": "DIG", "FIRST_REED": "CUT"}
GATE_TRIPS = 4             # TUNE (harness): flats trips for the first clay and reed
GATE_TRIP_EVERY = 3000     # TUNE (harness): ticks a trip's marks get before another
DAY_TICKS = 12000          # SIM_DAY_TICKS, world-scoped; day tick 0 is dawn
GATE_NIGHT_CARE = 80       # TUNE (harness): by night he tops up any need under this
GATE_DARK_AT = 5800        # TUNE (harness): SIM_SUNSET_TICK less the walk home
# TUNE (harness): what each job of his own takes, walk included, in ticks.
GATE_WORK_TICKS = {"QUARRY": 800, "CHOP": 800, "DIG": 1000, "CUT": 600}
GATE_EBB_FRESH = 3000      # TUNE (harness): ticks after the turn the water is still falling
# THE EVENING, AS A PLAYER SPENDS IT. The sim's own clock: sunset,
# when the colony lies down, and when it is let up (sim.h).
SUNSET_AT = 6000           # SIM_SUNSET_TICK
BED_AT = 7650              # SIM_SLEEP_TICK
WAKE_AT = 10950            # SIM_WAKE_TICK
OFFER_PCT = 80             # SIM_NEED_OFFER: SLEEP is not offered above this
BED_TOPUP = 60             # TUNE (harness): hunger or thirst seen to before bed
BED_TRIES = 3              # TUNE (harness): goes to bed at most this often a night
NIGHT_WORK_REST = 40       # TUNE (harness): rest, and every need, at or over this to work an evening
NIGHT_WORK_REACH = 20      # TUNE (harness): marked work this near the camp
NIGHT_WORK_TICKS = 1600    # TUNE (harness): one evening's work, at most: a tree at 6/16 is 1,280
NIGHT_WORK_UNTIL = 9000    # TUNE (harness): an evening's work starts before this
MOON_WORK_MIN = 50         # SIM_MOON_WORK_MIN: the moon he can work by
FIRE_R = 2                 # SIM_FIRE_R: beside the fire
COLONY_WORK_MIN = 4        # TUNE (harness): marked trees left that keep the colony busy
COLONY_WORK_REACH = 20     # TUNE (harness): ... this near the camp
COLONY_WOOD_ENOUGH = 24    # TUNE (harness): stock wood past the camp's and two days' hearth
GATE_RALLIES = 3           # TUNE (harness): chases per stranger before the camp
GATE_BY = 40000            # TUNE (harness): the tick it stops waiting for the gate


def daylight(st, kind):
    """Early enough in the day to begin a job of `kind` and see it done
    before dark."""
    return (st.tick % DAY_TICKS) + GATE_WORK_TICKS[kind] < GATE_DARK_AT


def gate_missing(st):
    """What the camp's gate still waits on, in the game's own words: a FIRST_*
    or FIRE_LIT not yet heard, RALLY while anyone is unjoined, TIDE until the
    colony has a mark."""
    kinds = {e["kind"] for e in st.events()}
    out = [k for k in GATE_FIRSTS if k not in kinds]
    if any(not pw["joined"] for pw in st.pawns.values()):
        out.append("RALLY")
    td = st.tide()
    if not td or td[-1]["mark"] <= 0:
        out.append("TIDE")
    return out


def work_one(p, kind, near, first, covered=(), reach=30):
    """He does one job of `kind` himself, the nearest to `near` -- marked ones
    last, since a colonist may hold one -- and stands over it until the game
    says the colony's `first` came of it. A job the game did not give him
    (held, out of reach, the dark) shows as no job on his `dev: end` line."""
    # HANDS EMPTY FIRST: his yield goes into them, and a man holding
    # stone does not dig clay into them.
    if p.run().carry > 0:
        n0 = p.mark()
        if not p.menu("DROP"):
            p.rollback(n0)
    g = p.fullmap()
    tg = [t for t, ch in g.items() if ch == CHARS[kind]
          and abs(t[0] - near[0]) + abs(t[1] - near[1]) <= reach]
    tg.sort(key=lambda t: (t in covered, abs(t[0] - near[0]) + abs(t[1] - near[1])))
    for t in tg[:4]:
        n0 = p.mark()
        try:
            p.walk(None, face=t, comment="%s at %d,%d, himself" % (kind, t[0], t[1]))
        except Interrupted:
            raise   # the alarm has been answered; the work can wait
        except (RuntimeError, KeyError):
            p.rollback(n0)
            continue
        if not p.menu(kind) or p.run(extra="_*6").pawns[0]["job"] < 0:
            p.rollback(n0)
            continue
        for _ in range(8):
            p.spend(200, "working it")
            if any(e["kind"] == first for e in p.run().events()):
                return True
        p.rollback(n0)
    return False


def gate_trip(p, anchor, covered, firsts):
    """Out on the ebb for the colony's first clay and reed: he marks a few for
    the colonists, as `flats_trip` does, and works one of each himself, so
    the camp does not wait on whoever is free. Home on the way-home shout.

    STRAIGHT OUT IF THE WATER HAS ONLY JUST TURNED: `on_the_ebb` waits for the
    NEXT turn, which from early in an ebb is a whole tide away."""
    mark_colony_work(p, anchor, covered)
    st = p.run()
    turns = [e["tick"] for e in st.events() if e["kind"] == "TIDE_TURNING"]
    if not turns or st.tick - turns[-1] > GATE_EBB_FRESH:
        on_the_ebb(p)
    try:
        for first in firsts:
            kind = GATE_FLATS[first]
            # THE BEDS NEAREST THE SITE, not nearest wherever the water or the
            # food has taken him: the colonists work them from there.
            t = toward(p, kind, near=anchor)
            if t is None:
                continue
            mark(p, t, kind, 6, covered[kind], reach=14, use_fullmap=True)
            if p.react():
                break
            if daylight(p.run(), kind):
                work_one(p, kind, p.run().leader, first, covered[kind], reach=14)
    except Interrupted:
        p.note("the trip is cut short: the way home is closing")
    except RuntimeError as e:
        p.say("gate trip:", e)
    p.home()
    try:
        p.walk(None, face=(anchor[0], anchor[1] - 2), comment="back to the camp site", leg=12)
    except (RuntimeError, Interrupted):
        pass
    p.deliver(anchor)


def gate_sites(st, near):
    """`dev: gatesite`: the sites the game would take once its gate opened,
    judged against the colony's mark -- the last batch, nearest `near` first."""
    out = []
    for l in st.lines("dev: gate"):
        if l.startswith("dev: gate open "):
            out = []
        m = re.match(r"dev: gatesite (\d+),(\d+) dist", l)
        if m:
            out.append((int(m.group(1)), int(m.group(2))))
    out.sort(key=lambda t: abs(t[0] - near[0]) + abs(t[1] - near[1]))
    return out


def place_camp(p, sites, near=None):
    """BUILD CAMP at the first site the game offers it on and accepts. With
    `near`, the game's own list is read again before each try: a spring seen
    on the walk raises what the colony believes safe, and seed 13 spent all 20
    tries on sites that had stopped being offered."""
    tried = set()
    for _ in range(20):
        fresh = gate_sites(p.run(), near) if near is not None else []
        site = next((s for s in sites[:1] + fresh + sites[1:] if s not in tried), None)
        if site is None:
            return None
        tried.add(site)
        n0 = p.mark()
        try:
            p.walk(None, face=site, comment="the camp site")
        except (RuntimeError, Interrupted):
            p.rollback(n0)
            continue
        if p.menu("BUILD CAMP") and p.run().lines("camp: placed"):
            return site
        p.rollback(n0)
    return None


def await_gate(p, anchor, covered, order, speed, ticks, trips=0, last_trip=None):
    """Live as `live` does -- needs first, the fire lit and fed -- and
    do whatever the gate still waits on, until it opens, GATE_BY, or the end
    of the run."""
    if last_trip is None:
        last_trip = -GATE_TRIP_EVERY
    chased = collections.Counter()
    solo = collections.Counter()
    stuck = 0
    was = -1
    while True:
        st = p.run()
        missing = gate_missing(st)
        p.trace("GATE waits on %s" % (",".join(missing) or "nothing"))
        if not missing:
            return True
        if st.tick >= min(GATE_BY, ticks):
            p.note("the camp's gate never opened: waiting on %s" % ",".join(missing))
            return False
        stuck = (stuck + 1) if (st.tick <= was) else 0
        was = st.tick
        if stuck > 20:
            p.note("the clock stopped advancing: giving up on the gate")
            return False
        p.set_speed(16)
        p.wait(60, "16x")
        if p.react():
            continue
        st = p.run()
        n = st.needs()[-1] if st.needs() else None
        if n and min(n["h"], n["w"], n["r"], n["t"]) <= CARE_PCT:
            if p.care(anchor):
                continue
        # THE NIGHT IS FOR SLEEP, SO THE DAY IS FOR THE WORK: every job the
        # gate waits on is closed in the dark, and a leader who sleeps when
        # his rest runs low sleeps through the mornings.
        # Sleep first, so he wakes at dawn; what else is low comes after.
        if n and (st.tick % DAY_TICKS) >= GATE_DARK_AT and \
                min(n["h"], n["w"], n["r"], n["t"]) <= GATE_NIGHT_CARE:
            if n["r"] <= GATE_NIGHT_CARE and min(n["h"], n["t"]) > CARE_PCT:
                n0 = p.mark()
                if p.menu("SLEEP"):
                    p.note("SLEEP for the night", st)
                    p.sleep()
                    continue
                p.rollback(n0)
            if p.care(anchor, low=GATE_NIGHT_CARE):
                continue
        if evening(p, anchor, covered, st, n, speed):
            continue
        if n is not None:
            if n["fire"] < 0:
                if p.make_fire(anchor, n):
                    continue
                # NO PILE OF THREE TO LIFT: he fells a tree for it, by day.
                if "FIRE_LIT" in missing and daylight(st, "CHOP") and solo["FIRE"] < 3:
                    solo["FIRE"] += 1
                    try:
                        if first_fire(p, anchor, covered["CHOP"]):
                            continue
                    except (RuntimeError, KeyError, Interrupted):
                        pass
            elif n["fire_fuel"] < FIRE_FEED_BELOW:
                if p.feed_fire(anchor, n):
                    continue
        if "RALLY" in missing:
            left = [k for k in order if not st.pawns.get(k, {}).get("joined", 1)
                    and st.pawns[k]["alive"] and chased[k] < GATE_RALLIES]
            if left:
                who = left[0]
                chased[who] += 1
                p.set_speed(speed)
                p.note("the camp waits on everyone: going to find %d" % who)
                try:
                    p.rally(who)
                except (RuntimeError, Interrupted) as e:
                    p.say("rally %d: %s" % (who, e))
                continue
        # The rock and the trees are near: he works one himself rather than
        # wait on colonists who have the food and the flats to see to. BY DAY
        # ONLY: the dark refuses the work.
        for first, kind in (("FIRST_STONE", "QUARRY"), ("FIRST_WOOD", "CHOP")):
            if first in missing and solo[kind] < 3 and daylight(st, kind):
                solo[kind] += 1
                p.set_speed(speed)
                try:
                    if work_one(p, kind, anchor, first, covered[kind], reach=60):
                        break
                except Interrupted:
                    break
        else:
            first = None
        if first is not None:
            continue
        # THE FLATS ARE THE COLONISTS': the marks go down on the ebb and they
        # dig and cut. Another trip only once the last has had time to work.
        flats = [k for k in ("FIRST_CLAY", "FIRST_REED") if k in missing]
        if flats and trips < GATE_TRIPS and st.tick - last_trip >= GATE_TRIP_EVERY \
                and daylight(st, "DIG"):
            trips += 1
            last_trip = st.tick
            p.set_speed(speed)
            p.note("flats trip %d for the camp's first %s"
                   % (trips, ",".join(GATE_FLATS[k] for k in flats)))
            gate_trip(p, anchor, covered, flats)
            try:
                p.care(anchor)
            except Interrupted:
                pass


def opening(p, speed, camp_low=False, ticks=GATE_BY):
    """Rally everyone, light the first fire, mark the woods, the rock
    and the food, go out for the first clay and reed, watch the first high
    water, and only then put the camp up -- which is when the game offers it."""
    p.add("_*2,A,_*2,A,_*4", "NEW, the waking card")
    st = p.run()
    home = st.leader
    p.set_speed(speed)
    strangers = {}
    for l in st.lines("dev: stranger"):
        m = re.match(r"dev: stranger (\d+) at (\d+),(\d+)", l)
        if m:
            strangers[int(m.group(1))] = (int(m.group(2)), int(m.group(3)))
    order = sorted(strangers, key=lambda k: abs(strangers[k][0] - home[0])
                   + abs(strangers[k][1] - home[1]))
    for k in order:
        try:
            p.rally(k)
        except (RuntimeError, Interrupted) as e:
            p.say("rally %d failed: %s" % (k, e))

    # WHERE THE CAMP WILL GO, chosen now: the fire, the stockpile and the
    # marks sit beside it, as they did when it was placed first.
    sites = camp_sites_low(p.fullmap(), home) if camp_low \
        else camp_sites(p.run(), home)
    anchor = None
    for site in sites[:20]:
        n0 = p.mark()
        try:
            p.walk(None, face=site, comment="the camp site, for later")
        except (RuntimeError, Interrupted):
            p.rollback(n0)
            continue
        anchor = site
        break
    if anchor is None:
        raise RuntimeError("no camp site")
    p.note("the camp will go at %s" % (anchor,))
    cx, cy = anchor
    p.walk(None, face=(cx - 1, cy + 2), comment="a stockpile below the camp site")
    p.drag(5, 0, "STOCKPILE")
    covered = {k: set() for k in CHARS}
    for kind, want, reach, fm in (("CHOP", 12, None, False), ("QUARRY", 3, None, False),
                                  ("FIRE", 0, None, False),
                                  ("GATHER", 6, 20, True), ("RAKE", 6, 20, True)):
        if kind == "FIRE":
            # A FIRE ON THE FIRST EVENING: three wood and dry ground,
            # with no camp and no supply phase. The colonists have been
            # felling what he marked and a tree is three wood at its foot, so
            # he lifts a pile of it; failing that he fells a tree himself and
            # the yield goes into his hands.
            try:
                ns = p.run().needs()
                if not p.make_fire(anchor, ns[-1] if ns else None):
                    first_fire(p, anchor, covered["CHOP"])
            except (RuntimeError, KeyError, Interrupted) as e:
                p.say("opening fire: %s" % e)
            continue
        try:
            got = mark(p, anchor, kind, want, covered[kind], reach=reach, use_fullmap=fm)
            # No bed within the radius is not no food on day one: on seed 3
            # the nearest lie 24-30 tiles out, a 150-tick walk, and the
            # player who stopped at 20 marked nothing until the night.
            if fm and got == 0:
                t = toward(p, kind)
                if t is not None:
                    mark(p, t, kind, want, covered[kind], reach=14, use_fullmap=True)
        except (RuntimeError, Interrupted) as e:
            p.say("opening mark %s: %s" % (kind, e))
        # STANDING AT THE ROCK HE HAS JUST MARKED, he breaks a stone off it
        # himself: a few blows, where colonists with food and wood to see to
        # may not come to it for days.
        if kind == "QUARRY" and "FIRST_STONE" in gate_missing(p.run()) and \
                daylight(p.run(), "QUARRY"):
            try:
                if work_one(p, "QUARRY", p.run().leader, "FIRST_STONE", reach=6) \
                        and p.run().carry > 0:
                    n0 = p.mark()
                    if not p.menu("DROP"):   # his hands free
                        p.rollback(n0)
            except Interrupted:
                pass
    try:
        p.care(anchor)
    except Interrupted:
        pass
    # AND OUT FOR THE FIRST CLAY AND REED, on the first ebb he can catch.
    trips, last_trip = 0, None
    flats = [k for k in ("FIRST_CLAY", "FIRST_REED") if k in gate_missing(p.run())]
    if flats:
        trips, last_trip = 1, p.run().tick
        p.note("flats trip 1 for the camp's first %s"
               % ",".join(GATE_FLATS[k] for k in flats))
        gate_trip(p, anchor, covered, flats)
    placed = None
    if await_gate(p, anchor, covered, order, speed, ticks, trips, last_trip):
        p.set_speed(speed)
        placed = place_camp(p, [anchor] + [s for s in sites if s != anchor],
                            near=None if camp_low else anchor)
    if placed is None:
        p.note("no camp placed")
        return anchor, covered, []
    p.note("camp placed at %s" % (placed,))
    if placed != anchor:
        px, py = placed
        p.walk(None, face=(px - 1, py + 2), comment="a stockpile below the camp")
        p.drag(5, 0, "STOCKPILE")
    rest = [k for k in order if not p.run().pawns.get(k, {}).get("joined", 1)]
    return placed, covered, rest


# THE POLE THE COLONY BUILDS THE GAUGE OUT OF.
#
# SITING IS THE DECISION AND THE HARNESS MAKES IT THE WAY A PLAYER WOULD: off
# the printed map, which prints a band digit per tile. A pole reads between its
# foot and SIM_POLE_HEIGHT above it and the sea takes one the tide goes over,
# so the harness aims at the LOWEST footing whose top still clears the spring
# high -- the most range it can read without losing the thing. That is
# `tide_bands - SIM_POLE_HEIGHT`, which is band 4 at every site this generator
# makes, because `tide_bands` is constant at 8.
POLE_FOOT = 4          # TUNE (harness): the footing it aims at
POLE_FOOT_ALT = (5, 6, 3)   # ... and what it settles for, in order


def raise_pole(p, camp):
    """Site a tide pole on the flats and stand there raising it. Returns the
    tile it went up on, or None."""
    g = p.fullmap()
    for foot in (POLE_FOOT,) + POLE_FOOT_ALT:
        ch = str(foot)
        tg = [t for t, c in g.items() if c == ch]
        tg.sort(key=lambda t: abs(t[0] - camp[0]) + abs(t[1] - camp[1]))
        for t0 in tg[:8]:
            n0 = p.mark()
            try:
                p.walk(None, face=t0, comment="the tide pole at %d,%d" % t0, leg=8)
            except Interrupted:
                raise
            except (RuntimeError, KeyError):
                p.rollback(n0)
                continue
            if not p.menu("TIDE POLE"):
                p.rollback(n0)
                continue
            if not p.run().lines("pole: sited"):
                p.rollback(n0)
                p.add("B,_*3,B,_*3")
                continue
            p.note("pole sited at %s (band %d)" % (t0, foot))
            return t0
    p.note("no pole site")
    return None


def work_pole(p, at):
    """One attempt at RAISE where he stands. True once it is up."""
    st = p.run()
    if st.lines("alert: POLE_UP"):
        return True
    n0 = p.mark()
    try:
        p.walk(None, face=at, comment=None, leg=8)
    except Interrupted:
        raise
    except (RuntimeError, KeyError):
        p.rollback(n0)
        return False
    if not p.menu("BUILD"):
        p.rollback(n0)
        return False
    p.spend(POLE_TICKS + (POLE_TICKS // 4), "raising the pole")
    return bool(p.run().lines("alert: POLE_UP"))


def wood_wanted(p, st, s, n):
    """Should he go and mark trees for the fire? Yes when WE NEED
    MORE WOOD or THE FIRE'S GETTING LOW has been shouted since he last
    did -- the game says so only when nobody is felling and nothing is to
    hand -- and otherwise, at most once a
    WOOD_MARK_EVERY, when the pile is low or a lit fire burns low with the
    pile empty. Before any fire is lit he has nothing to keep."""
    last = getattr(p, "wood_marked_at", None)
    since = -1 if last is None else last
    if any(e["kind"] == "NEED_MATERIAL" and e["other"] == ITEM_WOOD
           for e in st.events(since)):
        p.trace("WOOD the colony says it needs wood")
        return True
    if any(e["kind"] == "HEARTH_LOW" for e in st.events(since)):
        p.trace("WOOD the colony says the fire is getting low")
        return True
    if (s is None) or (n is None):
        return False
    if (last is not None) and (st.tick - last < WOOD_MARK_EVERY):
        return False
    if s["camp"] == 2:
        low = (s["sw"] < WOOD_STOCK_LOW) or \
              (n["hearth"] < HEARTH_LOW and s["sw"] < 5)
    else:
        low = (n["fire"] >= 0) and (n["fire_fuel"] < FIRE_FEED_BELOW) and (s["sw"] == 0)
    if low:
        p.trace("WOOD low: stock %d hearth %d fire %d/%d"
                % (s["sw"], n["hearth"], n["fire"], n["fire_fuel"]))
    return low


def mark_wood(p, camp, covered):
    """Mark trees for the fire: near the camp if any stand there, else the
    nearest the island has, as a player walks out to find them."""
    p.wood_marked_at = p.run().tick
    try:
        got = mark(p, camp, "CHOP", WOOD_MARK_TREES, covered)
        if got == 0:
            t = toward(p, "CHOP", near=camp)
            if t is not None:
                got = mark(p, t, "CHOP", WOOD_MARK_TREES, covered, reach=14)
        p.wood_marks = getattr(p, "wood_marks", 0) + 1
        p.trace("WOOD marked %d trees for the fire" % got)
    except (RuntimeError, Interrupted):
        pass


def mark_colony_work(p, camp, covered):
    """WORK FOR THE COLONY BEFORE HE GOES OUT ALONE. A flats trip
    takes him away for half a tide and the colonists only do what is marked:
    seed 13's day 2 was 62% idle while he waited on the ebb with every tree
    from the opening felled. A player looks round before he leaves, and if
    few of his marked trees still stand near the camp he marks more, the way
    he marks wood for the fire. Not past COLONY_WOOD_ENOUGH in store, nor while
    a placed camp waits on stone: any marked tree outranks rock (sim.c job_tier),
    so seed 27's colonists felled fresh marks all run and never quarried its
    third stone."""
    if camp is None:
        return 0
    st = p.run()
    ss = st.status()
    if ss:
        s = ss[-1]
        if s["sw"] >= COLONY_WOOD_ENOUGH:
            return 0
        if s["camp"] == 1 and s["stone"] + s["ss"] < 3:
            return 0
    standing = [t for t in covered["CHOP"] if st.map.get(t) == CHARS["CHOP"]
                and abs(t[0] - camp[0]) + abs(t[1] - camp[1]) <= COLONY_WORK_REACH]
    if len(standing) >= COLONY_WORK_MIN:
        return 0
    p.trace("COLONY WORK %d marked trees stand near the camp: marking more"
            % len(standing))
    mark_wood(p, camp, covered["CHOP"])
    p.colony_marks = getattr(p, "colony_marks", 0) + 1
    return 1


def night_work(p, camp, covered, st, n, speed):
    """AN EVENING'S WORK BY MOONLIGHT OR FIRELIGHT, so the leader's
    night work is played and measured. The trigger is what a
    player can see: an evening, from sunset to NIGHT_WORK_UNTIL,
    every need at NIGHT_WORK_REST or over, and a tree or rock he
    has marked still standing within NIGHT_WORK_REACH of the camp (or, with
    none and the store short of wood, any tree there) -- on a
    night the moon is up (MOON_WORK_MIN), or beside the fire if it is not,
    since the moonless dark away from a fire refuses him. Dry ground only:
    the flats in the dark are the colony's to refuse and his to risk on a
    trip, not an evening's chore. One go an evening, NIGHT_WORK_TICKS at
    most, and a refusal is taken back as any refused order is. None when
    nothing tonight calls for it yet; else whether he worked."""
    if min(n["h"], n["w"], n["r"], n["t"]) < NIGHT_WORK_REST:
        return None
    moonlit = n.get("moon", -1) >= MOON_WORK_MIN
    fire = p.fire_at(camp) if n["fire"] >= 0 else None
    if fire is None and n["hearth"] > 0:
        fire = camp
    here = st.leader
    ss = st.status()
    # Marked work first; with none, a tree of his own choosing while the
    # store wants wood (his hands need no mark, as `work_one`'s don't).
    pool = {k: set(covered[k]) for k in ("CHOP", "QUARRY")}
    if ss and ss[-1]["sw"] < COLONY_WOOD_ENOUGH and not any(
            st.map.get(t) == CHARS[k] for k in pool for t in pool[k]):
        pool["CHOP"] = {t for t, ch in st.map.items() if ch == CHARS["CHOP"]}
    tg = []
    for kind in ("CHOP", "QUARRY"):
        for t in pool[kind]:
            if st.map.get(t) != CHARS[kind]:
                continue
            if abs(t[0] - camp[0]) + abs(t[1] - camp[1]) > NIGHT_WORK_REACH:
                continue
            lit = fire is not None and max(abs(t[0] - fire[0]), abs(t[1] - fire[1])) <= FIRE_R
            if moonlit or lit:
                tg.append((abs(t[0] - here[0]) + abs(t[1] - here[1]), t, kind))
    if not tg:
        p.trace("NIGHT WORK nothing marked in reach (moon %d fire %s)"
                % (n.get("moon", -1), fire))
        return None
    tg.sort()
    _, t, kind = tg[0]
    p.set_speed(speed)
    n0 = p.mark()
    try:
        p.walk(None, face=t, comment="%s at %d,%d, after dark" % (kind, t[0], t[1]))
    except Interrupted:
        return True
    except (RuntimeError, KeyError):
        p.rollback(n0)
        return False
    if not p.menu(kind) or p.run(extra="_*6").pawns[0]["job"] < 0:
        p.trace("NIGHT WORK %s at %s refused (moon %d)" % (kind, t, n.get("moon", -1)))
        p.rollback(n0)
        return False
    p.note("%s after dark at %s (%s)" % (kind, t, "moonlit" if moonlit else "by the fire"), st)
    p.night_works = getattr(p, "night_works", 0) + 1
    spent = 0
    while spent < NIGHT_WORK_TICKS:
        p.spend(200, "working after dark")
        spent += 200
        if p.run().pawns[0]["job"] < 0 or p.react():
            break
    p.deliver(camp)   # the yield is in his hands
    return True


def go_to_bed(p, camp, st, n):
    """HE LIES DOWN WHERE THE COLONY DOES: in the camp once it stands,
    else beside the lit fire, else where he is. The waking (the first need
    alarm, or dawn) is `sleep`'s and is unchanged."""
    s = st.status()[-1] if st.status() else None
    n0 = p.mark()
    try:
        if s is not None and s["camp"] == 2:
            p.walk((camp[0], camp[1] - 1), comment="to bed in the camp", react=False)
            p.turn("DOWN")
        elif n["fire"] >= 0 and p.fire_at(camp) is not None:
            p.walk(None, face=p.fire_at(camp), comment="to bed by the fire", react=False)
    except (RuntimeError, KeyError, Interrupted):
        p.rollback(n0)
        n0 = p.mark()
    if p.menu("SLEEP"):
        p.note("SLEEP at bedtime", st)
        p.sleep()
        return True
    p.rollback(n0)
    return False


def evening(p, camp, covered, st, n, speed):
    """THE EVENING: some work after dark, then bed. He used to sleep
    only when rest fell under CARE_PCT, at any hour, so he skipped 8 of 43
    nights in a sweep and his rest ran to 150-250; and he never
    worked after dark at all. Between sunset and NIGHT_WORK_UNTIL he may work
    (`night_work`, once an evening); from BED_AT to WAKE_AT, awake and with
    rest under OFFER_PCT, he sees to hunger or thirst under BED_TOPUP and goes
    to bed -- again after a need alarm has got him up, BED_TRIES at most."""
    if n is None or camp is None:
        return False
    dt = st.tick % DAY_TICKS
    if dt < SUNSET_AT or dt >= WAKE_AT:
        return False
    night = (st.tick - SUNSET_AT) // DAY_TICKS
    if dt < NIGHT_WORK_UNTIL and getattr(p, "worked_night", None) != night:
        did = night_work(p, camp, covered, st, n, speed)
        if did is not None:
            p.worked_night = night
            return did
    if dt < BED_AT or n["r"] >= OFFER_PCT:
        return False
    tries = getattr(p, "bed_tries", {})
    p.bed_tries = tries
    if tries.get(night, 0) >= BED_TRIES:
        return False
    tries[night] = tries.get(night, 0) + 1
    if min(n["h"], n["t"]) <= BED_TOPUP and p.care(camp, low=BED_TOPUP):
        return True
    return go_to_bed(p, camp, p.run(), n)


def live(p, camp, covered, speed, ticks, order=(), roster=0):
    """The day, over and over: wait, heed, eat, and go out when something is
    short. Ends at `ticks`, or when the run does."""
    trips = 0
    stuck = 0
    was = -1
    while True:
        st = p.run()
        if st.tick >= ticks:
            return st
        # A harness that stops advancing the clock has stopped playing.
        stuck = (stuck + 1) if (st.tick <= was) else 0
        was = st.tick
        if stuck > 20:
            p.note("the clock stopped advancing: giving up")
            return st
        p.set_speed(16)
        p.wait(60, "16x")
        if p.react():
            p.trace("LIVE react took the turn; care not reached")
            p.set_speed(16)
            continue
        st = p.run()
        s = st.status()[-1] if st.status() else None
        n = st.needs()[-1] if st.needs() else None
        # HIS OWN NEEDS COME BEFORE THE ERRAND, and they did not.
        # The fire was checked first, so from the moment the fire went out the
        # leader was sent for firewood every time round the loop and `care`
        # was never reached at all. On seed 7 that was nine thousand ticks of
        # walking with hunger already at 36% and fifteen samphire four tiles
        # from where he turned round. A fire is the survival baseline, but
        # that does not mean fetch wood while you starve.
        if n and min(n["h"], n["w"], n["r"], n["t"]) <= CARE_PCT:
            # A NEED HE CANNOT MEET IS NOT A REASON TO STAND STILL. care()
            # comes back False when the store is empty and there is no hearth
            # to warm at, and the answer to that is the flats, not another
            # minute of waiting. One seed starved its leader
            # exactly here: hunger under the line from tick 11000, care()
            # refusing every time, and the loop coming straight back to it --
            # 17000 ticks in which the harness never marked a bed. That run
            # was read as "a colony of three cannot feed itself", and it was
            # the player not going to get the food.
            if p.care(camp):
                p.set_speed(16)
                continue
        # A FIRE BEFORE THE CAMP. The
        # camp no longer gates warmth or a hot meal, so a player who has wood
        # and no camp lights a fire and stops being cold. The harness does it
        # the first time it has a spare load of wood, because that is what a
        # person would do on the first evening.
        if (n is not None) and (s is not None) and (s["camp"] != 2) and (camp is not None):
            if n["fire"] < 0:
                if p.make_fire(camp, n):
                    p.set_speed(16)
                    continue
            # AND KEPT, NOT JUST LIT. `way_home` and
            # `mixed_coast` both died of cold with a fire lit once and never
            # fed again -- FEED FIRE was never pressed anywhere in this
            # harness. Below the margin, top it up before it goes dark.
            elif n["fire_fuel"] < FIRE_FEED_BELOW:
                if p.feed_fire(camp, n):
                    p.set_speed(16)
                    continue
        if s is None:
            continue
        if evening(p, camp, covered, st, n, speed):
            p.set_speed(16)
            continue
        # Short of something the camp wants, or of food: go and mark more.
        short = []
        if s["camp"] == 1:
            if s["wood"] + s["sw"] < 18:
                short.append("CHOP")
            if s["stone"] + s["ss"] < 3:
                short.append("QUARRY")
            if s["clay"] + s["sc"] < 12:
                short.append("DIG")
            if s["reed"] + s["sr"] < 12:
                short.append("CUT")
        # AND THE POLE IS A BLUEPRINT TOO. `live` only ever marked
        # while the CAMP was unbuilt, so a colony that had finished its camp
        # never quarried again -- and the pole's footing wants two stone
        # against the one a finished colony has left. It stood half-supplied
        # and the harness walked back to it eight times.
        tl = st.tide()      # once: the log is tens of thousands of lines
        td = tl[-1] if tl else None
        if td and td["pole"] == 1:
            if td["pole_stone"] < 2 and "QUARRY" not in short:
                short.append("QUARRY")
            if td["pole_wood"] < 6 and "CHOP" not in short:
                short.append("CHOP")
        if n and n["food"] < 12:
            short += ["RAKE", "GATHER"]
        if "CHOP" not in short and wood_wanted(p, st, s, n):
            p.set_speed(speed)
            mark_wood(p, camp, covered["CHOP"])
            p.set_speed(16)
            continue
        # THE GOAL NEEDS EVERYONE FOUND, AND THE CAMP COMES FIRST. A
        # leader who goes looking before it stands leaves two people building,
        # the hearth unlit and warmth on the floor all run -- which is how the
        # first pass of this harness starved every colony it played.
        # The bar was the literal 4 of the old seven-person goal; with
        # a colony of three that is never reached, so the harness would have
        # gone on looking for people who do not exist. It is the roster now.
        if (s["camp"] == 2) and (s["joined"] < roster) and order:
            who = order.pop(0)
            p.set_speed(speed)
            p.note("the camp stands: going to find %d" % who)
            try:
                p.rally(who)
            except (RuntimeError, Interrupted) as e:
                p.say("rally %d: %s" % (who, e))
            try:
                p.walk(None, face=(camp[0], camp[1] - 2), comment="back to the camp",
                       react=False)
            except (RuntimeError, Interrupted):
                pass
            try:
                p.care(camp)
            except Interrupted:
                pass
            continue
        # NOTHING SHORT IS NOT NOTHING TO DO. With the camp built and food at
        # the trip line nothing above marks anything, and the colonists stood
        # idle for days (seed 7 day 5: 66%). Work for them, by day, as before
        # a trip, at most once a WOOD_MARK_EVERY.
        if not short and s["camp"] == 2 and daylight(st, "CHOP"):
            last = getattr(p, "wood_marked_at", None)
            if last is None or st.tick - last >= WOOD_MARK_EVERY:
                p.set_speed(speed)
                if mark_colony_work(p, camp, covered):
                    p.set_speed(16)
                    continue
                p.set_speed(16)
        if not short or trips >= 12:
            continue
        p.set_speed(speed)
        for kind in ("CHOP", "QUARRY"):
            if kind in short:
                try:
                    # Out of sight of the camp: walk until some are in view,
                    # as `mark_wood` does (seed 27's camp at 76,13 waited on
                    # its third stone all run).
                    if mark(p, camp, kind, 8, covered[kind]) == 0:
                        t = toward(p, kind, near=camp)
                        if t is not None:
                            mark(p, t, kind, 8, covered[kind], reach=14)
                except (RuntimeError, Interrupted):
                    pass
        flats = [k for k in ("DIG", "CUT", "RAKE", "GATHER") if k in short]
        # BY DAY, AS THE GATE'S TRIPS ARE: a trip begun after
        # sunset took the night with it (seed 1234: out at dusk, back at
        # dawn, no sleep), and the evening is for `evening`.
        if flats and daylight(p.run(), "DIG"):
            trips += 1
            p.note("flats trip %d for %s" % (trips, ",".join(flats)))
            flats_trip(p, camp, covered, kinds=tuple(flats))
        try:
            p.care(camp)
        except Interrupted:
            pass


# ---------------------------------------------------------------- the reading


def summarise(st, seed, speed):
    ns = st.needs()
    ss = st.status()
    ev = st.events()
    out = dict(seed=seed, speed=speed, ticks=st.tick,
               goal=max([s["goal"] for s in ss], default=0),
               camp_done=next((s["tick"] for s in ss if s["camp"] == 2), None),
               people=max([s["joined"] for s in ss], default=1))
    if ns:
        last = ns[-1]
        out.update(drowned=last["drowned"], hunger=last["hunger"],
                   cold=last["cold"], exhaust=last["exhaust"],
                   thirst=last.get("thirst", 0),
                   food_end=last["food"], hearth_end=last["hearth"],
                   seeps=last.get("seeps", 0))
        # WHEN THE COLONY FIRST HAD WATER AND FIRE. Both are what
        # what matters here, and both are a TICK rather than a share: the
        # question is how soon, not how often.
        out["first_fire"] = next((n["tick"] for n in ns if n.get("fire", -1) >= 0), None)
        out["fire_share"] = round(100.0 * sum(1 for n in ns if n.get("fire", -1) >= 0)
                                  / len(ns))
        out["hud_share"] = round(100.0 * sum(1 for n in ns if n["hud"]) / len(ns))
        for i, key in enumerate(("hunger_lo", "warmth_lo", "rest_lo", "thirst_lo")):
            fld = ("h", "w", "r", "t")[i]
            out[key] = round(100.0 * sum(1 for n in ns if n[fld] < 60) / len(ns))
        out["hud_by_need"] = [
            round(100.0 * sum(1 for n in ns if n["hud"] & (1 << i)) / len(ns))
            for i in range(3)]
        out["food_max"] = max(n["food"] for n in ns)
        after = [n for n in ns if out["camp_done"] and n["tick"] > out["camp_done"]]
        # FROM THE FIRST FIRE, NOT FROM THE CAMP: counted from
        # camp_done, a colony whose fire was dark before its camp stood read
        # 100%. Lit is either fire burning (the hearth or the loose fire), as
        # sim_any_fire_lit has it. The old camp-only share is hearth_lit_camp.
        lit = [n for n in ns if out["first_fire"] is not None
               and n["tick"] >= out["first_fire"]]
        out["hearth_lit"] = (round(100.0 * sum(1 for n in lit
                                               if n["hearth"] > 0 or n["fire_fuel"] > 0)
                                   / len(lit)) if lit else 0)
        out["hearth_lit_camp"] = (round(100.0 * sum(1 for n in after if n["hearth"] > 0)
                                        / len(after)) if after else 0)
        out["hearth_min"] = min((n["hearth"] for n in after), default=None)
        out["flats_share"] = (round(100.0 * sum(1 for n in after if n["flats"]) / len(after))
                              if after else 0)
    lg = st.ledger()
    if lg:
        last = lg[-1]
        days = max(1.0, last["tick"] / 12000.0)   # SIM_DAY_TICKS
        out.update(wood_cut=last["cut"], wood_drift=last["drift"],
                   wood_to_camp=last["to_camp"], wood_to_hearth=last["to_hearth"],
                   wood_burnt=round(last["burnt"] / 1500.0, 1),   # HEARTH_WOOD_TICKS
                   wood_cut_day=round(last["cut"] / days, 1),
                   wood_burnt_day=round(last["burnt"] / 1500.0 / days, 1),
                   wood_camp_day=round(last["to_camp"] / days, 1))
    out["way_home"] = len([e for e in ev if e["kind"] == "WAY_HOME_CLOSING"])
    out["way_home_leader"] = len([e for e in ev
                                  if e["kind"] == "WAY_HOME_CLOSING" and e["pawn"] == 0])
    out["cut_off"] = len([e for e in ev if e["kind"] == "CUT_OFF"])
    out["drowned_ev"] = len([e for e in ev if e["kind"] == "DROWNED"])
    # THE ONE NUMBER THE IGNORE/HEED PAIR TURNS ON. "Somebody drowned" is not
    # the claim -- the claim is that the PLAYER'S OWN pawn can be killed by
    # ignoring the shout, which is what makes the shout worth reading.
    out["leader_drowned"] = 1 if [e for e in ev
                                  if e["kind"] == "DROWNED" and e["pawn"] == 0] else 0
    out["need_failing"] = len([e for e in ev if e["kind"] == "NEED_FAILING"])
    # WHEN EACH STAGE LANDED, off the event stream rather than off a
    # tick count -- which is the point, so it is what the
    # instrument reports.
    stages = ("NOTHING", "RHYTHM", "MARK", "LEARNED")
    for e in ev:
        if e["kind"] == "TIDE_LEARNED" and 0 <= e["other"] < len(stages):
            out.setdefault("tide_" + stages[e["other"]].lower(), e["tick"])
    out["mark_beaten"] = len([e for e in ev if e["kind"] == "MARK_BEATEN"])
    td = st.tide()
    if td:
        last = td[-1]
        out.update(tide_regime=last["regime"], tide_stage=last["stage"],
                   tides_watched=last["tides"], springs_watched=last["springs"],
                   days_watched=last["days"], hw_mark=last["mark"],
                   # the band the colony calls safe, how often the
                   # water reached somebody standing on ground it called safe,
                   # and the first tick at which it knew where the sea comes to.
                   safe_band=last["safe"], safe_wrong=last["wrong"],
                   mark_first=next((t["tick"] for t in td if t["mark"] > 0), None),
                   safe_full=next((t["tick"] for t in td
                                   if t["safe"] > t.get("bands_true", 8)), None),
                   pole_state=last["pole"], pole_band=last["pole_band"],
                   pole_have="%d/%d" % (last["pole_wood"], last["pole_stone"]))
    # the pole: sited, up, taken.
    sited = st.lines("pole: sited")
    out["pole_sited"] = sited[0].strip() if sited else ""
    up = [e for e in ev if e["kind"] == "POLE_UP"]
    lost = [e for e in ev if e["kind"] == "POLE_LOST"]
    out["pole_up"] = up[0]["tick"] if up else None
    out["pole_lost"] = lost[0]["tick"] if lost else None
    out["pole_stands"] = 1 if (up and not lost) else 0
    out["fall"] = (st.lines("flow: FALL") or [""])[0]
    out["end"] = (st.lines("flow: ENDURE") or [""])[0]
    return out


def pole_phase(p, camp):
    """Once the camp stands: site the pole, then go back to it on the ebbs
    until it is up. Failures are notes, not the end of the run."""
    at = None
    try:
        at = raise_pole(p, camp)
    except (RuntimeError, Interrupted, Fallen) as e:
        p.say("pole: siting failed: %s" % e)
        return None
    if at is None:
        return None
    for _ in range(8):
        try:
            if work_pole(p, at):
                p.note("pole raised at %s" % (at,))
                return at
        except (RuntimeError, Interrupted, Fallen) as e:
            p.say("pole: raising interrupted: %s" % e)
        try:
            p.care(camp)
        except (RuntimeError, Interrupted):
            pass
        p.set_speed(16)
        p.wait(60, "16x")
    p.note("pole sited but not raised")
    return at


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("seed", type=int)
    ap.add_argument("speed", type=int, nargs="?", default=4)
    ap.add_argument("--ticks", type=int, default=45000)
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "playtest"))
    ap.add_argument("--tag", default="pt9")
    ap.add_argument("--island", type=int, default=None,
                    help="land on this island index instead of the drop")
    ap.add_argument("--pole-at", type=int, default=10**9,
                    help="once the camp stands, break off at this tick to "
                         "site and raise a tide pole, then play on")
    ap.add_argument("--camp-low", action="store_true",
                    help="site the camp on the lowest ground the COLONY "
                         "will accept, not the lowest the map says is safe")
    ap.add_argument("--trace", default=None,
                    help="write a tick-stamped decision trace here")
    ap.add_argument("--ignore", default="",
                    help="comma-separated shouts this player does not heed, "
                         "e.g. WAY_HOME_CLOSING")
    ap.add_argument("--timeout", type=int, default=WALL_LIMIT,
                    help="wall-clock seconds before the run stops where it is")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    global TRACE
    if a.trace:
        TRACE = open(a.trace, "w")

    ignore = tuple(k for k in a.ignore.split(",") if k)
    p = Play(a.seed, a.out, island=a.island, ignore=ignore, play_speed=a.speed,
             timeout=a.timeout)
    camp = None
    try:
        camp, covered, order = opening(p, a.speed, camp_low=a.camp_low, ticks=a.ticks)
        roster = len(p.run().pawns)
        live(p, camp, covered, a.speed, min(a.ticks, a.pole_at), list(order),
             roster=roster)
        if (a.pole_at < a.ticks) and p.run().status() and \
                any(s["camp"] == 2 for s in p.run().status()):
            pole_phase(p, camp)
        live(p, camp, covered, a.speed, a.ticks, list(order), roster=roster)
    except Fallen as e:
        p.say("FALLEN:", e)
    except (RuntimeError, Interrupted, Timeout) as e:
        p.say("GAVE UP:", e)
        p.notes.append(("gave up: %s" % e, p.last_tick()))
    st = p.final()
    tag = "%s_%d_%d" % (a.tag, a.seed, a.speed)
    if a.island is not None:
        tag += "_i%d" % a.island
    if ignore:
        tag += "_ignore"
    if a.camp_low:
        tag += "_low"
    with open(os.path.join(a.out, tag + ".log"), "w") as f:
        f.write(st.log)
    p.write(os.path.join(a.out, tag + ".script"),
            "# %s: seed %d at %dx, played by tools/autoplay.py\n"
            "# harness %s -- re-author with: make playtest-reauthor\n"
            % (a.tag, a.seed, a.speed, harness_id()))
    s = summarise(st, a.seed, a.speed)
    s["camp"] = camp if st.lines("camp: placed") else None
    s["ignored"] = ",".join(ignore)
    s["notes"] = p.notes
    s["wall_s"] = round(time.monotonic() - p._t0, 1)
    s["looks"] = p.syncs
    s["rollbacks"] = p.rollbacks
    s["wood_marks"] = getattr(p, "wood_marks", 0)
    s["night_works"] = getattr(p, "night_works", 0)
    s["colony_marks"] = getattr(p, "colony_marks", 0)
    with open(os.path.join(a.out, tag + ".txt"), "w") as f:
        for k, v in s.items():
            f.write("%s: %s\n" % (k, v))
    print("SUMMARY", s)


if __name__ == "__main__":
    main()
