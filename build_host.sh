#!/bin/bash
# Desktop build for development and tests: SDL2 window, keyboard (arrows, Z=A, X=B, C=X, Enter=START).
# SAN=1 adds the memory and undefined-behaviour checkers.
set -e
cd "$(dirname "$0")"
OUT=${OUT:-build-host}
mkdir -p "$OUT"
gcc -std=gnu99 ${SAN:+-fsanitize=address,undefined -fno-omit-frame-pointer} -O2 -g -DMINIGOLF_TEST -Wall -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation \
  -Isrc $(sdl2-config --cflags) \
  src/main.c src/load.c src/run.c src/events.c src/ext.c src/input.c src/config.c src/render.c src/ui.c src/audio.c src/plat_sdl.c third_party/bzip2/blocksort.c third_party/bzip2/bzlib.c third_party/bzip2/compress.c third_party/bzip2/crctable.c third_party/bzip2/decompress.c third_party/bzip2/huffman.c third_party/bzip2/randtable.c \
  -o "$OUT/minigolf${SAN:+-san}" $(sdl2-config --libs) -lm -lpthread
ls -l "$OUT/minigolf${SAN:+-san}"
