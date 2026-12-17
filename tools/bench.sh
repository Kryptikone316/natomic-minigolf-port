#!/bin/bash
# usage: bench.sh <binary> <frame> [seed] [ticks] : instructions a tick (thousands) in seeded random play of one level,
# counted by callgrind in the game's own work (events, movement, picture state, drawing); loading is left out.
cd "$(dirname "$0")/.."
. tools/paths.sh
B=$1; F=$2; S=${3:-3}; T=${4:-1500}
O=work/prof/bench_${F}_${S}.out; mkdir -p work/prof/benchsave$F
MINIGOLF_SEED=$S MINIGOLF_FRAME=$F MINIGOLF_HEADLESS=1 MINIGOLF_FUZZ=$((F+S)) MINIGOLF_MAXFRAMES=$T MINIGOLF_CONFIG=$PWD/tools/original.cfg \
  valgrind --tool=callgrind --callgrind-out-file=$O --collect-atstart=no --toggle-collect=events_run --toggle-collect=frame_update --toggle-collect=frame_snapshot \
  --toggle-collect=frame_sweep --toggle-collect=render_frame $B "$GAMEDATA" work/prof/benchsave$F > /dev/null 2>&1
callgrind_annotate --inclusive=yes $O 2>/dev/null | awk -v t=$T -v f=$F -v s=$S '
  /PROGRAM TOTALS/ { gsub(",","",$1); total=$1 }
  /src\/events.c:events_run/ { gsub(",","",$1); ev=$1 }
  /src\/render.c:render_frame/ { gsub(",","",$1); rf=$1 }
  END { printf "frame %d seed %d: %.0f thousand instructions a tick (events %.0f, drawing %.0f, the rest %.0f)\n", f, s, total/t/1e3, ev/t/1e3, rf/t/1e3, (total-ev-rf)/t/1e3 }'
