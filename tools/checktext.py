#!/usr/bin/env python3
"""Check content/text.md against the bitmap font's hard format limits.

The font only has glyphs for ASCII 32-90 (space, punctuation, digits,
and uppercase A-Z -- see src/render/font.h). Message-line strings must be
<= 38 characters. Card lines must be <= 36 characters, and a card may not
carry more than 8 lines.

Every string meant for the C string table is written in content/text.md as
one of:

    [TYPE] "TEXT"
    [TYPE:ID] "TEXT"

TYPE is one of TITLE, TAG, CARD, MSG, CHRON, HELP, DANGER, REPLY, GOAL, STATUS,
TALE, NIGHT. CARD, CHRON, STATUS, TALE and NIGHT carry an
ID (e.g. CARD:WAKING_A) grouping lines that belong to the same card or the
same templated event.

{NAME}, {LEADER} and {N} are runtime placeholders, not literal text. The
braces are outside the allowed character set on purpose -- the checker
strips exactly those three tokens before the character-set scan (so any
other brace, or a typo like {Name}, is still flagged) and substitutes
worst-case text before the length check: {NAME} and {LEADER} become 7
uppercase letters (the stated max name length), {N} becomes 3 digits.

Exit status is non-zero if any violation is found.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TEXT_MD = ROOT / "content" / "text.md"

LINE_RE = re.compile(r'^\[([A-Z]+)(?::([A-Za-z0-9_]+))?\]\s*"(.*)"\s*$')
PLACEHOLDER_RE = re.compile(r"\{NAME\}|\{LEADER\}|\{N\}")
STRAY_BRACE_RE = re.compile(r"[{}]")

# length limit in characters, after placeholder substitution
LIMITS = {
    "TITLE": 30,
    "TAG": 38,
    "CARD": 36,
    "MSG": 38,
    "CHRON": 38,
    "HELP": 38,
    # a danger order's name; the game shows it as "IN DANGER: " + name (38)
    "DANGER": 27,
    # the one answer a fireside remark can get; a message line like MSG
    "REPLY": 38,
    # the first day's standing line, one at a time in a corner plate
    "GOAL": 38,
    # the leader's own need, shown as word + " 100%" in a 24-byte line
    "STATUS": 18,
    # a line of a night's story, and the lines around one
    "TALE": 36,
    "NIGHT": 38,
}
# max lines allowed per card/chron id (only enforced where an ID is present)
MAX_LINES_PER_ID = 8

CHARSET_MIN = 32  # space
CHARSET_MAX = 90  # 'Z'


def substitute_worst_case(text):
    def repl(m):
        tok = m.group(0)
        if tok == "{N}":
            return "9" * 3
        return "X" * 7  # {NAME} or {LEADER}

    return PLACEHOLDER_RE.sub(repl, text)


def strip_placeholders(text):
    return PLACEHOLDER_RE.sub("", text)


def main():
    if not TEXT_MD.exists():
        print(f"ERROR: {TEXT_MD} does not exist", file=sys.stderr)
        return 1

    violations = []
    id_line_counts = {}
    checked = 0

    for lineno, raw in enumerate(TEXT_MD.read_text().splitlines(), start=1):
        line = raw.strip()
        if not line.startswith("["):
            continue
        m = LINE_RE.match(line)
        if not m:
            # Looks like a table line but didn't parse -- almost certainly
            # a mistake (unescaped quote, missing bracket, etc).
            if re.match(r'^\[[A-Z]+(:[A-Za-z0-9_]+)?\]', line):
                violations.append((lineno, "UNPARSEABLE", line))
            continue

        type_, id_, text = m.group(1), m.group(2), m.group(3)
        checked += 1

        if type_ not in LIMITS:
            violations.append((lineno, "UNKNOWN TYPE", f"{type_}: {line}"))
            continue

        # 1. Character set: strip the three known placeholders, then every
        # remaining character must be ASCII 32-90. This also catches a
        # stray/mistyped placeholder, since only the three known tokens are
        # stripped.
        stripped = strip_placeholders(text)
        bad_chars = sorted(
            {c for c in stripped if not (CHARSET_MIN <= ord(c) <= CHARSET_MAX)}
        )
        if bad_chars:
            violations.append(
                (
                    lineno,
                    "CHARSET",
                    f'{type_}{":" + id_ if id_ else ""} "{text}" '
                    f"-- disallowed: {bad_chars}",
                )
            )

        # 2. Length, using worst-case placeholder substitution.
        worst = substitute_worst_case(text)
        limit = LIMITS[type_]
        if len(worst) > limit:
            violations.append(
                (
                    lineno,
                    "LENGTH",
                    f'{type_}{":" + id_ if id_ else ""} "{text}" '
                    f"-- {len(worst)} chars (worst case) > {limit}",
                )
            )

        # 3. Lines-per-card/chron.
        if id_:
            key = (type_, id_)
            id_line_counts[key] = id_line_counts.get(key, 0) + 1

    for (type_, id_), count in id_line_counts.items():
        if count > MAX_LINES_PER_ID:
            violations.append(
                (
                    0,
                    "TOO MANY LINES",
                    f"{type_}:{id_} has {count} lines > {MAX_LINES_PER_ID}",
                )
            )

    if violations:
        print(f"checktext: {len(violations)} violation(s) in {TEXT_MD}:")
        for lineno, kind, detail in sorted(violations, key=lambda v: v[0]):
            where = f"line {lineno}" if lineno else "summary"
            print(f"  [{kind}] {where}: {detail}")
        return 1

    print(f"checktext: {checked} strings checked in {TEXT_MD}, all clean.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
