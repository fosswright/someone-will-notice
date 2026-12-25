#!/usr/bin/env python3
"""content/text.md -> src/game/text_table.h, the game's string table.

    python3 tools/text2c.py [--check]

Reads the same `[TYPE] "TEXT"` / `[TYPE:ID] "TEXT"` lines tools/checktext.py
validates (run that first; this does not re-check lengths or charset). Lines
without an ID are grouped by the heading they sit under:

    ## ... Rally        MSG  -> TXT_RALLY; under "### Keeps at your side",
                                TXT_RALLY_SIDE (the newcomer follows him)
    ## ... Shouts       MSG  -> TXT_SHOUT_<KIND>, one per ### heading, and
                                TXT_SHOUT[SEV_*] indexed by event kind (the
                                NEED_* lists: TXT_SHOUT_LIST_NEED_*)
    ## ... Refusals     MSG  -> TXT_REFUSE, with REF_* names from the text
    TITLE / TAG              -> TXT_TITLE / TXT_TAG
    CARD:ID                  -> CARD_<ID> in TXT_CARD[]; WAKING_* also in TXT_WAKING[]
    CHRON:ID                 -> TXT_CHRON_<ID>
    HELP                     -> TXT_HELP
    DANGER                   -> TXT_DANGER, in SIM_DANGER_* order
    GOAL                     -> TXT_GOAL, the first day's line, in goal order
    STATUS:ID                -> TXT_STATUS_<ID>, the leader's word at a need
    TALE:<origin>_<part>     -> TXT_TALE[origin - 1][part - 1], a night's story
    NIGHT:ID                 -> TXT_NIGHT_<ID>, the lines around one
    ## ... Talk at the fire MSG  -> TXT_FIRE[], one per line in file order, with
                                its register and origin from the ### heading
                                ("Struggling: anyone", "Stable: origin two");
                                a REPLY line is the answer to the MSG above it

A heading or a MSG line this script cannot place is an error, so text the
writer adds cannot silently miss the table. --check exits non-zero if the
committed header differs from what would be generated.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TEXT_MD = ROOT / "content" / "text.md"
OUT = ROOT / "src" / "game" / "text_table.h"

LINE_RE = re.compile(r'^\[([A-Z]+)(?::([A-Za-z0-9_]+))?\]\s*"(.*)"\s*$')

# ### heading under Shouts -> sim_event_kind_t suffix (src/sim/events.h).
SHOUT_KINDS = [
    ("water rising", "WATER_AT_FEET"),
    # The passed-along variants come FIRST: the match is a substring
    # test and takes the first hit, so "cut off, passed along" must be offered
    # before "cut off" or it would land in the first-person list.
    ("cut off, passed along", "CUT_OFF_RELAY"),
    ("the way home, passed along", "WAY_HOME_RELAY"),
    ("cut off", "CUT_OFF"),
    ("drowned", "DROWNED"),
    ("stockpile full", "STOCKPILE_FULL"),
    ("camp finished", "CAMP_DONE"),
    ("tide turning", "TIDE_TURNING"),
    ("high ground", "HIGH_GROUND"),
    ("the flats are out", "FLATS_OUT"),
    ("found someone", "FOUND_STRANGER"),
    ("need more wood", "NEED_WOOD"),
    ("fire's getting low", "HEARTH_LOW"),
    ("wants a windbreak", "SCREEN_WANTED"),
    ("sign of a storm", "STORM_SIGN"),
    ("need more stone", "NEED_STONE"),
    ("need more clay", "NEED_CLAY"),
    ("need more reed", "NEED_REED"),
    ("way home", "WAY_HOME_CLOSING"),
    ("sea took the wood", "SEA_TOOK_WOOD"),
    ("sea took the clay", "SEA_TOOK_CLAY"),
    ("sea took the reed", "SEA_TOOK_REED"),
    ("sea took the stone", "SEA_TOOK_STONE"),
    ("starving", "NEED_HUNGRY"),
    ("frozen", "NEED_COLD"),
    ("eyes open", "NEED_TIRED"),
    ("the birds are up", "THIRST_LEADER"),
    ("parched", "NEED_THIRSTY"),
    ("can't go on", "NEED_FAILING"),
    ("died of a need", "DIED_OF_NEED"),
]
# Shout lists with no event kind of their own: SEV_NEED_MATERIAL and
# SEV_SEA_TOOK pick one by the material they name, so these are not in the
# TXT_SHOUT[] table.
SHOUT_UNINDEXED = {"NEED_WOOD", "NEED_STONE", "NEED_CLAY", "NEED_REED",
                   "SEA_TOOK_WOOD", "SEA_TOOK_CLAY", "SEA_TOOK_REED",
                   "SEA_TOOK_STONE", "NEED_HUNGRY", "NEED_COLD", "NEED_TIRED",
                   "NEED_THIRSTY", "THIRST_LEADER",
                   # Two lists for kinds that already have one: the
                   # relay picks by whether the leader heard it himself.
                   "CUT_OFF_RELAY", "WAY_HOME_RELAY"}


def fail(lineno, msg):
    print(f"text2c: {TEXT_MD}:{lineno}: {msg}", file=sys.stderr)
    sys.exit(1)


def c_str(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def slug(text, words=5):
    toks = re.sub(r"[^A-Z0-9 ]", "", text.upper().replace("'", "")).split()
    toks = [t for t in toks if t not in ("NAME", "LEADER", "N")]
    return "_".join(toks[:words])


def parse():
    section = ""
    sub = ""
    out = {
        "TITLE": None, "TAG": None, "cards": {}, "rally": [], "rally_side": [], "shouts": {},
        "refuse": [], "chron": {}, "help": [], "danger": [], "goal": [], "fire": [], "status": {},
        "tale": {}, "tale_to": [], "night": {},
    }
    fire_reg = None
    fire_origin = None
    for lineno, raw in enumerate(TEXT_MD.read_text().splitlines(), start=1):
        line = raw.strip()
        if line.startswith("## "):
            section = line[3:].lower()
            sub = ""
            continue
        if line.startswith("### "):
            sub = line[4:].lower()
            if "talk at the fire" in section:
                fire_reg, fire_origin = fire_heading(lineno, sub)
            if "shouts" in section:
                kind = next((k for key, k in SHOUT_KINDS if key in sub), None)
                if kind is None:
                    fail(lineno, f"shout heading '{line}' maps to no event kind "
                                 "(add it to SHOUT_KINDS)")
                out["shouts"].setdefault(kind, [])
            continue
        m = LINE_RE.match(line)
        if not m:
            continue
        type_, id_, text = m.group(1), m.group(2), m.group(3)
        if type_ in ("TITLE", "TAG"):
            out[type_] = text
        elif type_ == "CARD":
            if not id_:
                fail(lineno, "CARD without an ID")
            out["cards"].setdefault(id_.upper(), []).append(text)
        elif type_ == "CHRON":
            if not id_:
                fail(lineno, "CHRON without an ID")
            if id_.upper() in out["chron"]:
                fail(lineno, f"CHRON:{id_} has more than one line")
            out["chron"][id_.upper()] = text
        elif type_ == "STATUS":
            if not id_:
                fail(lineno, "STATUS without an ID")
            if id_.upper() in out["status"]:
                fail(lineno, f"STATUS:{id_} has more than one line")
            out["status"][id_.upper()] = text
        elif type_ == "NIGHT":
            if not id_ or id_.upper() in out["night"]:
                fail(lineno, "NIGHT needs an ID of its own")
            out["night"][id_.upper()] = text
        elif type_ == "TALE":
            m2 = re.fullmatch(r"(\d+)_(\d+)(_TO)?", id_ or "")
            if not m2 or not (1 <= int(m2.group(1)) <= len(ORIGIN_WORDS)
                              and 1 <= int(m2.group(2)) <= TALE_PARTS):
                fail(lineno, "TALE is TALE:<origin>_<part>, and _TO if said to a listener")
            part = out["tale"].setdefault((int(m2.group(1)), int(m2.group(2))), [])
            if m2.group(3):
                out["tale_to"].append((int(m2.group(1)), int(m2.group(2)), len(part)))
            part.append(text)
            if len(part) > TALE_LINES:
                fail(lineno, f"a part of a story is {TALE_LINES} lines at most")
        elif type_ == "HELP":
            out["help"].append(text)
        elif type_ == "DANGER":
            out["danger"].append(text)
        elif type_ == "GOAL":
            out["goal"].append(text)
        elif type_ == "REPLY":
            if ("talk at the fire" not in section) or not out["fire"]:
                fail(lineno, "REPLY outside talk at the fire, or before any line")
            if out["fire"][-1]["reply"] is not None:
                fail(lineno, "a remark has one reply at most")
            out["fire"][-1]["reply"] = text
        elif type_ == "MSG":
            if "rally" in section:
                if "keeps at your side" in sub:
                    out["rally_side"].append(text)
                elif sub:
                    fail(lineno, f"rally line under unknown heading '{sub}'")
                else:
                    out["rally"].append(text)
            elif "shouts" in section:
                kind = next((k for key, k in SHOUT_KINDS if key in sub), None)
                if kind is None:
                    fail(lineno, "shout line outside a known ### heading")
                out["shouts"][kind].append(text)
            elif "refusal" in section:
                out["refuse"].append(text)
            elif "talk at the fire" in section:
                if fire_reg is None:
                    fail(lineno, "fireside line outside a ### heading")
                out["fire"].append({"text": text, "reply": None,
                                    "stable": fire_reg, "origin": fire_origin})
            else:
                fail(lineno, f"MSG under '{section}' has no table")
        else:
            fail(lineno, f"unknown type {type_}")
    return out


ORIGIN_WORDS = ["one", "two", "three", "four", "five", "six", "seven",
                "eight", "nine", "ten", "eleven", "twelve", "thirteen",
                "fourteen"]


TALE_PARTS = 3   # SIM_TALE_NIGHTS; the game-layer test holds them together
TALE_LINES = 4   # what fits under the picture


def fire_heading(lineno, sub):
    """'struggling: anyone' -> (0, 0); 'stable: origin two' -> (1, 2)."""
    reg, _, who = sub.partition(":")
    reg, who = reg.strip(), who.strip()
    if reg not in ("struggling", "stable"):
        fail(lineno, f"fireside heading '{sub}' names no register")
    if who == "anyone":
        return (1 if reg == "stable" else 0), 0
    m = re.fullmatch(r"origin (\w+)", who)
    if not m or m.group(1) not in ORIGIN_WORDS:
        fail(lineno, f"fireside heading '{sub}' names no origin")
    return (1 if reg == "stable" else 0), ORIGIN_WORDS.index(m.group(1)) + 1


def emit_array(lines, name, items):
    lines.append(f"static const char *const {name}[{len(items)}] = {{")
    for t in items:
        lines.append(f"    {c_str(t)},")
    lines.append("};")


def generate(t):
    L = []
    L.append("/* GENERATED by tools/text2c.py from content/text.md -- do not edit.")
    L.append(" * Rebuild with `make text`. Placeholders {NAME} {LEADER} {N} are")
    L.append(" * left in the strings; fill them with text_fill() (text.c). */")
    L.append("#ifndef TW_GAME_TEXT_TABLE_H")
    L.append("#define TW_GAME_TEXT_TABLE_H")
    L.append("")
    L.append('#include "events.h"')
    L.append("")
    L.append("typedef struct {")
    L.append("    const char *const *line;")
    L.append("    int                n;")
    L.append("} txt_list_t;")
    L.append("")
    L.append(f"#define TXT_TITLE {c_str(t['TITLE'] or '')}")
    L.append(f"#define TXT_TAG   {c_str(t['TAG'] or '')}")
    L.append("")

    # cards
    ids = list(t["cards"].keys())
    L.append("enum {")
    for i, cid in enumerate(ids):
        L.append(f"    CARD_{cid}{' = 0' if i == 0 else ''},")
    L.append("    CARD_COUNT")
    L.append("};")
    L.append("")
    for cid in ids:
        emit_array(L, f"TXT_CARD_{cid}", t["cards"][cid])
    L.append("static const txt_list_t TXT_CARD[CARD_COUNT] = {")
    for cid in ids:
        L.append(f"    {{ TXT_CARD_{cid}, {len(t['cards'][cid])} }},")
    L.append("};")
    waking = [c for c in ids if c.startswith("WAKING_")]
    L.append(f"static const int TXT_WAKING[{len(waking)}] = {{ "
             + ", ".join(f"CARD_{c}" for c in waking) + " };")
    L.append(f"#define TXT_WAKING_N {len(waking)}")
    L.append("")

    # rally
    emit_array(L, "TXT_RALLY", t["rally"])
    L.append(f"#define TXT_RALLY_N {len(t['rally'])}")
    emit_array(L, "TXT_RALLY_SIDE", t["rally_side"])
    L.append(f"#define TXT_RALLY_SIDE_N {len(t['rally_side'])}")
    L.append("")

    # shouts
    for kind, items in t["shouts"].items():
        emit_array(L, f"TXT_SHOUT_{kind}", items)
    L.append("/* Indexed by sim_event_kind_t; kinds with no lines have n == 0. */")
    L.append("static const txt_list_t TXT_SHOUT[SEV_KIND_COUNT] = {")
    for kind, items in t["shouts"].items():
        if kind in SHOUT_UNINDEXED:
            continue
        L.append(f"    [SEV_{kind}] = {{ TXT_SHOUT_{kind}, {len(items)} }},")
    L.append("};")
    for kind in sorted(SHOUT_UNINDEXED):
        if kind in t["shouts"]:
            L.append(f"static const txt_list_t TXT_SHOUT_LIST_{kind} = "
                     f"{{ TXT_SHOUT_{kind}, {len(t['shouts'][kind])} }};")
    L.append("")

    # refusals
    L.append("enum {")
    seen = set()
    for i, r in enumerate(t["refuse"]):
        name = "REF_" + slug(r)
        if name in seen:
            name = f"{name}_{i}"
        seen.add(name)
        L.append(f"    {name}{' = 0' if i == 0 else ''},")
    L.append("    REF_COUNT")
    L.append("};")
    emit_array(L, "TXT_REFUSE", t["refuse"])
    L.append("")

    # chronicle
    for cid, text in t["chron"].items():
        L.append(f"#define TXT_CHRON_{cid} {c_str(text)}")
    L.append("")

    # the leader at his needs
    for sid, text in t["status"].items():
        L.append(f"#define TXT_STATUS_{sid} {c_str(text)}")
    L.append("")

    # help
    emit_array(L, "TXT_HELP", t["help"])
    L.append(f"#define TXT_HELP_N {len(t['help'])}")
    L.append("")

    # the standing order for danger, indexed by SIM_DANGER_*
    emit_array(L, "TXT_DANGER", t["danger"])
    L.append(f"#define TXT_DANGER_N {len(t['danger'])}")
    L.append("")

    # the first day's standing line, one goal at a time
    emit_array(L, "TXT_GOAL", t["goal"])
    L.append(f"#define TXT_GOAL_N {len(t['goal'])}")
    L.append("")

    # talk at the fire, in file order: the sim's line index is this index
    L.append("typedef struct {")
    L.append("    const char *text;")
    L.append("    const char *reply;   /* NULL: never answered */")
    L.append("    int         stable;  /* 0 struggling, 1 stable */")
    L.append("    int         origin;  /* 0 anyone, else 1..14 */")
    L.append("} txt_fire_t;")
    L.append(f"static const txt_fire_t TXT_FIRE[{len(t['fire'])}] = {{")
    for f in t["fire"]:
        reply = c_str(f["reply"]) if f["reply"] is not None else "NULL"
        L.append(f"    {{ {c_str(f['text'])}, {reply}, {f['stable']}, {f['origin']} }},")
    L.append("};")
    L.append(f"#define TXT_FIRE_N {len(t['fire'])}")
    L.append("")
    # the night's stories, by origin and part, and the lines around them
    for key, text in t["night"].items():
        L.append(f"#define TXT_NIGHT_{key} {c_str(text)}")
    L.append("")
    L.append(f"#define TXT_TALE_PARTS {TALE_PARTS}")
    L.append(f"#define TXT_TALE_LINES {TALE_LINES}")
    L.append("/* [origin - 1][part - 1][line]; NULL past a part's last line. */")
    L.append(f"static const char *const TXT_TALE[{len(ORIGIN_WORDS)}]"
             "[TXT_TALE_PARTS][TXT_TALE_LINES] = {")
    for o in range(1, len(ORIGIN_WORDS) + 1):
        L.append("    {")
        for q in range(1, TALE_PARTS + 1):
            items = t["tale"].get((o, q))
            if not items:
                print(f"text2c: TALE:{o}_{q} has no lines", file=sys.stderr)
                sys.exit(1)
            L.append("        { " + ",\n          ".join(c_str(x) for x in items) + " },")
        L.append("    },")
    L.append("};")
    L.append("/* The same, a bit for each line that is said to whoever is listening. */")
    L.append(f"static const unsigned char TXT_TALE_TO[{len(ORIGIN_WORDS)}][TXT_TALE_PARTS] = {{")
    for o in range(1, len(ORIGIN_WORDS) + 1):
        bits = [sum(1 << i for (a, b, i) in t["tale_to"] if (a, b) == (o, q))
                for q in range(1, TALE_PARTS + 1)]
        L.append("    { " + ", ".join(f"{b}u" for b in bits) + " },")
    L.append("};")
    L.append("")
    L.append("#endif /* TW_GAME_TEXT_TABLE_H */")
    return "\n".join(L) + "\n"


def main():
    text = generate(parse())
    if "--check" in sys.argv[1:]:
        if not OUT.exists() or OUT.read_text() != text:
            print(f"text2c: {OUT} is stale; run `make text`", file=sys.stderr)
            return 1
        return 0
    if not OUT.exists() or OUT.read_text() != text:
        OUT.write_text(text)
        print(f"text2c: wrote {OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
