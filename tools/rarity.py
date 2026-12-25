#!/usr/bin/env python3
"""How rare is each deed? Measured, never guessed; sets no thresholds.

    tools/rarity.py [--out DIR] [--doc FILE] [--timeout S] [--jobs N]

Plays the soak's five worlds plus seeds 1-20 at soak length (headless, through
tools/autoplay.py, `--events`), then counts each deed per colonist from the
`deed:` lines. The deed kinds come from the game's own registry
(`notice --dump-deeds`, read off DEEDS[] in src/chronicle/deed.c), so a
new deed needs no edit here.

Per deed: share of colonists who earned it at least once; share of runs where
it fired at all; median count per earner. Then the believers' belief at run
end. Colonists in a run = the last `joined` the run reported (the leader and
everyone who joined), raised to the number of distinct pawns that earned any
deed if that is ever larger.
"""
import argparse
import os
import re
import statistics
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
import soak  # noqa: E402  the five worlds live there, once

BIN = soak.BIN
EXTRA_SEEDS = range(1, 21)
TICKS = 30000        # soak length


def registry():
    out = subprocess.run([BIN, "--dump-deeds"], capture_output=True, text=True,
                         check=True).stdout
    kinds = re.findall(r"^deedlist: (.+) has_target \d+$", out, re.M)
    if not kinds:
        sys.exit("rarity: --dump-deeds listed no deeds")
    return kinds


def run_list():
    runs = [(n, s, a, t) for n, s, a, t, _ in soak.RUNS]
    have = set((s, tuple(a)) for _, s, a, _ in runs)
    for s in EXTRA_SEEDS:
        if (s, ()) not in have:      # same seed, same args is the same run
            runs.append(("seed%d" % s, s, [], TICKS))
    return runs


def play(runs, out, timeout, jobs):
    """Every run under autoplay, `jobs` at a time. Returns name -> log text."""
    todo, live, logs = list(runs), {}, {}
    while todo or live:
        while todo and len(live) < jobs:
            name, seed, args, ticks = todo.pop(0)
            d = os.path.join(out, name)
            os.makedirs(d, exist_ok=True)
            cmd = [sys.executable, soak.AUTOPLAY, str(seed), "4", "--tag", name,
                   "--out", d, "--ticks", str(ticks), "--timeout", str(timeout)] + args
            p = subprocess.Popen(cmd, stdout=open(os.path.join(d, "out"), "w"),
                                 stderr=open(os.path.join(d, "err"), "w"),
                                 start_new_session=True)
            live[name] = (p, time.monotonic(), d)
        for name, (p, t0, d) in list(live.items()):
            rc = p.poll()
            if rc is None and time.monotonic() - t0 > timeout + soak.KILL_GRACE:
                os.killpg(p.pid, 9)
                p.wait()
                rc = -9
            if rc is not None:
                logs_ = [f for f in os.listdir(d) if f.endswith(".log")]
                logs[name] = open(os.path.join(d, logs_[0])).read() if logs_ else ""
                del live[name]
        time.sleep(0.2)
    return logs


def read_run(log, kinds):
    counts = {k: {} for k in kinds}        # kind -> pawn -> count
    joined, belief, ticks = 0, {}, 0
    for l in log.splitlines():
        m = re.match(r"deed: (.+) pawn (-?\d+) target", l)
        if m and m.group(1) in counts and int(m.group(2)) >= 0:
            c = counts[m.group(1)]
            c[int(m.group(2))] = c.get(int(m.group(2)), 0) + 1
            continue
        m = re.match(r"belief: pawn (\d+) origin (\d+) belief (\d+)", l)
        if m:
            belief[int(m.group(1))] = (int(m.group(2)), int(m.group(3)))
            continue
        m = re.match(r"dev: status tick (\d+) .*? joined (\d+)", l)
        if m:
            ticks, joined = int(m.group(1)), int(m.group(2))
    earners = set(p for c in counts.values() for p in c)
    return dict(counts=counts, colonists=max(joined, len(earners)),
                belief=belief, ticks=ticks)


def pct(a, b):
    return "%.1f%%" % (100.0 * a / b) if b else "n/a"


def table(kinds, res):
    colonists = sum(r["colonists"] for r in res.values())
    rows = ["| deed | colonists who earned it | runs where it fired | median count per earner |",
            "|---|---|---|---|"]
    for k in kinds:
        earned = sum(len(r["counts"][k]) for r in res.values())
        fired = sum(1 for r in res.values() if r["counts"][k])
        per = [n for r in res.values() for n in r["counts"][k].values()]
        med = ("%g" % statistics.median(per)) if per else "n/a"
        rows.append("| %s | %s (%d of %d) | %s (%d of %d) | %s |" % (
            k, pct(earned, colonists), earned, colonists,
            pct(fired, len(res)), fired, len(res), med))
    return "\n".join(rows)


def belief_lines(res):
    out = ["| run | pawn | origin | belief at run end |", "|---|---|---|---|"]
    n = 0
    for name, r in res.items():
        for p, (o, b) in sorted(r["belief"].items()):
            out.append("| %s | %d | %d | %d |" % (name, p, o, b))
            n += 1
    if n == 0:
        out.append("| (no believer appeared in any run) | | | |")
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "rarity"))
    ap.add_argument("--doc", default=os.path.join(ROOT, "docs", "rarity-2026-09-29.md"))
    ap.add_argument("--timeout", type=int, default=soak.RUN_LIMIT)
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    a = ap.parse_args()
    kinds = registry()
    runs = run_list()
    logs = play(runs, a.out, a.timeout, a.jobs)
    res = {n: read_run(logs[n], kinds) for n, _, _, _ in runs}
    h = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT,
                       capture_output=True, text=True).stdout.strip()
    short = [n for n, r in res.items() if r["ticks"] < TICKS - 1000]
    doc = ["# Deed rarity, 2026-09-29", "",
           "measured, this build %s" % h, "",
           "%d runs at %d ticks, headless: the soak's five worlds plus seeds 1-20 "
           "(a seed the soak already plays with the same arguments, 3, 5 and 7, "
           "is counted once). %d colonists in all. Deed kinds are read off the "
           "game's registry (`--dump-deeds`). No thresholds are set here; the "
           "edges are set by hand." % (len(res), TICKS,
                                       sum(r["colonists"] for r in res.values())),
           "", table(kinds, res), "",
           "## Belief of the believers at run end", "", belief_lines(res), ""]
    if short:
        doc += ["Runs that reported under %d ticks (stopped early): %s." % (
            TICKS - 1000, ", ".join("%s (%d)" % (n, res[n]["ticks"]) for n in short)), ""]
    open(a.doc, "w").write("\n".join(doc))
    print("\n".join(doc))


if __name__ == "__main__":
    main()
