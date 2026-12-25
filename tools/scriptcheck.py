#!/usr/bin/env python3
"""tools/scriptcheck.py -- the cheap half of the script reproduction check.

Every script tools/autoplay.py authors carries the fingerprint of the harness
that wrote it. This asserts that fingerprint is the CURRENT one, so a script
cannot quietly go on being committed beside a harness that would no longer
write it, and results would be read off scripts that predate the final code.

IT IS THE HARNESS HALF AND IT SAYS SO. A change in src/ moves a script too;
that half shows up loudly in the playtest milestones, which replay the
committed script against the current game. This one catches the silent half,
and it costs a hash rather than the minutes `make playtest-reauthor` costs.

    python3 tools/scriptcheck.py        # non-zero, and names names, on a miss
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
AUTHORED = re.compile(r"^# harness ([0-9a-f]+) --")


def main():
    import hashlib
    want = hashlib.sha256((ROOT / "tools" / "autoplay.py").read_bytes()).hexdigest()[:12]
    stale = []
    seen = 0
    for path in sorted((ROOT / "tools" / "scripts").glob("*.txt")):
        head = path.read_text().splitlines()[:3]
        got = None
        for line in head:
            m = AUTHORED.match(line)
            if m:
                got = m.group(1)
        if "played by tools/autoplay.py" not in "\n".join(head):
            continue          # hand-authored: no tool can re-write it
        seen += 1
        if got != want:
            stale.append((path.name, got or "unstamped"))
    if seen == 0:
        sys.stderr.write("scriptcheck: no autoplay-authored scripts found\n")
        return 1
    if stale:
        for name, got in stale:
            sys.stderr.write("scriptcheck: %s was written by harness %s, "
                             "tools/autoplay.py is now %s\n" % (name, got, want))
        sys.stderr.write("scriptcheck: re-author with `make playtest-reauthor` "
                         "and say in the playtest doc which milestone ticks moved\n")
        return 1
    print("   scriptcheck: %d autoplay-authored scripts, harness %s" % (seen, want))
    return 0


if __name__ == "__main__":
    sys.exit(main())
