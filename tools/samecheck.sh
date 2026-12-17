#!/bin/bash
# usage: samecheck.sh <name> [binary] : every level with seeded random input, one fingerprint per drawn frame.
# Run before and after a change that must not alter behaviour (a speed change), then compare the two folders.
cd "$(dirname "$0")/.."
export MINIGOLF_CONFIG=${MINIGOLF_CONFIG:-$PWD/tools/original.cfg}    # pictures as the original draws them, unless told otherwise
. tools/paths.sh; D=$GAMEDATA
S=work/same/$1; mkdir -p $S
for seed in 3 11; do
  for n in 0 1 2 3 4 5 6 7 8 9 10 11 12 13; do
    MINIGOLF_SEED=$seed MINIGOLF_FRAME=$n MINIGOLF_HEADLESS=1 MINIGOLF_FUZZ=$((n+seed)) MINIGOLF_HASHFILE=$S/$seed-$n.txt MINIGOLF_MAXFRAMES=3000 \
      ${2:-build-host/minigolf} "$D" $S/save$seed-$n > $S/$seed-$n.log 2>&1 || echo "level $n seed $seed: exit $?"
  done
done
cat $S/*-*.txt | wc -l
