#!/bin/sh
# tools/reauthor.sh [check|install]
#
# The committed scripts, re-played from HEAD.
#
# Every script in tools/scripts that tools/autoplay.py authored is regenerated
# here from the current code and either INSTALLED over the committed one
# (`install`, the default) or DIFFED against it (`check`, which fails and
# prints the diff). A script that cannot be regenerated from the code it is
# committed beside is a measurement nobody can repeat: fresh runs of
# `autoplay.py 7 4` once lit a fire in the opening that `first_tide.txt` had
# no block for.
#
# WHY THIS IS A TARGET AND NOT IN `make check`. One autoplay run replays the
# whole headless game once per decision -- hundreds of replays, minutes of wall
# clock per script -- and the gate is thirty seconds. `make script-smoke` is
# the cheap half that IS in the gate: every authored script carries the
# fingerprint of the harness that wrote it, which catches the failure that is
# SILENT (somebody edits autoplay.py and does not re-author). This is the
# expensive proof, and the three runs go in parallel because they are
# independent.
#
# The hand-authored scripts (fire, drown, drown_succession, drown_follower, rally, rally_facing,
# food_*, work_*, flats_near) are not listed: no tool wrote them and none can re-write them.
# Nor is relay, a frozen copy of first_tide's opening. `drown` is also off
# this list: its ignoring run came out identical to way_home, so it is
# hand-authored.
set -eu
mode=${1:-install}
case "$mode" in check|install) ;; *) echo "usage: $0 [check|install]"; exit 2;; esac
out=build/reauthor
rm -rf "$out"; mkdir -p "$out"

# name | seed | speed | extra autoplay arguments
ROWS="first_tide|7|4|
way_home|27|4|
mixed_coast|7|4|--island 0"

printf '%s\n' "$ROWS" > "$out/rows"
pids=""
while IFS= read -r row; do
  name=${row%%|*};   rest=${row#*|}
  seed=${rest%%|*};  rest=${rest#*|}
  speed=${rest%%|*}; extra=${rest#*|}
  echo "   re-authoring $name (seed $seed at ${speed}x ${extra:-})"
  # shellcheck disable=SC2086
  ( python3 tools/autoplay.py "$seed" "$speed" --tag "$name" --out "$out" $extra \
      > "$out/$name.out" 2> "$out/$name.err" && touch "$out/$name.ok" ) &
  pids="$pids $!"
done < "$out/rows"

rc=0
for p in $pids; do wait "$p" || rc=1; done

while IFS= read -r row; do
  name=${row%%|*};   rest=${row#*|}
  seed=${rest%%|*};  rest=${rest#*|}
  speed=${rest%%|*}
  if [ ! -f "$out/$name.ok" ]; then
    tail -20 "$out/$name.err" || true
    echo "reauthor $name: autoplay failed"
    rc=1
    continue
  fi
  made=$(ls "$out/${name}_${seed}_${speed}"*.script)
  if [ "$mode" = install ]; then
    cp "$made" "tools/scripts/$name.txt"
    echo "   $name installed ($(wc -l < "$made") lines)"
  elif diff -u "tools/scripts/$name.txt" "$made" > "$out/$name.diff"; then
    echo "   $name reproduces"
  else
    head -40 "$out/$name.diff"
    echo "reauthor $name: the committed script is NOT what HEAD writes"
    rc=1
  fi
done < "$out/rows"

[ "$rc" = 0 ] || exit 1
echo "   reauthor $mode: done"
