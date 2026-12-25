#!/usr/bin/env python3
"""WHERE A PERSON CAN BE CUT OFF -- AND WHETHER IGNORING THE SHOUT KILLS HIM.

    tools/farflats.py SEED [--island N] [--top N] [--walk RANK]
    tools/farflats.py SEED [--island N] --play [--rank K]

`tools/flatsprobe` answers "is there ground far from safety" over thousands of
islands; this answers "WHERE, on this one, and how does a player get there"
-- which is what a playtest script needs and what four failed drafts of the
old `drown` script were each missing a different piece. It reads the island through the game's own `--dev-fullmap`, so the bands
are the ones the player's ground actually has.

It reports the tide-covered tiles furthest from ground the spring tide never
reaches, by BFS over walkable ground, and with `--walk` prints a `--script`
segment walking the leader to one of them. A tile is only offered if it is
DEEP -- two bands under the spring high, which is the drowning depth --
because a puddle at band 7 wets his feet and goes out again.

`--play` IS THE PAIR, AND IT IS THE POINT. It plays the same island twice from
the same script prefix -- out onto the flats on the ebb, to the far tile --
and then:

  IGNORE  the player does nothing. `WAY_HOME_CLOSING` is shouted and he stays.
  HEED    the player walks him home BY THE HIGH GROUND, starting at the frame
          the shout landed and from the tile the shout named. The route is
          costed by band rather than by tiles -- see `HIGH_AT_FLOOD` for why
          the shortest line is the one that kills him.

The two runs share every frame up to the shout, so the only difference between
them is the answer to it, and the two outcomes are the measurement. A harness
that only ever heeds cannot tell a tide with teeth from a tide without them:
both read as "nobody drowned". Everything runs at 1x, so the leader's
real-time pace is at its most generous -- a death here is not the
clock being unfair at 16x.
"""
import argparse
import collections
import heapq
import os
import re
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("TWBIN", os.path.join(ROOT, "build", "headless", "notice"))
DIRS = {"UP": (0, -1), "DOWN": (0, 1), "LEFT": (-1, 0), "RIGHT": (1, 0)}
# fullmap legend: '#' rock, 'v' clay bed, '~' sea are not walked on.
BLOCKED = set("#v~")
SAFE = "."
# The spring high is the top of the tide's bands, and the fullmap prints
# band 8+ as '.', so a digit is covered ground and 6 or less is two bands under.
DEEP_MAX = 6


def read(seed, island):
    isl = ["--island", str(island)] if island is not None else []
    out = subprocess.run([BIN, "--seed", str(seed)] + isl +
                         ["--dev-fullmap", "--dev-where",
                          "--script", "_*2,A,_*2,A,_*2"],
                         capture_output=True, text=True, cwd=ROOT,
                         check=False).stdout
    grid = {}
    lead = None
    name = ""
    for l in out.splitlines():
        m = re.match(r"fullmap:\s+(\d+) (.*)$", l)
        if m:
            r = int(m.group(1))
            for c, ch in enumerate(m.group(2)):
                grid[(c, r)] = ch
        m = re.search(r"dev: leader 0 at (-?\d+),(-?\d+)", l)
        if m and lead is None:
            lead = (int(m.group(1)), int(m.group(2)))
        if l.startswith("world: "):
            name = l[7:]
    return grid, lead, name


def walkable(grid, t):
    return grid.get(t, "~") not in BLOCKED


# THE WALK OUT KEEPS TO GROUND THE LOW UNCOVERS. A path drawn over the static
# bands can cross a band-0 gut that is still under water when he sets out, and
# a tap he cannot act on is a tap SPENT -- the script walks on without him and
# the rest of the walk lands in the wrong place. Measured on seed 27: a
# 36-step walk put him 11 tiles along and stopped. `DRY_AT_LOW` is the covered
# zone's own floor, which is where a flats round stands.
DRY_AT_LOW = 3


def dry_walkable(grid, t):
    ch = grid.get(t, "~")
    if ch in BLOCKED:
        return False
    return (not ch.isdigit()) or int(ch) >= DRY_AT_LOW


# THE WALK HOME KEEPS TO THE HIGHEST GROUND THAT STILL OFFERS A WAY, and this
# is the difference between heeding the shout and appearing to.
#
# The SHORTEST way home crosses whatever band is shortest, and the low bands
# are the ones the step you have just been warned about is about to take. A
# player who walks the shortest line gets his feet wet half way, and the
# retreat instinct then takes the walk off him -- it reads the depth AT HIS FEET and
# goes to the nearest DRY tile, which on a wide flat is not home. Measured: he
# is told at 21,78 with 235 ticks to the step, walks five of his eight tiles,
# is caught by the step, and the instinct walks him back the way he came.
#
# So the heeding player tries the bands from the spring high DOWN and takes the
# first that gives him a route, which is the TO THE CAMP order said as a
# walk: off the flats by the nearest way that stays open.
# THE WALK HOME IS COSTED BY BAND, NOT BY TILES, and this is the difference
# between heeding the shout and appearing to.
#
# The SHORTEST way home crosses whatever band is shortest, and the low bands
# are the ones the step he has just been warned about is about to take. A
# player who walks the shortest line gets his feet wet half way -- and the
# retreat instinct then takes the walk off him: it reads the depth AT HIS FEET and goes
# to the nearest DRY tile, which on a wide flat is not home. Measured at seed
# 21: told at 21,78 with 235 ticks to the step, eight tiles to walk, caught by
# the step after five of them, walked back the way he came by his own legs,
# drowned.
#
# So each tile costs one step plus how far it is UNDER the last band the flood
# takes, and the route bends onto the high ground where that is cheaper than
# the detour. `SAFE` is free. That is the TO THE CAMP order as a walk: off
# the flats by the nearest way that stays open.
HIGH_AT_FLOOD = 7


def dist_from(grid, sources, ok=None):
    ok = ok or walkable
    d = {t: 0 for t in sources}
    q = collections.deque(sources)
    while q:
        t = q.popleft()
        for dx, dy in DIRS.values():
            n = (t[0] + dx, t[1] + dy)
            if n in d or not ok(grid, n):
                continue
            d[n] = d[t] + 1
            q.append(n)
    return d


def path(grid, src, dst, ok=None):
    ok = ok or walkable
    prev = {src: None}
    q = collections.deque([src])
    while q:
        t = q.popleft()
        if t == dst:
            break
        for dx, dy in DIRS.values():
            n = (t[0] + dx, t[1] + dy)
            if n in prev or (n != dst and not ok(grid, n)):
                continue
            prev[n] = t
            q.append(n)
    if dst not in prev:
        return None
    out = []
    t = dst
    while t is not None:
        out.append(t)
        t = prev[t]
    return out[::-1]


# Frames one dry step costs the leader at 1x, measured off the game's own
# "leader step: N ticks" line: eight sim ticks at three frames a tick.
STEP_FRAMES = 24


def emit(steps, frames=STEP_FRAMES + 2):
    """A tap per tile, with a one-frame turn tap first where he has to turn:
    a tap toward a way he is not facing only turns him."""
    segs = []
    facing = None
    for a, b in zip(steps, steps[1:]):
        d = [k for k, v in DIRS.items() if v == (b[0] - a[0], b[1] - a[1])][0]
        if d != facing:
            segs.append("%s,_*3" % d)
            facing = d
        segs.append("%s,_*%d" % (d, frames))
    return ",".join(segs)


def emit_held(steps, slack=2):
    """THE WALK HOME IS HELD, NOT TAPPED, and that is the difference between a
    player who heads back and a player who appears to.

    `leader_walk` polls the HELD direction every step and latches at most ONE
    tap; a step through standing water costs more than a dry one, so a tapped
    walk home loses every press that lands inside a wading step and he arrives
    a third of the way back. Holding is also what a person does with a d-pad
    when the water is coming. `slack` is how many dry steps' worth of frames
    each leg is held for, so a leg that wades still finishes."""
    segs = []
    run_d = None
    run_n = 0
    for a, b in zip(steps, steps[1:]):
        d = [k for k, v in DIRS.items() if v == (b[0] - a[0], b[1] - a[1])][0]
        if d == run_d:
            run_n += 1
            continue
        if run_d is not None:
            segs.append("%s*%d" % (run_d, run_n * STEP_FRAMES * slack))
        run_d, run_n = d, 1
    if run_d is not None:
        segs.append("%s*%d" % (run_d, run_n * STEP_FRAMES * slack))
    return ",".join(segs)


def events_of(out):
    ev = []
    for l in out.splitlines():
        m = re.match(r"event: tick (\d+) (\w+) pawn (-?\d+) tile (-?\d+),(-?\d+)", l)
        if m:
            ev.append(dict(tick=int(m.group(1)), kind=m.group(2), pawn=int(m.group(3)),
                           tile=(int(m.group(4)), int(m.group(5)))))
    return ev


def run(seed, island, script):
    isl = ["--island", str(island)] if island is not None else []
    out = subprocess.run([BIN, "--seed", str(seed)] + isl +
                         ["--events", "--dev-where", "--script", script],
                         capture_output=True, text=True, cwd=ROOT, check=False).stdout
    m = re.search(r"^frames (\d+)\s+ticks (\d+)", out, re.M)
    return out, events_of(out), (int(m.group(1)), int(m.group(2))) if m else (0, 0)


def frames_of(script):
    n = 0
    for tok in script.split(","):
        m = re.match(r"^(\S+?)\*(\d+)$", tok)
        n += int(m.group(2)) if m else (1 if tok else 0)
    return n


NEW = "_*2,A,_*2,A,_*2"
# Long enough for two full cycles at any site the sampler makes: the run has
# to see a low to walk out on and the flood after it.
PROBE = NEW + ",_*60000"
WAIT = "_*60000"


def uphill_field(grid, sources):
    """Cost from every tile to the nearest safe tile, where a step onto a tile
    costs one plus how far that tile is below `HIGH_AT_FLOOD`. Dijkstra with a
    bucket queue; the costs are small integers."""
    dist = {t: 0 for t in sources}
    q = [(0, t) for t in sources]
    heapq.heapify(q)
    while q:
        d, t = heapq.heappop(q)
        if d > dist.get(t, 1 << 30):
            continue
        for dx, dy in DIRS.values():
            n = (t[0] + dx, t[1] + dy)
            ch = grid.get(n, "~")
            if ch in BLOCKED:
                continue
            step = 1
            if ch.isdigit():
                step += max(0, HIGH_AT_FLOOD - int(ch))
            if d + step < dist.get(n, 1 << 30):
                dist[n] = d + step
                heapq.heappush(q, (d + step, n))
    return dist


def downhill(grid, at, field):
    """The shortest walk from `at` to safety: follow the safety field down,
    PREFERRING TO CARRY STRAIGHT ON. Any descending neighbour is equally short
    in tiles, and a staircase of single steps is not equally short in time --
    every turn is a tap that only turns him, and on a held walk it is a leg of
    one tile. Straightening it costs nothing and is what a person does."""
    if at not in field:
        return None
    out = [at]
    last = None
    while field[out[-1]] > 0:
        t = out[-1]
        opts = [(d, (t[0] + v[0], t[1] + v[1])) for d, v in DIRS.items()]
        opts = [(d, n) for d, n in opts if field.get(n, 1 << 30) < field[t]]
        if not opts:
            return None
        pick = next((o for o in opts if o[0] == last), opts[0])
        last = pick[0]
        out.append(pick[1])
    return out


def play(seed, island, grid, lead, cand, rank, verbose, safe_tiles):
    """The pair. Returns (ignore_drowned, heed_drowned, note)."""
    # THE FURTHEST TILE HE CAN ACTUALLY BE WALKED TO, which is not always the
    # furthest tile: a spot reached only across a gut that is still under water
    # at the low is somewhere a colonist works from, not somewhere a player
    # walks to.
    target = None
    steps = None
    for _, _, t in cand[rank:]:  # noqa: the first that can be walked to
        steps = path(grid, lead, t, dry_walkable)
        if steps is not None and len(steps) > 1:
            target = t
            break
    if target is None:
        return None
    reach = next(c[0] for c in cand if c[2] == target)

    # WHEN THE FLATS ARE OUT, read from the game rather than assumed: the
    # cycle is the SITE's, so a tick that is a low here is a flood next door.
    _, ev, _ = run(seed, island, PROBE)
    outs = [e["tick"] for e in ev if e["kind"] == "FLATS_OUT"]
    if not outs:
        return None
    # The SECOND low, so the walk is not racing the opening minute.
    low = outs[1] if len(outs) > 1 else outs[0]

    _, _, (fr, tk) = run(seed, island, NEW + ",_*3000")
    per_tick = (fr / tk) if tk else 3.0
    idle = int(low * per_tick) - frames_of(NEW)
    if idle < 0:
        idle = 0
    prefix = "%s,_*%d,%s" % (NEW, idle, emit_held(steps, 1))

    out_i, ev_i, (fr_i, tk_i) = run(seed, island, prefix + "," + WAIT)
    # THE FRAME A TICK HAPPENS ON, FROM THE RUN ITSELF. A tick is not exactly
    # three frames -- the game catches up when it is behind -- and over 13,000
    # ticks the third decimal is sixty ticks, which is a quarter of the whole
    # warning. The long run's own ratio is the one that applies to it.
    if tk_i > 0:
        per_tick = fr_i / tk_i
    warn = [e for e in ev_i if e["kind"] == "WAY_HOME_CLOSING" and e["pawn"] == 0]
    died_i = any(e["kind"] == "DROWNED" and e["pawn"] == 0 for e in ev_i)
    if not warn:
        return dict(target=target, told=None, ignore=died_i, heed=None,
                    reach=reach)

    # HEED: from the frame the shout landed, and from the tile it named, by the
    # SHORTEST way home rather than toward the nearest safe tile as the crow
    # flies -- on a flat cut by creeks those are different walks, and the one
    # the crow picks can be twice as long on the ground.
    at = warn[0]["tile"]
    back = downhill(grid, at, uphill_field(grid, safe_tiles))
    # Plus a quarter of a second of reaction, so the heeding player is a player
    # and not a clairvoyant.
    hold = int(warn[0]["tick"] * per_tick) + 15 - frames_of(prefix)
    if hold < 0:
        hold = 0
    heed = prefix + ",_*%d," % hold + \
           (emit_held(back, 3) if back and len(back) > 1 else "_*1") + "," + WAIT
    out_h, ev_h, _ = run(seed, island, heed)
    died_h = any(e["kind"] == "DROWNED" and e["pawn"] == 0 for e in ev_h)
    if verbose:
        open(os.path.join(ROOT, "build", "farflats_%d.script" % seed), "w").write(
            "# ignore\n" + prefix + "," + WAIT + "\n# heed\n" + heed + "\n")
    return dict(target=target, told=warn[0]["tick"], ignore=died_i, heed=died_h,
                reach=reach, at=at)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("seed", type=int)
    ap.add_argument("--island", type=int, default=None)
    ap.add_argument("--top", type=int, default=12)
    # A tile below the neap floor is under water at EVERY low, so a player
    # cannot walk out to it dry; the covered zone is the ground a flats round
    # actually stands on.
    ap.add_argument("--band-min", type=int, default=0)
    ap.add_argument("--walk", type=int, default=None,
                    help="print a script segment walking to the Nth (0-based) tile")
    ap.add_argument("--play", action="store_true",
                    help="play the island twice: ignoring the shout and heeding it")
    ap.add_argument("--rank", type=int, default=0,
                    help="which of the far tiles to walk out to (0 = the furthest)")
    ap.add_argument("--quiet", action="store_true")
    a = ap.parse_args()

    grid, lead, name = read(a.seed, a.island)
    if not grid or lead is None:
        raise SystemExit("no map (is build/headless/notice built?)")
    safe = [t for t, ch in grid.items() if ch == SAFE]
    d_safe = dist_from(grid, safe)
    d_lead = dist_from(grid, [lead])
    print("%s\nleader %s" % (name, (lead,)))

    cand = []
    for t, ch in grid.items():
        if not ch.isdigit() or int(ch) > DEEP_MAX or int(ch) < a.band_min:
            continue
        if t not in d_lead or t not in d_safe:
            continue
        cand.append((d_safe[t], -d_lead[t], t))
    cand.sort(reverse=True)
    if a.play:
        r = play(a.seed, a.island, grid, lead, cand, a.rank, not a.quiet, safe)
        if r is None:
            print("PLAY seed %d: no far tile to walk to" % a.seed)
            return
        print("PLAY seed %-6d reach %-3d out to %-8s told %-7s ignore %-5s heed %s"
              % (a.seed, r["reach"], "%d,%d" % r["target"],
                 r["told"] if r["told"] is not None else "never",
                 "DROWNED" if r["ignore"] else "lived",
                 "-" if r["heed"] is None else
                 ("DROWNED" if r["heed"] else "lived")))
        return
    print("%-10s %-6s %-6s %s" % ("tile", "band", "safety", "walk from the wake"))
    for ds, nl, t in cand[:a.top]:
        print("%-10s %-6s %-6d %d" % ("%d,%d" % t, grid[t], ds, -nl))
    if a.walk is not None and a.walk < len(cand):
        t = cand[a.walk][2]
        steps = path(grid, lead, t)
        print("\n# walk to %d,%d -- band %s, %d tiles from safety, %d from the wake"
              % (t[0], t[1], grid[t], cand[a.walk][0], len(steps) - 1))
        print(emit(steps))


if __name__ == "__main__":
    main()
