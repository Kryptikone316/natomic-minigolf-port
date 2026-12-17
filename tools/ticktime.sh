#!/bin/bash
# usage: ticktime.sh <binary> <frames...> : instructions per tick (millions) once a screen is loaded, by callgrind
cd "$(dirname "$0")/.."
. tools/paths.sh; D=$GAMEDATA
BIN=$1; shift; mkdir -p work/prof
for n in "$@"; do
  mkdir -p work/prof/save$n
  for m in 100 600; do
    MINIGOLF_SEED=1 MINIGOLF_FRAME=$n MINIGOLF_HEADLESS=1 MINIGOLF_MAXFRAMES=$((m+1)) valgrind --tool=callgrind --callgrind-out-file=work/prof/tt${n}_$m.out $BIN "$D" work/prof/save$n > /dev/null 2>&1
  done
  a=$(awk '/^summary/{print $2}' work/prof/tt${n}_100.out); b=$(awk '/^summary/{print $2}' work/prof/tt${n}_600.out)
  python3 -I -c "print('screen $n: %.2f million per tick' % (($b - $a) / 500e6))"
done
