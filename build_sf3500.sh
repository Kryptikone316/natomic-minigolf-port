#!/bin/bash
# Cross build for the Datafrog SF3500 (MIPS32r2, little endian, hard float).
# Toolchain: SF3500_TC=<buildroot host folder> (Codescape mips-mti-linux-gnu GCC 6.3, glibc 2.20 sysroot with SDL2),
# or a link to it at work/toolchain. Game data: GAMEDATA or work/gamedata. QEMU: QEMU, work/qemu-mipsel-static or PATH.
#
#   ./build_sf3500.sh           the release: build-sf3500/minigolf.stripped.mipsel
#   TEST=1 ./build_sf3500.sh    all test hooks, for QEMU only: build-sf3500-test/ (never package it)
#
# The release is profile-optimised (the event interpreter is the busy levels' main cost): a first "train" build
# plays several levels under QEMU with random input, and the release is compiled from what that recorded. It needs
# QEMU and the game data (GAMEDATA=...); without them, or with PGO=0, a plain optimised build is made.
# MODE=verify builds the release's game code with the headless hooks, to compare its frames with the PC's.
set -e
cd "$(dirname "$0")"
TC=${SF3500_TC:-$PWD/work/toolchain}
SYSROOT=$TC/mipsel-buildroot-linux-gnu/sysroot
CC=$TC/bin/mips-mti-linux-gnu-gcc
CXX=$TC/bin/mips-mti-linux-gnu-g++
. tools/paths.sh
MODE=${MODE:-${TEST:+test}}
MODE=${MODE:-ship}
ARCH="-mips32r2 -mtune=74kc -mhard-float -EL --sysroot=$SYSROOT"
# -O2 on purpose; no fast-math, no dspr2
CFLAGS="$ARCH -O2 -std=gnu99 -fno-strict-aliasing -Wall -Wno-unused-result -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation -DSF3500 -Isrc -Iplat -I$SYSROOT/usr/include/SDL2"
FAST="-flto -fno-pic -mabicalls -mplt"
NOPIE="-no-pie"                                          # whole-program; plain calls (no GOT) in the program itself
GAME="main load run events ext input render config ui"  # compiled alike in the release and the verify build
PROFILE=$PWD/build-sf3500-profile

PGO=${PGO:-1}
if [ "$PGO" = 1 ] && { [ ! -x "$QEMU" ] || [ ! -e "$GAMEDATA" ]; }; then
  echo "note: no QEMU or game data: building without the play profile"; PGO=0
fi

compile() {   # compile <out dir> <extra flags for game files> <extra for main.c> <extra for plat_sdl.c> <extra link>
  local out=$1 game=$2 mainx=$3 platx=$4 link=$5 f pids=()
  mkdir -p "$out"
  for f in $GAME; do
    local x=$game; [ $f = main ] && x="$game $mainx"
    $CC $CFLAGS $x -c src/$f.c -o "$out/$f.o" & pids+=($!)
  done
  # the music mixer and the platform layer are not in the play profile (the profile run is silent): kept at plain -O2
  $CC $CFLAGS -c src/audio.c -o "$out/audio.o" & pids+=($!)
  for f in blocksort bzlib compress crctable decompress huffman randtable; do      # bzip2 (the installer's music), plain -O2
    $CC $ARCH -O2 -w -c third_party/bzip2/$f.c -o "$out/bz_$f.o" & pids+=($!)
  done
  $CC $CFLAGS $platx -c src/plat_sdl.c -o "$out/plat_sdl.o" & pids+=($!)
  for f in hwdisp joykey hwaudio sf3500_mixer; do
    $CXX $ARCH -O2 -w -fno-exceptions -fno-rtti -Iplat -c plat/$f.cpp -o "$out/plat_$f.o" & pids+=($!)
  done
  for f in "${pids[@]}"; do wait "$f"; done
  $CXX $ARCH $link $NOPIE "$out"/*.o -o "$out/minigolf.mipsel" -lSDL2 -lpthread -ldl -lm
  $TC/bin/mips-mti-linux-gnu-strip -o "$out/minigolf.stripped.mipsel" "$out/minigolf.mipsel"
}

train() {     # record how the game code runs: several screens with random input, silent, under QEMU
  local out=build-sf3500-train n
  rm -rf "$out" "$PROFILE"
  compile "$out" "$FAST -fprofile-generate" "-DMINIGOLF_TRAIN" "-DMINIGOLF_TEST" "$FAST -fprofile-generate"
  for n in 5 8 9 6 4 3 1 35; do
    SDL_VIDEODRIVER=dummy MINIGOLF_SEED=3 MINIGOLF_FRAME=$n MINIGOLF_HEADLESS=1 MINIGOLF_FUZZ=$((n+3)) MINIGOLF_MAXFRAMES=1500 \
      timeout 500 "$QEMU" -L "$SYSROOT" "$out/minigolf.stripped.mipsel" "$GAMEDATA" "$out/save$n" > "$out/train$n.log" 2>&1 \
      || { echo "profile run on screen $n failed: $out/train$n.log"; exit 1; }
  done
  mkdir -p "$PROFILE"; cp "$out"/*.gcda "$PROFILE/"
}

case $MODE in
  test)
    OUT=${OUT:-build-sf3500-test}; compile "$OUT" "-DMINIGOLF_TEST" "" "-DMINIGOLF_TEST" "" ;;
  ship|verify)
    OUT=${OUT:-build-sf3500}; [ $MODE = verify ] && OUT=build-sf3500-verify
    USE=""
    if [ "$PGO" = 1 ]; then
      train
      mkdir -p "$OUT"; cp "$PROFILE"/*.gcda "$OUT/"
      USE="-fprofile-use -Wno-coverage-mismatch"
    fi
    if [ $MODE = verify ]; then compile "$OUT" "$FAST $USE" "-DMINIGOLF_TRAIN" "-DMINIGOLF_TEST" "$FAST $USE"
    else compile "$OUT" "$FAST $USE" "" "" "$FAST $USE"; fi ;;
  *) echo "unknown MODE $MODE"; exit 1 ;;
esac
ls -l "$OUT"/minigolf*.mipsel
