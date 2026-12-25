#!/usr/bin/env python3
"""THE SOAK: whole runs played by tools/autoplay.py, checked for PROPERTIES.

    tools/soak.py [--out DIR] [--only NAME[,NAME]] [--timeout S]

The gate checks mechanisms on built fixtures. This plays whole runs and asks
what should be true of any run, not what tick a thing happened on: someone
drinks before the first dusk, a fire is lit on day one, nobody dies of cold
where the site is warm, the colony sees N nights. A sim change that moves the
first drink by a hundred ticks leaves it green; one that stops anyone
drinking turns it red.

Runs go in parallel, each under a hard wall-clock limit (autoplay's own, and a
kill behind it). Each run's input log is kept as its repro: the script
replays the run exactly with `--script`, and one run is replayed here to
prove it. Exit 1 if any property fails.
"""
import argparse
import os
import re
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "build", "headless", "notice")
AUTOPLAY = os.path.join(ROOT, "tools", "autoplay.py")

DAY = 12000          # SIM_DAY_TICKS, world-scoped
DUSK = DAY // 2      # SIM_SUNSET_TICK: the first dusk is tick 6000
RUN_LIMIT = 150      # TUNE: seconds per run before autoplay stops playing
KILL_GRACE = 30      # and before this kills it

# name, seed, autoplay arguments, ticks, properties. The worlds are the old
# playtest worlds plus two warm ones (seed 3 tropical, seed 5 warm temperate,
# off `dev: site`). `nights2` is the colony seeing its second dawn: every run
# has so far starved early on day three, which is printed, not asserted.
# No `drown` run: its ignoring half came out the same run as way_home, and
# the drowning is asserted by the hand-authored drown playtests instead.
BASE = ["camp", "drink_by_dusk", "fire_day_one", "food_day_one", "drink_taken",
        "rallied_works", "nights2", "no_hang"]
RUNS = [
    ("first_tide", 7, [], 30000, BASE),
    ("way_home", 27, [], 30000, BASE + ["heard_way_home"]),
    ("mixed_coast", 7, ["--island", "0"], 30000, BASE),
    ("warm_tropic", 3, [], 30000, BASE + ["no_cold_warm"]),
    ("warm_temperate", 5, [], 30000, BASE + ["no_cold_warm"]),
]
REPLAY = "first_tide"   # the run whose input log is replayed to prove it


class Run:
    """One finished run's log, read for the properties."""

    def __init__(self, log):
        self.lines = log.splitlines()
        self.ticks = 0
        for l in self.lines:
            m = re.match(r"dev: (?:status|end) tick (\d+)", l)
            if m:
                self.ticks = max(self.ticks, int(m.group(1)))

    def grep(self, pat):
        return [l for l in self.lines if re.search(pat, l)]

    def first_tick(self, pat):
        for l in self.lines:
            if re.search(pat, l):
                m = re.search(r"tick (\d+)", l)
                if m:
                    return int(m.group(1))
        return None

    def fell(self):
        return self.first_tick(r"^flow: FALL")

    def deaths(self):
        """Deaths by cause, off the last `dev: needs` line."""
        for l in reversed(self.lines):
            m = re.search(r"died (\d+)/(\d+)/(\d+)/(\d+)/(\d+)", l)
            if m and l.startswith("dev: needs"):
                v = [int(x) for x in m.groups()]
                return dict(drowned=v[0], hunger=v[1], cold=v[2], exhaust=v[3],
                            thirst=v[4])
        return dict(drowned=0, hunger=0, cold=0, exhaust=0, thirst=0)

    def site(self):
        for l in self.lines:
            m = re.match(r"dev: site temp (\d+) ceil (\d+) climate (\w+)", l)
            if m:
                return int(m.group(1)), int(m.group(2)), m.group(3)
        return None

    def food_first_stocked(self):
        """First tick the colony's store (cockles + samphire, `dev: needs`'s
        `food X/Y`) holds any food at all. It once stayed 0 all run in every soak
        colony, when a roleless newcomer worked no marked job; now no role
        makes a newcomer a general hand, and the harness gives it none."""
        for l in self.lines:
            m = re.match(r"dev: needs tick (\d+) .*food (\d+)/(\d+)", l)
            if m and (int(m.group(2)) + int(m.group(3))) > 0:
                return int(m.group(1))
        return None


def prop(name, run, info):
    """(ok, what was seen)."""
    if name == "camp":
        got = run.grep(r"^camp: placed at")
        return bool(got), got[0] if got else "no camp placed"
    if name == "drink_by_dusk":
        t = run.first_tick(r"^dev: drink pawn")
        return (t is not None and t < DUSK), "first drink at tick %s (dusk %d)" % (t, DUSK)
    if name == "fire_day_one":
        t = run.first_tick(r"^fire: lit")
        if t is None:
            t = run.first_tick(r"^event: tick \d+ FIRE_LIT")
        return (t is not None and t < DAY), "first fire at tick %s" % t
    if name == "food_day_one":
        t = run.food_first_stocked()
        return (t is not None and t < DAY), "food first in store at tick %s (day %d)" % (
            t, DAY)
    if name == "rallied_works":
        # A newcomer with no role works: someone rallied, still with
        # no role, takes a marked food job (the game's --events `work:` line).
        rallied = run.grep(r"^rally: pawn \d+ joined")
        got = run.grep(r"^work: pawn [1-9]\d* roles 0 joined 1 first (RAKE|GATHER) ")
        return (bool(rallied) and bool(got)), "%d rallied; %s" % (
            len(rallied), got[0] if got else "no roleless colonist took a food job")
    if name == "drink_taken":
        # A drink chosen from the menu is a drink taken: the harness
        # used to open the menu mid-step and press DRINK two tiles past the
        # water.
        chosen = [int(re.search(r"tick (\d+)", l).group(1))
                  for l in run.grep(r"^verb: DRINK")]
        taken = set(int(re.search(r"tick (\d+)", l).group(1))
                    for l in run.grep(r"^leader: DRINK at tick"))
        lost = [t for t in chosen if t not in taken]
        return (bool(chosen) and not lost), "%d chosen, %d not taken %s" % (
            len(chosen), len(lost), lost[:5])
    if name == "no_cold_warm":
        site = run.site()
        if site is None:
            return False, "no dev: site line"
        temp, ceil, climate = site
        if temp < ceil or climate == "arid":
            return False, "not a warm site (%d < %d or arid)" % (temp, ceil)
        cold = run.deaths()["cold"] + len(run.grep(r"DIED OF COLD"))
        return cold == 0, "site %d (%s), %d cold deaths" % (temp, climate, cold)
    if name == "heard_way_home":
        got = run.grep(r"^alert: WAY_HOME_CLOSING")
        return bool(got), "%d heard" % len(got)
    if name == "no_hang":
        return info["rc"] == 0 and not info["killed"], "autoplay rc %s in %.1fs" % (
            info["rc"], info["wall"])
    if name.startswith("nights"):
        n = int(name[len("nights"):])
        f = run.fell()
        ok = run.ticks >= n * DAY and (f is None or f >= n * DAY)
        return ok, "ran to %d, fell at %s" % (run.ticks, f)
    return False, "unknown property %s" % name


def replay_matches(out, name, seed, args, log):
    """The input log played back with --script gives the same run."""
    d = os.path.join(out, name + "_replay")
    os.makedirs(d, exist_ok=True)
    link = os.path.join(d, "assets")
    if not os.path.exists(link):
        os.symlink(os.path.join(ROOT, "assets"), link)
    for f in ("save.dat", "chronicle.bin"):
        if os.path.exists(os.path.join(d, f)):
            os.remove(os.path.join(d, f))
    script = os.path.join(out, name, "%s_%d_4.script" % (name, seed))
    island = ["--island", args[args.index("--island") + 1]] if "--island" in args else []
    cmd = [BIN, "--seed", str(seed)] + island + \
          ["--dev-where", "--dev-fullmap", "--events", "--dev-fast-forward",
           "--script", "@" + script]
    try:
        got = subprocess.run(cmd, cwd=d, capture_output=True, text=True,
                             timeout=RUN_LIMIT).stdout
    except subprocess.TimeoutExpired:
        return False, "replay timed out"

    def key(text):
        return [l for l in text.splitlines()
                if re.match(r"(leader|fire|camp|flow|rally|verb|designate): ", l)]
    a, b = key(log), key(got)
    return a == b, "%d milestone lines, %s" % (len(a), "identical" if a == b
                                               else "DIFFER")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "build", "soak"))
    ap.add_argument("--only", default="")
    ap.add_argument("--timeout", type=int, default=RUN_LIMIT)
    a = ap.parse_args()
    only = set(x for x in a.only.split(",") if x)
    runs = [r for r in RUNS if not only or r[0] in only]
    t0 = time.monotonic()
    procs = {}
    for name, seed, args, ticks, _ in runs:
        d = os.path.join(a.out, name)
        os.makedirs(d, exist_ok=True)
        cmd = [sys.executable, AUTOPLAY, str(seed), "4", "--tag", name, "--out", d,
               "--ticks", str(ticks), "--timeout", str(a.timeout)] + args
        procs[name] = (subprocess.Popen(cmd, stdout=open(os.path.join(d, "out"), "w"),
                                        stderr=open(os.path.join(d, "err"), "w"),
                                        start_new_session=True), time.monotonic())
    info = {}
    left = dict(procs)
    while left:
        for name, (p, started) in list(left.items()):
            rc = p.poll()
            killed = False
            if rc is None and time.monotonic() - started > a.timeout + KILL_GRACE:
                os.killpg(p.pid, 9)
                rc = p.wait()
                killed = True
            if rc is not None:
                info[name] = dict(rc=rc, killed=killed, wall=time.monotonic() - started)
                del left[name]
        time.sleep(0.2)
    failed = 0
    for name, seed, args, ticks, props in runs:
        d = os.path.join(a.out, name)
        logs = [f for f in os.listdir(d) if f.endswith(".log")]
        log = open(os.path.join(d, logs[0])).read() if logs else ""
        run = Run(log)
        fate = run.fell()
        print("   soak %s (seed %d%s): to tick %d, %s, %.0fs" % (
            name, seed, " " + " ".join(args) if args else "", run.ticks,
            "fell at %d" % fate if fate is not None else "standing",
            info[name]["wall"]))
        checks = [(p,) + prop(p, run, info[name]) for p in props]
        if name == REPLAY and log:
            checks.append(("replays",) + replay_matches(a.out, name, seed, args, log))
        for p, ok, what in checks:
            print("     %s %-14s %s" % ("ok  " if ok else "FAIL", p, what))
            failed += 0 if ok else 1
    print("   soak: %d runs, %d failed properties, %.0fs wall" % (
        len(runs), failed, time.monotonic() - t0))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
