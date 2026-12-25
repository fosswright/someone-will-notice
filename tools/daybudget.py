#!/usr/bin/env python3
"""tools/daybudget.py -- where a colony's day goes, and what it produces.

    python3 tools/daybudget.py [LOG...]        # default: the three make playtest logs

READS THE GAME'S OWN dev: OUTPUT AND NOTHING ELSE. Every number below is a
field the sim already prints under `--dev-where`, differenced across day
boundaries; nothing is inferred from the end state and nothing new was added
to src/. A day is SIM_DAY_TICKS (12,000), so a 29,700-tick run is two days and
a half -- two or three readings, reported as readings and never averaged into
one.

WHAT IT CAN SEE, AND WHAT IT CANNOT. `dev: status`'s `ptime` is the colonists'
hours in six buckets, and it EXCLUDES THE LEADER by construction ("his hours
are the player's"), so the colonist table is the two non-leader pawns. Sleep,
eating, warming and the walk to any of them are ONE bucket (PTIME_NEED): the
sim does not print them apart, so this script does not pretend to. The
leader's own day is reconstructed from his `leader step:` trace and his
`leader:` verbs, which is a different instrument with different resolution,
and it is kept in its own table for that reason.

THE DENOMINATOR IS THE ptime TOTAL ITSELF. One tick of every living, joined,
non-leader pawn lands in exactly one bucket, so the six sum to the
colonist-ticks the colony actually had. (Checked against the rally ticks: on
first_tide at 29,600 the sum is 46,558 and (29,600-2,673)+(29,600-9,969) is
46,558.)

Night and day are split by the sim's own `dark` field. `dev: needs`
prints `dark` (0 daylight .. SIM_NIGHT_STEPS moonless-dark) on the same
200-tick sample as `dev: status`'s `ptime` -- both are printed by one call
gated by one modulo check, so the two sample lists are the same ticks in the
same order and nothing has to be matched up by eye. A ptime delta between two
samples is charged to NIGHT if the LATER sample's `dark` is above zero, DAY
otherwise; no sunset tick is hardcoded anywhere in this file, so a dusk that
lands mid-sample is wherever the sample's own end was, not wherever this
script assumed it would be.
"""

import re
import sys
from pathlib import Path

DAY = 12000                      # SIM_DAY_TICKS
PTIME = ("danger", "need", "haul", "walk", "work", "idle")
# From sim.h, and used only where a derived number is LABELLED as derived.
HUNGER_PER_DAY = 375             # SIM_HUNGER_PER_DAY
EAT_RAW = 200                    # SIM_EAT_RAW
RAKE_YIELD = 4                   # SIM_RAKE_YIELD, cockles from one bed
GATHER_YIELD = 3                 # SIM_GATHER_YIELD, samphire from one patch
# Two walking clocks, and conflating them gives a wrong colony budget.
# A COLONIST spends `move_wait` once per SIM TICK, so a dry tile costs it
# SIM_MOVE_TICKS at 1x, 4x and 16x alike. THE LEADER is paced: `leader_walk`
# runs once per tick BATCH, so his tile costs SIM_MOVE_TICKS x the speed the
# player is holding -- 5 ticks at 1x and 80 at 16x. Taking the leader's
# measured 24-tick step at 4x and multiplying it by three people is wrong: two
# of those three never pay it.
MOVE_TICKS = 5                   # SIM_MOVE_TICKS: a COLONIST's dry tile, any speed
DRINKS_PER_DAY = 2               # SIM_THIRST_PER_DAY's own comment: two trips
COLONY = 3                       # SIM_COLONY_PAWNS
COLONISTS = COLONY - 1           # ... minus the leader, who is the player
DEFAULT_LOGS = ("build/playtest/first_tide/log",
                "build/playtest/way_home/log",
                "build/playtest/mixed_coast/log")

# A designation's verb, and which material it is a round for.
FLATS_VERBS = ("RAKE", "GATHER", "DIG", "CUT")
MATERIAL_OF = {"DIG": "clay", "CUT": "reed", "RAKE": "cockles",
               "GATHER": "samphire", "CHOP": "wood", "QUARRY": "stone"}

RE_TIDE_TICK = re.compile(r"^dev: tide tick (\d+)")
RE_STATUS = re.compile(r"^dev: status tick (\d+) ")
RE_NEEDS = re.compile(r"^dev: needs tick (\d+) ")
RE_STEP = re.compile(r"^leader step: (\d+) ticks, begun on depth \d+, now (-?\d+),(-?\d+)")
RE_RALLY = re.compile(r"^rally: pawn (\d+) joined at tick (\d+)")
RE_DESIG = re.compile(r"^designate: (\w+) marks (\d+) tile\(s\), (\d+) clay bed\(s\) \(tick (\d+)\)")
RE_VERB = re.compile(r"^verb: ([A-Z ]+) \(tick (\d+)\)")
RE_MENU_VERB = re.compile(r"^menu: VERB ([A-Z/ ]+) \(tick (\d+)\)")
RE_LEADER_ACT = re.compile(r"^leader: (EAT|DRINK|SLEEP|WARM) at tick (\d+)")
RE_LEADER_DIED = re.compile(r"^leader: (DIED OF \w+|DROWNED) at tick (\d+)")
RE_FIRE_LIT = re.compile(r"^fire: lit at (\d+),(\d+) tick (\d+)")
RE_WORLD = re.compile(r"^world: (.*)$")
RE_SEED = re.compile(r"^seed (\d+)")
# sim.night_slips, printed ONCE at exit (main.c's report_run) --
# a run total, not a per-night count. SIM_NIGHT_SLIP_EVERY's own footing cost.
RE_SLIPS = re.compile(r"(\d+) slips in the dark")


def _fields(line):
    """dev: lines are label-then-values. Read by label, never by position:
    four regexes in autoplay.py read `dev: status` positionally and that is
    exactly the place a playtest breaks when a field is appended."""
    out = {}
    toks = line.split()
    for i, t in enumerate(toks):
        if i + 1 < len(toks):
            out.setdefault(t, toks[i + 1])
    return out, toks


def _slash(text, n):
    parts = text.split("/")
    if len(parts) != n:
        raise ValueError("wanted %d slashed values, got %r" % (n, text))
    return [int(p) for p in parts]


class Run:
    def __init__(self, path):
        self.path = Path(path)
        self.name = self.path.parent.name
        self.seed = None
        self.world = None
        self.status = []       # (tick, dict)
        self.needs = []        # (tick, dict)
        self.steps = []        # (tick, ticks_on_previous_tile, col, row)
        self.rally = []        # (tick, pawn)
        self.desig = []        # (tick, verb, tiles, claybeds)
        self.verbs = []        # (tick, verb)
        self.menus = []        # (tick, [verb, ...])
        self.acts = []         # (tick, EAT|DRINK|SLEEP|WARM)
        self.death = None      # (tick, cause)
        self.fires = []        # (tick, col, row)
        self.last_tick = 0
        self.night_slips = None  # whole-run total, from the exit report line
        self._read()

    def _read(self):
        tick = 0
        with self.path.open() as fh:
            for line in fh:
                line = line.rstrip("\n")
                m = RE_TIDE_TICK.match(line)
                if m:
                    # dev: tide prints EVERY tick, so it timestamps the lines
                    # that carry no tick of their own.
                    tick = int(m.group(1))
                    self.last_tick = tick
                    continue
                if line.startswith("dev: status tick "):
                    m = RE_STATUS.match(line)
                    self.status.append((int(m.group(1)), self._status(line)))
                elif line.startswith("dev: needs tick "):
                    m = RE_NEEDS.match(line)
                    self.needs.append((int(m.group(1)), self._needs(line)))
                elif line.startswith("leader step:"):
                    m = RE_STEP.match(line)
                    self.steps.append((tick, int(m.group(1)),
                                       int(m.group(2)), int(m.group(3))))
                elif line.startswith("rally: "):
                    m = RE_RALLY.match(line)
                    if m:
                        self.rally.append((int(m.group(2)), int(m.group(1))))
                elif line.startswith("designate: "):
                    m = RE_DESIG.match(line)
                    if m:
                        self.desig.append((int(m.group(4)), m.group(1),
                                           int(m.group(2)), int(m.group(3))))
                elif line.startswith("verb: "):
                    m = RE_VERB.match(line)
                    if m:
                        self.verbs.append((int(m.group(2)), m.group(1).strip()))
                elif line.startswith("menu: VERB "):
                    m = RE_MENU_VERB.match(line)
                    if m:
                        self.menus.append((int(m.group(2)),
                                           m.group(1).strip().split("/")))
                elif line.startswith("leader: "):
                    m = RE_LEADER_ACT.match(line)
                    if m:
                        self.acts.append((int(m.group(2)), m.group(1)))
                    m = RE_LEADER_DIED.match(line)
                    if m:
                        self.death = (int(m.group(2)), m.group(1))
                elif line.startswith("fire: lit "):
                    m = RE_FIRE_LIT.match(line)
                    if m:
                        self.fires.append((int(m.group(3)), int(m.group(1)),
                                           int(m.group(2))))
                elif line.startswith("seed "):
                    self.seed = int(RE_SEED.match(line).group(1))
                elif line.startswith("world: "):
                    self.world = RE_WORLD.match(line).group(1)
                elif "slips in the dark" in line:
                    m = RE_SLIPS.search(line)
                    if m:
                        self.night_slips = int(m.group(1))

    @staticmethod
    def _status(line):
        f, toks = _fields(line)
        d = {}
        d["camp_have"] = _slash(f["have"], 4)        # wood/clay/reed/stone
        d["stock"] = _slash(f["stock"], 4)
        d["progress"] = int(f["progress"])
        d["joined"] = int(f["joined"])
        d["ptime"] = dict(zip(PTIME, _slash(f["ptime"], 6)))
        # the wood ledger: "wood cut C drift D camp X hearth H burnt B"
        i = toks.index("wood")
        d["wood_cut"] = int(toks[i + 2])
        d["wood_drift"] = int(toks[i + 4])
        d["wood_to_camp"] = int(toks[i + 6])
        d["wood_to_hearth"] = int(toks[i + 8])
        d["hearth_burnt"] = int(toks[i + 10])
        return d

    @staticmethod
    def _needs(line):
        f, _ = _fields(line)
        d = {}
        d["leader"] = _slash(f["leader"], 4)          # hunger/warmth/rest/thirst
        d["food"] = _slash(f["food"], 2)              # cockles/samphire in stock
        d["hearth"] = int(f["hearth"])
        d["died"] = _slash(f["died"], 5)
        d["weary"] = int(f["weary"])
        d["flats"] = int(f["flats"])
        fire_tile, fire_fuel = f["fire"].split("/")
        d["fire_tile"] = int(fire_tile)
        d["fire_fuel"] = int(fire_fuel)
        d["seep"] = f["seep"]
        # day_tick/dark/moon: sim.c's own light level, not derived.
        d["day_tick"] = int(f["day"])
        d["dark"] = int(f["dark"])
        d["moon"] = int(f["moon"])
        return d

    # ---- days ------------------------------------------------------------
    def days(self):
        """[(day_index, first_tick, last_tick)], the last one short."""
        out = []
        d = 0
        while d * DAY < self.last_tick:
            out.append((d, d * DAY, min((d + 1) * DAY - 1, self.last_tick)))
            d += 1
        return out

    def sample_at(self, rows, tick):
        """The last sample at or before `tick`, or None."""
        best = None
        for t, v in rows:
            if t <= tick:
                best = (t, v)
            else:
                break
        return best

    def ptime_span(self, lo, hi):
        """ptime accumulated in (lo, hi]. Day boundaries are multiples of the
        200-tick sample period, so this is exact at them."""
        a = self.sample_at(self.status, lo)
        b = self.sample_at(self.status, hi)
        if b is None:
            return None
        base = a[1]["ptime"] if a else dict.fromkeys(PTIME, 0)
        return {k: b[1]["ptime"][k] - base[k] for k in PTIME}

    def status_span(self, lo, hi, key):
        a = self.sample_at(self.status, lo)
        b = self.sample_at(self.status, hi)
        if b is None:
            return None
        return b[1][key] - (a[1][key] if a else 0)

    # ---- the leader ------------------------------------------------------
    def steps_in(self, lo, hi):
        return [s for s in self.steps if lo < s[0] <= hi]

    def tile_at(self, tick):
        here = None
        for t, _n, c, r in self.steps:
            if t <= tick:
                here = (c, r)
            else:
                break
        return here

    def act_trips(self, act):
        """Generalised from `water_trips` (DRINK only) to any of the
        leader's need acts, DRINK or EAT, so a food walk is read by the same
        instrument as a water walk rather than a second one invented for it.

        The tile is where he stood when the act happened. The outbound leg is
        the run of steps immediately before it that were closing on that
        tile, and the return leg is the run immediately after that were
        leaving it; each ends at the first step that turned round. That is a
        heuristic and is named as one -- the sim does not log an errand's
        start -- but on a trace where every step is one tile (asserted below)
        it recovers the walk a person would point at."""
        def cheb(a, b):
            return max(abs(a[0] - b[0]), abs(a[1] - b[1]))

        trips = []
        for tick, a in self.acts:
            if a != act:
                continue
            seep = self.tile_at(tick)
            if seep is None:
                continue
            idx = max([i for i, s in enumerate(self.steps) if s[0] <= tick] or [-1])
            # A leg ENDS where the walk turned round, not where the distance
            # stopped falling: a diagonal path holds its Chebyshev distance on
            # the steps that only move the minor axis, and treating those as
            # the turn cut every trip to two tiles.
            out_tiles = out_ticks = 0
            i = idx
            while i > 0:
                here = (self.steps[i][2], self.steps[i][3])
                prev = (self.steps[i - 1][2], self.steps[i - 1][3])
                if cheb(here, seep) > cheb(prev, seep):
                    break
                out_tiles += 1
                out_ticks += self.steps[i][1]
                i -= 1
            back_tiles = back_ticks = 0
            i = idx + 1
            while i < len(self.steps):
                here = (self.steps[i][2], self.steps[i][3])
                prev = (self.steps[i - 1][2], self.steps[i - 1][3])
                if cheb(here, seep) < cheb(prev, seep):
                    break
                back_tiles += 1
                back_ticks += self.steps[i][1]
                i += 1
            trips.append({"tick": tick, "seep": seep,
                          "out_tiles": out_tiles, "out_ticks": out_ticks,
                          "back_tiles": back_tiles, "back_ticks": back_ticks})
        return trips

    def step_cost(self):
        """What one of the leader's tiles cost, measured. The median
        of his logged steps, so a tile he stood on while a menu was open does
        not move it. It is a function of the speed the player was holding --
        5 ticks at 1x, 20 at 4x, 80 at 16x -- and it is HIS and not the
        colony's, which walks on sim time and pays MOVE_TICKS at any speed."""
        if not self.steps:
            return None
        xs = sorted(s[1] for s in self.steps[1:] or self.steps)
        return xs[len(xs) // 2]

    def last_tick_of(self, bucket):
        """The last 200-tick sample in which `bucket` went up at all. For
        `work` that is the moment the colony ran out of marked work, which is
        the number the idle column is really about -- an onset defined as
        "every tick idle" never arrives, because a colonist with nothing to do
        still eats."""
        prev = None
        last = None
        for t, v in self.status:
            if prev is not None and v["ptime"][bucket] > prev[1]["ptime"][bucket]:
                last = t
            prev = (t, v)
        return last

    def check_trace(self):
        """Every logged step must be one tile. A frame-sampled trace could
        skip tiles under fast-forward and silently undercount the walk; this
        is the assertion that says it does not."""
        bad = 0
        for i in range(1, len(self.steps)):
            _, _, c0, r0 = self.steps[i - 1]
            _, _, c1, r1 = self.steps[i]
            if max(abs(c1 - c0), abs(r1 - r0)) != 1:
                bad += 1
        return bad

    # ---- night --------------------------------------------------
    def night_windows(self):
        """One entry per day this run has samples for: (day, lo, hi, dusk,
        dawn). `dusk` is the first tick THAT DAY `dev: needs`' own `dark`
        field read above zero. `dawn` is the first tick AFTER dusk, in
        either this day or the next, that read zero again -- dawn lands on
        the next day's own first sample (the day boundary is the dawn, by
        construction of SIM_DAY_TICKS), so it is searched past `hi` rather
        than truncated there, or a real dawn would print as still open.
        `dawn` is None only when the run's samples end, or the colony died,
        before dawn came. No sunset tick is assumed anywhere here."""
        out = []
        for d, lo, hi in self.days():
            dusk = None
            for t, v in self.needs:
                if (t <= lo) or (t > hi):
                    continue
                if v["dark"] > 0:
                    dusk = t
                    break
            dawn = None
            if dusk is not None:
                for t, v in self.needs:
                    if t <= dusk:
                        continue
                    if v["dark"] == 0:
                        dawn = t
                        break
            out.append((d, lo, hi, dusk, dawn))
        return out

    def ptime_night_day(self, lo, hi):
        """`ptime_span`'s (lo, hi] delta, split into a DAY dict and a NIGHT
        dict by the `dark` reading (`dev: needs`) of the sample each delta
        ENDS on -- so a dusk or dawn inside one 200-tick sample lands
        wherever that sample's end was, the same rule `night_windows` uses."""
        day_acc = dict.fromkeys(PTIME, 0)
        night_acc = dict.fromkeys(PTIME, 0)
        base = None
        for (st_t, st_v), (_nd_t, nd_v) in zip(self.status, self.needs):
            if st_t > hi:
                break
            if st_t <= lo:
                base = st_v["ptime"]
                continue
            if base is None:
                base = dict.fromkeys(PTIME, 0)
            acc = night_acc if nd_v["dark"] > 0 else day_acc
            for k in PTIME:
                acc[k] += st_v["ptime"][k] - base[k]
            base = st_v["ptime"]
        return day_acc, night_acc

    def scalar_night_day(self, lo, hi, key):
        """A single `dev: status` field's (lo, hi] delta, split the same way
        as `ptime_night_day`. Used for `hearth_burnt` -- ticks the FIRE
        ITSELF burned, which is measured; how long any pawn stood beside it
        is not printed anywhere and is not guessed at here."""
        day_v = 0
        night_v = 0
        base = None
        for (st_t, st_v), (_nd_t, nd_v) in zip(self.status, self.needs):
            if st_t > hi:
                break
            if st_t <= lo:
                base = st_v[key]
                continue
            if base is None:
                base = 0
            delta = st_v[key] - base
            if nd_v["dark"] > 0:
                night_v += delta
            else:
                day_v += delta
            base = st_v[key]
        return day_v, night_v

    def death_night(self):
        """None if nobody died. Otherwise (day_index, dark_at_death,
        during_night) off the last `needs` sample at or before the death
        tick -- the same `dark` field the rest of this section reads."""
        if self.death is None:
            return None
        tick, _cause = self.death
        s = self.sample_at(self.needs, tick)
        dark = s[1]["dark"] if s else None
        return (tick // DAY, dark, bool(dark))


# ---- tables ---------------------------------------------------------------

def pct(n, d):
    return "-" if d <= 0 else "%d%%" % ((n * 100 + d // 2) // d)


def table(head, rows):
    out = ["| " + " | ".join(head) + " |",
           "|" + "|".join(["---"] * len(head)) + "|"]
    for r in rows:
        out.append("| " + " | ".join(str(c) for c in r) + " |")
    return "\n".join(out)


def day_label(d, lo, hi):
    return "day %d (%s-%s)" % (d + 1, f"{lo:,}", f"{hi:,}")


def report_run(run):
    say = print
    say("## %s" % run.name)
    say("")
    joined = ", ".join("pawn %d at %s" % (p, f"{t:,}") for t, p in run.rally)
    last_input = max((t for t, _ in run.verbs), default=0)
    say("- seed %s; %s" % (run.seed, run.world))
    say("- ran to tick %s (%.2f days); %d leader steps, %d off by more than one tile"
        % (f"{run.last_tick:,}", run.last_tick / DAY, len(run.steps), run.check_trace()))
    say("- joined: %s" % (joined or "nobody"))
    say("- last player input: tick %s. **Everything after it is an unattended game.**"
        % f"{last_input:,}")
    last_mark = max((t for t, _v, _n, _b in run.desig), default=0)
    last_work = run.last_tick_of("work")
    say("- last designation: tick %s; the colonists' last tick of work: tick %s "
        "-- **%s ticks of work out of one morning's marking**"
        % (f"{last_mark:,}",
           f"{last_work:,}" if last_work else "never",
           f"{last_work - last_mark:,}" if last_work else "-"))
    if run.death:
        say("- %s at tick %s" % (run.death[1].lower(), f"{run.death[0]:,}"))
    say("- fires lit: %s" % (", ".join("tick %d at %d,%d" % (t, c, r)
                                       for t, c, r in run.fires) or "**none**"))
    # A night is FULL when this run's samples show both a dusk and
    # the dawn after it (`dark` back to 0) AND the leader was still alive at
    # that dawn -- the run keeps sampling after a death, so a dawn logged
    # after tick T is not evidence anyone was there to see it.
    nights = run.night_windows()
    full_nights = sum(1 for _d, _lo, _hi, dusk, dawn in nights
                       if (dusk is not None) and (dawn is not None)
                       and ((run.death is None) or (run.death[0] >= dawn)))
    if run.death:
        dn = run.death_night()
        say("- **%d full night(s) survived** (dusk to dawn on `dev: needs`' "
            "`dark`); died %s of day %d."
            % (full_nights, "during the night" if dn[2] else "in daylight",
               dn[0] + 1))
    else:
        say("- **%d full night(s) survived**; still alive when the run's "
            "samples end at tick %s." % (full_nights, f"{run.last_tick:,}"))
    say("")

    # 1. the colonists' day
    say("### Where the two colonists' hours went")
    say("")
    rows = []
    for d, lo, hi in run.days():
        p = run.ptime_span(lo - 1 if lo else -1, hi)
        if p is None:
            continue
        tot = sum(p.values())
        rows.append([day_label(d, lo, hi), f"{tot:,}"] +
                    ["%s (%s)" % (f"{p[k]:,}", pct(p[k], tot)) for k in PTIME])
    say(table(["", "colonist-ticks"] + list(PTIME), rows))
    say("")
    say("`need` is eating, drinking, warming, sleeping AND the walk to any of "
        "them: one bucket in the sim, one column here. `danger` is the tide "
        "and the bell. The leader is not in this table.")
    say("")

    # 2. the ledger
    say("### The ledger")
    say("")
    rows = []
    for d, lo, hi in run.days():
        prev = lo - 1 if lo else -1
        b = run.sample_at(run.status, hi)
        n = run.sample_at(run.needs, hi)
        if b is None or n is None:
            continue
        cut = run.status_span(prev, hi, "wood_cut")
        drift = run.status_span(prev, hi, "wood_drift")
        to_camp = run.status_span(prev, hi, "wood_to_camp")
        to_hearth = run.status_span(prev, hi, "wood_to_hearth")
        burnt = run.status_span(prev, hi, "hearth_burnt")
        rows.append([day_label(d, lo, hi), cut, drift, to_camp, to_hearth, burnt,
                     "%d/%d/%d/%d" % tuple(b[1]["camp_have"]),
                     "%d/%d/%d/%d" % tuple(b[1]["stock"]),
                     "%d/%d" % tuple(n[1]["food"])])
    say(table(["", "wood felled", "wood drifted", "wood to camp",
               "wood to fire", "fire ticks burnt", "camp w/c/r/s (end of day)",
               "stock w/c/r/s", "food C/S in stock"], rows))
    say("")
    say("Wood, the camp's bill and the stone are counted by the sim itself. "
        "FOOD IS NOT: `food` is what is lying on a stockpile tile, so a "
        "cockle raked and eaten on the flats, or carried in a hand, is never "
        "in it. Gathered-vs-eaten cannot be separated from this line and is "
        "not claimed below.")
    say("")

    # 3. water
    say("### Water: the trips, and the tiles they cost")
    say("")
    trips = run.act_trips("DRINK")
    if trips:
        rows = [["tick %s" % f"{t['tick']:,}", "day %d" % (t["tick"] // DAY + 1),
                 "%d,%d" % t["seep"], t["out_tiles"], t["out_ticks"],
                 t["back_tiles"], t["back_ticks"],
                 t["out_tiles"] + t["back_tiles"]] for t in trips]
        say(table(["drink", "", "at", "out tiles", "out elapsed", "back tiles",
                   "back elapsed", "round trip tiles"], rows))
    else:
        say("The leader never drank.")
    say("")
    step = run.step_cost()
    say("The leader's median step in this run costs **%s ticks**, so TILES is "
        "the walk and ELAPSED is the walk plus whatever he stood still for on "
        "the way -- the two diverge when the player parked him. That figure is "
        "HIS and depends on the speed the player was holding (`leader_pace`: "
        "%d ticks at 1x, %d at 4x, %d at 16x); a COLONIST pays %d ticks a tile "
        "at every speed."
        % (step if step is not None else "-", MOVE_TICKS, MOVE_TICKS * 4,
           MOVE_TICKS * 16, MOVE_TICKS))
    say("")
    rows = []
    for d, lo, hi in run.days():
        st = run.steps_in(lo - 1 if lo else -1, hi)
        acts = [a for t, a in run.acts if lo <= t <= hi]
        rows.append([day_label(d, lo, hi), len(st),
                     sum(1 for a in acts if a == "DRINK"),
                     sum(1 for a in acts if a == "EAT"),
                     sum(1 for a in acts if a == "SLEEP"),
                     sum(1 for a in acts if a == "WARM")])
    say(table(["", "leader tiles walked", "DRINK", "EAT", "SLEEP", "WARM"], rows))
    say("")
    say("**Only the leader's water trips are visible.** A colonist's drink is "
        "inside PTIME_NEED with everything else; nothing in the dev output "
        "counts it, and nothing here guesses at it.")
    say("")
    if trips:
        # The median trip after the first, not the shortest. The shortest round
        # trip is not an errand: the FIRST one is folded into the landing walk.
        # On a run that lasts four days the shortest is not an errand either:
        # once the leader has nothing left to do he stands near the seep, and
        # `mixed_coast`'s shortest "trip" is SEVEN TILES -- a man turning round.
        # Dropping the first and taking the median keeps both ends out of it.
        rt = sorted(t["out_tiles"] + t["back_tiles"] for t in trips[1:]) \
            or sorted(t["out_tiles"] + t["back_tiles"] for t in trips)
        far = max(t["out_tiles"] + t["back_tiles"] for t in trips)
        near = rt[len(rt) // 2]
        col_tax = COLONISTS * DRINKS_PER_DAY * near * MOVE_TICKS
        lead_tax = DRINKS_PER_DAY * near * (step or MOVE_TICKS)
        say("**Derived, not measured**, and marked so -- and split, because "
            "the leader and the colony do not walk on the same clock "
            "(`leader_pace`). At the MEDIAN round trip this run walked after "
            "the landing one (%d tiles; the longest was %d), twice a day -- "
            "the number SIM_THIRST_PER_DAY's own comment is tuned to:"
            % (near, far))
        say("")
        say("- the **two colonists**: %s colonist-ticks a day, %s of the "
            "%s colonist-ticks a two-person day has."
            % (f"{col_tax:,}", pct(col_tax, COLONISTS * DAY),
               f"{COLONISTS * DAY:,}"))
        say("- the **leader**, at the speed this run was played: %s ticks a "
            "day, %s of his own day. This one is the player's speed knob and "
            "not a property of the colony: at 1x the same trips are %s ticks."
            % (f"{lead_tax:,}", pct(lead_tax, DAY),
               f"{DRINKS_PER_DAY * near * MOVE_TICKS:,}"))
        say("")
        say("Playtest 17 reported one number here -- three people at the "
            "LEADER's step -- and it was %s of a three-person day. The "
            "colonists were never paying his step."
            % pct(COLONY * DRINKS_PER_DAY * near * (step or MOVE_TICKS),
                  COLONY * DAY))
        say("")

    # food: the same heuristic as the water trips above, on the same
    # trace, for EAT instead of DRINK. No per-day tax is derived here --
    # unlike DRINK there is no SIM_*_PER_DAY comment this script can read a
    # cadence off, so only the measured trips are reported.
    say("### Food: the leader's walk to eat")
    say("")
    food_trips = run.act_trips("EAT")
    if food_trips:
        rows = [["tick %s" % f"{t['tick']:,}", "day %d" % (t["tick"] // DAY + 1),
                 "%d,%d" % t["seep"], t["out_tiles"], t["out_ticks"],
                 t["back_tiles"], t["back_ticks"],
                 t["out_tiles"] + t["back_tiles"]] for t in food_trips]
        say(table(["EAT", "", "at", "out tiles", "out elapsed", "back tiles",
                   "back elapsed", "round trip tiles"], rows))
    else:
        say("The leader never ate.")
    say("")
    say("Same heuristic as the water trips above, same trace, same "
        "caveat: **only the leader's food walks are visible.** A colonist's "
        "meal is inside PTIME_NEED with everything else, same as a "
        "colonist's drink, and nothing here guesses at it.")
    say("")

    # 4. the flats round
    say("### The flats round")
    say("")
    if run.desig:
        rows = [[f"{t:,}", "day %d" % (t // DAY + 1), v,
                 MATERIAL_OF.get(v, "-"), n, beds]
                for t, v, n, beds in run.desig]
        say(table(["tick", "", "verb", "for", "tiles marked", "clay beds in the drag"],
                  rows))
    else:
        say("Nothing was designated.")
    say("")
    offered = {v: 0 for v in FLATS_VERBS}
    for _t, items in run.menus:
        for v in items:
            if v in offered:
                offered[v] += 1
    chosen = {v: sum(1 for _t, w in run.verbs if w == v) for v in FLATS_VERBS}
    marked = {v: sum(n for _t, w, n, _b in run.desig if w == v) for v in FLATS_VERBS}
    rows = []
    for v in FLATS_VERBS:
        if offered[v] == 0:
            verdict = "**never offered**"
        elif chosen[v] == 0:
            verdict = "**offered, never chosen**"
        else:
            verdict = "chosen"
        rows.append([v, MATERIAL_OF[v], offered[v], chosen[v], marked[v], verdict])
    say(table(["verb", "for", "times in a drag menu", "times chosen",
               "tiles marked", ""], rows))
    say("")
    harvest = marked["RAKE"] * RAKE_YIELD + marked["GATHER"] * GATHER_YIELD
    want = (COLONY * HUNGER_PER_DAY + EAT_RAW - 1) // EAT_RAW
    say("**Derived, not measured:** those marks are %d units of food a "
        "harvest (%d cockle beds at %d, %d samphire patches at %d). Three "
        "people eating raw want %d units a day, so one morning's marking is "
        "**%.1f days' food for the colony** -- and the beds are a STANDING "
        "round, so the same marks pay again when they grow back (cockles a "
        "day, samphire two)."
        % (harvest, marked["RAKE"], RAKE_YIELD, marked["GATHER"],
           GATHER_YIELD, want, harvest / want if want else 0.0))
    say("")
    rows = []
    for d, lo, hi in run.days():
        n = run.sample_at(run.needs, hi)
        if n is None:
            continue
        h, w, r, t = n[1]["leader"]
        rows.append([day_label(d, lo, hi), h, w, r, t, n[1]["weary"]])
    say(table(["leader at the end of", "hunger %", "warmth %", "rest %",
               "thirst %", "colonists weary"], rows))
    say("")

    # 5. what was workable
    say("### How much of a day was workable")
    say("")
    rows = []
    for d, lo, hi in run.days():
        p = run.ptime_span(lo - 1 if lo else -1, hi)
        if p is None:
            continue
        tot = sum(p.values())
        free = tot - p["danger"] - p["need"]
        produced = p["work"] + p["haul"]
        rows.append([day_label(d, lo, hi), f"{tot:,}",
                     "%s (%s)" % (f"{free:,}", pct(free, tot)),
                     "%s (%s)" % (f"{produced:,}", pct(produced, free)),
                     "%s (%s)" % (f"{p['walk']:,}", pct(p['walk'], free)),
                     "%s (%s)" % (f"{p['idle']:,}", pct(p['idle'], free))])
    say(table(["", "colonist-ticks", "left after survival and the tide",
               "at the work or hauling", "walking to it", "idle"], rows))
    say("")
    say("`left after survival and the tide` is the ceiling to revisit "
        "once night exists: the hours a colonist HAD. The three columns after "
        "it are that ceiling spent.")
    say("")

    # 6. what night took
    say("### What night took")
    say("")
    say("Each day split at its own dusk and dawn (`dev: needs`' `dark` "
        "field), not at a guessed sunset tick. `left`, `at work` and `idle` "
        "are the same three readings the workable-day table above takes of "
        "the whole day, taken separately of the daylight part and the dark "
        "part.")
    say("")
    rows = []
    for d, lo, hi, dusk, dawn in nights:
        base = lo - 1 if lo else -1
        day_acc, night_acc = run.ptime_night_day(base, hi)
        spans = [("day %d, daylight" % (d + 1), day_acc,
                   "%s-%s" % (f"{lo:,}", f"{(dusk - 1):,}" if dusk else f"{hi:,}"))]
        if dusk is not None:
            spans.append(("day %d, night" % (d + 1), night_acc,
                          "%s-%s" % (f"{dusk:,}", f"{dawn:,}" if dawn else "open")))
        for label, acc, when in spans:
            tot = sum(acc.values())
            if tot == 0:
                continue
            free = tot - acc["danger"] - acc["need"]
            produced = acc["work"] + acc["haul"]
            rows.append([label, when, f"{tot:,}",
                         "%s (%s)" % (f"{free:,}", pct(free, tot)),
                         "%s (%s)" % (f"{produced:,}", pct(produced, free)),
                         "%s (%s)" % (f"{acc['idle']:,}", pct(acc['idle'], free))])
    say(table(["", "span (ticks)", "colonist-ticks", "left after survival/tide",
               "at work or hauling", "idle"], rows))
    say("")
    say("Read the `idle` column day-row against night-row: **`idle` is the "
        "number night moves.** Everything upstream of it -- danger, need, "
        "walking -- is close to its daylight share; night's own cost lands "
        "almost entirely as work the colony could not do in the dark.")
    say("")
    rows = []
    for d, lo, hi, dusk, dawn in nights:
        base = lo - 1 if lo else -1
        fire_day, fire_night = run.scalar_night_day(base, hi, "hearth_burnt")
        dusk_s = run.sample_at(run.needs, dusk) if dusk else None
        end_tick = dawn or (run.death[0] if run.death and lo <= run.death[0] <= hi
                             else min(hi, run.last_tick))
        end_s = run.sample_at(run.needs, end_tick)
        rows.append([day_label(d, lo, hi),
                     "%s / %s" % (dusk_s[1]["leader"][1] if dusk_s else "-",
                                  end_s[1]["leader"][1] if end_s else "-"),
                     fire_day, fire_night])
    say(table(["", "leader warmth % at dusk / at dawn-or-end", "fire ticks "
               "burnt, daylight", "fire ticks burnt, night"], rows))
    say("")
    say("`fire ticks burnt` is the HEARTH's own burn time (`dev: status`'s "
        "`hearth_burnt`, in the ledger above) -- how long the fire itself "
        "was lit, not how long anyone stood beside it, which nothing in the "
        "dev output counts. Leader warmth is `dev: needs`' own reading, at "
        "the last sample at or before dusk and at dawn (or the leader's "
        "death, or this run's last sample, whichever came first).")
    say("")
    say("**Night's footing cost, run total:** %s (`sim.night_slips`, printed "
        "once at exit -- a run total, not a per-night count, so it is not "
        "split by day above)."
        % (str(run.night_slips) if run.night_slips is not None else "not printed"))
    if run.death:
        dn = run.death_night()
        say("**%s, %s of day %d**, at tick %s."
            % (run.death[1].capitalize(),
               "during the night" if dn[2] else "in daylight", dn[0] + 1,
               f"{run.death[0]:,}"))
    else:
        say("**Did not die** in this run's %s samples." % f"{run.last_tick:,}")
    say("")


def main(argv):
    logs = argv[1:] or list(DEFAULT_LOGS)
    missing = [p for p in logs if not Path(p).exists()]
    if missing:
        sys.stderr.write("daybudget: no log at %s -- run `make playtest` first\n"
                         % ", ".join(missing))
        return 1
    print("<!-- generated by tools/daybudget.py from %s -->" % ", ".join(logs))
    print("")
    for path in logs:
        report_run(Run(path))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
