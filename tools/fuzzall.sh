#!/bin/bash
# usage: fuzzall.sh <ticks> <seed> : every level with random input in the memory-checking build (SAN=1 ./build_host.sh)
cd "$(dirname "$0")/.."
. tools/paths.sh; D=$GAMEDATA
S=work/fuzz; mkdir -p $S
for n in 0 1 2 3 4 5 6 7 8 9 10 11 12 13; do
  ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1 MINIGOLF_SEED=$2 MINIGOLF_FRAME=$n MINIGOLF_HEADLESS=1 MINIGOLF_FUZZ=$((n+$2)) MINIGOLF_MAXFRAMES=$(($1+1)) \
    timeout 500 build-host/minigolf-san "$D" $S/save$n > $S/log$n.txt 2>&1
  echo "== level $n rc $? | visited: $(grep -o '^minigolf: frame [0-9]*' $S/log$n.txt | awk '{print $3}' | tr '\n' ' ')"
  grep -E 'ERROR|runtime error|unsupported|CRASH|missing|could not' $S/log$n.txt | sort | uniq -c | head -6
done
