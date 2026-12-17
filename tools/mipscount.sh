#!/bin/bash
# usage: mipscount.sh <test or verify MIPS binary> <screen> <from tick> <to tick> : instructions run per tick between them
cd "$(dirname "$0")/.."
. tools/paths.sh; D=$GAMEDATA; Q=$QEMU; SR=$SYSROOT
mkdir -p work/prof/mc; [ -x work/prof/mc/count ] || g++ -O2 tools/mipscount.cpp -o work/prof/mc/count || exit 1
run() {
  SDL_VIDEODRIVER=dummy MINIGOLF_SEED=1 MINIGOLF_FRAME=$2 MINIGOLF_HEADLESS=1 MINIGOLF_MAXFRAMES=$(($3+1)) \
    $Q -L $SR -d in_asm,exec,nochain "$1" "$D" work/prof/mc/save$2 2>&1 >/dev/null | work/prof/mc/count
}
a=$(run "$1" $2 $3); b=$(run "$1" $2 $4)
python3 -I -c "print('screen $2: %.2f million MIPS instructions per tick' % (($b - $a) / ($4 - $3) / 1e6))"
