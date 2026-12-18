#!/bin/bash
# usage (on a desktop with Wine, Xvfb, xdotool, ffmpeg): play.sh <exe> <outdir> <actions.sh>
# Runs the exe on a private virtual screen with no sound, then sources actions.sh (helpers: shot NAME, tap KEY,
# hold KEY SECONDS, rec NAME, recstop). Stops only what it started.
EXE=$(realpath "$1"); OUT=$(realpath -m "$2"); ACT=$(realpath "$3"); W=$(dirname "$OUT"); mkdir -p "$OUT"
unset WAYLAND_DISPLAY
export WINE_D3D_CONFIG="renderer=gdi" WINEPREFIX=$W/prefix WINEDEBUG=${DBG:-err+all,warn+module} WINEARCH=win32 WINEDLLOVERRIDES="mscoree,mshtml,winemenubuilder.exe,winepulse.drv,winealsa.drv,wineoss.drv=d"
DF=$(mktemp "$W/.display.XXXX")
Xvfb -displayfd 3 -screen 0 1024x768x${DEPTH:-24} -nolisten tcp >/dev/null 2>&1 3>"$DF" & XP=$!
for i in $(seq 100); do [ -s "$DF" ] && break; sleep 0.1; done
export DISPLAY=:$(cat "$DF"); rm -f "$DF"
[ "$DISPLAY" = ":" ] && { echo "no virtual screen"; kill $XP; exit 1; }
cd "$(dirname "$EXE")"
(timeout 600 wine "$EXE"; echo "wine exit $?") > "$OUT/wine.log" 2>&1 &
REC=
shot() { ffmpeg -loglevel error -y -f x11grab -video_size 1024x768 -i "$DISPLAY" -frames:v 1 "$OUT/$1.png"; }
tap() { xdotool keydown "$1"; sleep 0.12; xdotool keyup "$1"; sleep 0.2; }
hold() { xdotool keydown "$1"; sleep "$2"; xdotool keyup "$1"; }
rec() { ffmpeg -loglevel error -y -f x11grab -draw_mouse 0 -framerate 50 -video_size 1024x768 -i "$DISPLAY" -c:v ffv1 "$OUT/$1.mkv" < /dev/null > "$OUT/$1.rec.log" 2>&1 & REC=$!; sleep 0.5; }
recstop() { [ -n "$REC" ] && { kill -INT $REC; wait $REC; REC=; }; }
source "$ACT"
recstop
wineserver -k 2>/dev/null
kill $XP; wait $XP 2>/dev/null
echo done
