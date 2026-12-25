#!/usr/bin/env python3
"""Author --script walking steps for a headless playtest.

    tools/walkpath.py SEED FROM TO [--island N] [--face]
                      [--frames-per-step N] [--facing D]

FROM and TO are COL,ROW. Reads the WHOLE island from
`build/headless/notice --seed SEED --dev-fullmap` (run from the repo root),
finds a 4-way path over walkable ground (not rock, vein or sea) and prints
script steps: a tap per tile, with a one-frame tap first wherever he has to
turn (a tap toward a way he is not facing only turns him). With --face the
walk stops next to TO and turns him to face it, which is what A acts on.

A dev aid: the map is the one at the START of the run, so check the result
with the "leader step: ... now C,R" lines the game prints.

`[IT READS THE WHOLE ISLAND NOW, NOT THE WINDOW ROUND THE LEADER.]` `--dev-where`
prints a 48x48 box, so a walk to anything outside it failed with "no path" --
which reads as "the ground will not take him" and means "the tool could not
see that far". The two legends are the same letters, so nothing else changed.
"""

import argparse
import collections
import re
import subprocess
import sys

DIRS = {"UP": (0, -1), "DOWN": (0, 1), "LEFT": (-1, 0), "RIGHT": (1, 0)}
BLOCKED = set("#v~")


def read_map(seed, island=None):
    isl = [] if island is None else ["--island", str(island)]
    out = subprocess.run(
        ["build/headless/notice", "--seed", str(seed)] + isl +
        ["--dev-fullmap", "--script", "_*2,A,_*2,A,_*2"],
        capture_output=True, text=True, check=False).stdout
    grid = {}
    for line in out.splitlines():
        m = re.match(r"fullmap:\s+(\d+) (.*)$", line)
        if m:
            row = int(m.group(1))
            for i, ch in enumerate(m.group(2)):
                grid[(i, row)] = ch
    if not grid:
        sys.exit("walkpath: no map (build the headless game first)")
    return grid


def bfs(grid, start, goals):
    prev = {start: None}
    q = collections.deque([start])
    while q:
        cur = q.popleft()
        if cur in goals:
            path = []
            while cur != start:
                path.append(cur)
                cur = prev[cur]
            return list(reversed(path))
        for dx, dy in DIRS.values():
            nxt = (cur[0] + dx, cur[1] + dy)
            if nxt in prev or grid.get(nxt, "#") in BLOCKED:
                continue
            prev[nxt] = cur
            q.append(nxt)
    sys.exit("walkpath: no path")


def name_of(dx, dy):
    for k, v in DIRS.items():
        if v == (dx, dy):
            return k
    raise ValueError


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("seed", type=int)
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--island", type=int, default=None)
    ap.add_argument("--face", action="store_true")
    ap.add_argument("--frames-per-step", type=int, default=18)
    ap.add_argument("--facing", default="DOWN")
    a = ap.parse_args()
    grid = read_map(a.seed, a.island)
    src = tuple(int(v) for v in a.src.split(","))
    dst = tuple(int(v) for v in a.dst.split(","))
    if a.face:
        goals = {(dst[0] + dx, dst[1] + dy) for dx, dy in DIRS.values()}
        goals = {g for g in goals if grid.get(g, "#") not in BLOCKED}
    else:
        goals = {dst}
    path = [] if src in goals else bfs(grid, src, goals)
    facing = a.facing
    steps = []
    at = src
    for nxt in path:
        d = name_of(nxt[0] - at[0], nxt[1] - at[1])
        if d != facing:
            steps.append(f"{d},_*3")
            facing = d
        steps.append(f"{d},_*{a.frames_per_step - 1}")
        at = nxt
    if a.face:
        d = name_of(dst[0] - at[0], dst[1] - at[1])
        if d != facing:
            steps.append(f"{d},_*3")
            facing = d
    print(f"# walk {src} -> {at}, facing {facing}")
    print(",".join(steps))


if __name__ == "__main__":
    main()
