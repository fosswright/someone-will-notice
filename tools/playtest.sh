#!/bin/sh
# tools/playtest.sh NAME SEED[:ISLAND] SHOTS MILESTONE...
#
# A MILESTONE THAT BEGINS WITH `!` MUST NOT APPEAR: "he lived" is an absence
# (no FALL card), and it was added for the drown scripts, where the claim is
# that a warning heeded or a leader followed leaves nobody drowned. `drown` is
# a short hand-authored flood.
#
# SEED may carry an island index after a colon: the default drop prefers an
# ordinary coast, so a playtest that wants an awkward one has to name it.
#
# Plays tools/scripts/NAME.txt headlessly on SEED in a clean directory
# (build/playtest/NAME: its own save and chronicle, so names and results do
# not depend on earlier runs), writes the SHOTS frames ("-" for none) as PNGs
# there, and fails naming the first MILESTONE line missing from the log.
#
# INJECT (env, optional): a --inject spec (alerts.h: "F:KIND:PAWN[:OTHER][,...]"),
# passed through untouched. Added for the relay playtest: no committed
# script ever produces a shout from anyone but the leader, so the only way to
# exercise the relay on command is to fire one at a real pawn's real
# position on a fixed frame.
#
# ORDERED=1 (env, optional): the positive milestones must also come IN THE
# ORDER GIVEN -- each one's first match after the line the previous one
# matched. Added for drown, whose claim is a sequence: the shout, then
# cut off, then dead.
set -u
name=$1; seed=$2; shots=$3; shift 3
island=""
case "$seed" in *:*) island="--island ${seed#*:}"; seed=${seed%%:*};; esac
inject=""
[ -n "${INJECT:-}" ] && inject="--inject ${INJECT}"
# A SCRIPT THE HARNESS WROTE replays at the speeds it played: its 16x waits
# need the flag tools/autoplay.py runs with, or the X cycle stops at 4x, the
# presses meant for 16x land on 1x and the replay is another run. The camp
# now comes after those waits. A FROZEN COPY of one (relay.txt) carries the
# same 16x presses and needs the same flag; without it relay's walk diverges,
# nobody joins, and every injected shout is dropped.
fast=""
head -1 "tools/scripts/$name.txt" | grep -q 'played by tools/autoplay.py\|FROZEN COPY' && fast="--dev-fast-forward"
root=$(pwd)
dir=build/playtest/$name
rm -rf "$dir"; mkdir -p "$dir"
ln -s "$root/assets" "$dir/assets"
at=""
[ "$shots" != "-" ] && at="--shot-at $shots --shot-dir shots --shot-name $name"
( cd "$dir" && "$root/build/headless/notice" --seed "$seed" $island --dev-where \
    --script "@$root/tools/scripts/$name.txt" --dev-uncapped $fast $at $inject > log 2>&1 ) \
  || { cat "$dir/log"; echo "playtest $name: the game failed"; exit 1; }
last=0
for m in "$@"; do
  case "$m" in
  "!"*) if grep -q -- "${m#!}" "$dir/log"; then
          grep -- "${m#!}" "$dir/log"
          echo "playtest $name: saw \"${m#!}\" and must not have (see $dir/log)"; exit 1
        fi;;
  *)    grep -q -- "$m" "$dir/log" || {
          grep -v "^dev: \|leader step\|headless: wrote" "$dir/log" | tail -20
          echo "playtest $name: never saw \"$m\" (see $dir/log)"; exit 1; }
        if [ -n "${ORDERED:-}" ]; then
          hit=$(grep -n -- "$m" "$dir/log" | awk -F: -v l="$last" '$1 > l { print $1; exit }')
          [ -n "$hit" ] || {
            grep -- "$m" "$dir/log"
            echo "playtest $name: \"$m\" came only before the milestone ahead of it (see $dir/log)"; exit 1; }
          last=$hit
        fi;;
  esac
done
if [ "$shots" != "-" ]; then
  python3 tools/ppm2png.py "$dir"/shots/*.ppm > /dev/null && rm -f "$dir"/shots/*.ppm
fi
echo "   playtest $name: $# milestones"
