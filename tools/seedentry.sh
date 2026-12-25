#!/bin/sh
# An entered seed must make the same world as --seed with that number. The
# headless clock is deterministic, so the entry screen opens on the same
# random seed every run: confirm it untouched, then edit the last digit,
# then start a run with --seed on what came out and compare world hashes.
set -u
bin=build/headless/notice
dir=build/seed-entry
rm -rf "$dir"; mkdir -p "$dir"; ln -s "$(pwd)/assets" "$dir/assets"
root=$(pwd)
play() { ( cd "$dir" && "$root/$bin" "$@" --frames 60 2>&1 ); }
field() { sed -n "s/^$1 //p" | head -1; }

# NEW, CHOOSE, then ENTER A SEED; A opens it, A confirms.
# The entry then shows the chart, so every script below ends with a pick there.
base=$(play --script "_*2,DOWN,_*2,DOWN,_*2,A,_*4,A,_*4,A,_*4")
s0=$(echo "$base" | field seed)
# The same, with the cursor walked to the last digit and UP pressed three times.
edited=$(play --script "_*2,DOWN,_*2,DOWN,_*2,A,_*4,LEFT,_,UP,_,UP,_,UP,_,A,_*4,A,_*4")
s1=$(echo "$edited" | field seed)
[ -n "$s0" ] && [ -n "$s1" ] || { echo "$edited"; echo "seed-entry: no seed line"; exit 1; }
# LEFT from the first digit wraps to the last.
want=$(( (s0 / 10) * 10 + ((s0 % 10) + 3) % 10 ))
[ "$s1" = "$want" ] || { echo "seed-entry: wanted $want from $s0, got $s1"; exit 1; }
# The entered seed must reach the island choice, as CHOOSE does, and picking
# there (the default island, then one cursor step away) must give the world
# --seed and CHOOSE give for that seed and island.
echo "$edited" | grep -q "^chart: choosing a landing" || { echo "seed-entry: no island choice after entry"; exit 1; }
for step in "" "RIGHT,_*2,"; do
  ent=$(play --script "_*2,DOWN,_*2,DOWN,_*2,A,_*4,LEFT,_,UP,_,UP,_,UP,_,A,_*4,${step}A,_*4")
  flg=$(play --seed "$s1" --script "_*2,DOWN,_*2,A,_*4,${step}A,_*4")
  h_entered=$(echo "$ent" | sed -n 's/^world hash: seed [0-9]* hash //p' | head -1)
  h_flag=$(echo "$flg" | sed -n 's/^world hash: seed [0-9]* hash //p' | head -1)
  w_entered=$(echo "$ent" | sed -n 's/^world: .*ashore on //p' | head -1)
  w_flag=$(echo "$flg" | sed -n 's/^world: .*ashore on //p' | head -1)
  [ -n "$h_entered" ] && [ "$h_entered" = "$h_flag" ] && [ -n "$w_entered" ] && [ "$w_entered" = "$w_flag" ] || {
    echo "seed-entry: [$step] entered '$w_entered' $h_entered, CHOOSE '$w_flag' $h_flag"; exit 1; }
  echo "seed-entry: [${step:-default}] island '${w_entered%% --*}' world hash $h_entered"
done
echo "seed-entry: $s0 -> $s1, chart reached, worlds match CHOOSE with --seed"
