# Mini Golf port: developer notes

The game is Natomic Studios' Mini Golf (MMF 1.5 build 106). The runtime is the MMF 1.5 runtime of the Hurdler
port (itself from A Game with a Kitty), adapted: see `git log` for the untouched baseline.

## Data
`src/load.c` reads minigolf.zip, the Clickteam installer inside it, or golf.exe. Installer: chunk list after the PE
image; chunk 0x7F7F holds the files as Clickteam-deflate streams.

## What this game needed beyond the baseline
- next-screen action (-3,0); screen numbers past the end clamp to the last screen ("out of strokes" jumps to 14 of 13)
- OR ink (flashes, sparks); an object whose only animation is "disappearing" removes itself
- an object not moving at start reads speed 0; "every N ms" is a countdown that only runs while its row reaches it
- bounce, shoot, force direction; node-reached, near-window-edge, none-left conditions; String Parser, Mixer, DMC
- sounds and music carry over screens (header newFlags bit 0 is set); MIDI through TinySoundFont; mixer calls ignored (no audible effect in the recorded original)

- path movement (the tutorial's arrow): MMF 1.5 path points are plain 14 byte records
- "upon collision" with an object fires once when the contact starts (the baseline treated it as a plain overlap: after
  a splash the water check, still on the sunk ball, sank every new ball as it appeared)
- corners: a second wall one step further on is turned away from at once, or the ball leaves the course

## Checked against a recording of the original (youtube.com/watch?v=AF0s4HY4w6g)
The first shot of the round, replayed (aim 5, power 70): same wall turning points within 3 px, never more than
25 px apart over 750 px, rest points 9 px apart. Also matching: aim turns a step per 200 ms, power fills at one step
per tick (50 ticks a second), a new ball uses the power set, the trail leaves no dots behind, the golfer flashes
white, tutorial typing speed and arrow, the title tune carries through all the holes.

## Checked against the original under Wine (same inputs in both, screen recorded at 50 a second)
- water: the ball sinks in 0.78 s as in the original; a new ball appears at the tee and stays dry; a second press while
  it rolls does not count. The "bouncing ball" movement has no speed range, so its animations run half way between the
  two settings (50 for the sinking); things that never move run at the minimum (the water)
- sand: same resting spot within 4 px
- teleport shot (hole 10): the same path within 2 px over six walls. At the very end the original's ball stopped about
  4 px from the port's, just clear of a pad; the port's touched the pad by 2x2 px and teleported
- tried and dropped: a 2 px wall margin for the ball (its turns are sampled short of the port's) - it spoils the paths

## Still open
- music is quieter against the effects than in the recording; set by ear on the device
- the font

## Comparing with the original (needs Wine, Xvfb, xdotool, ffmpeg; never distribute the test copies)
    tools/wine/mktest.py golf.exe h8.exe 9          a copy that starts on screen 9 (hole 8)
    tools/wine/play.sh h8.exe out actions.sh        private virtual screen, no sound; helpers in the script's head
    tools/wine/power.py out/aimed.png               the power really set (keys are held by time: compare before replaying)
The exe needs cncs232.dll and bass.dll from the installer beside it, and cncs232.dll copied once more as cncs32.dll
(the string extension's name for it). play.sh selects Wine's GDI renderer: with the default one the virtual screen
draws in software OpenGL and the game runs at half speed, which looks like a physics difference and is not one.

## Build and test
    ./build_host.sh            (SAN=1 for the checking build)
    SF3500_TC=<buildroot host folder> ./build_sf3500.sh    (TEST=1 for QEMU builds)
    ./package.sh
Test hooks (host and TEST=1 builds): MINIGOLF_HEADLESS, _FRAME (0 title, 1 tutorial, 2-11 holes, 12 results),
_FUZZ, _JOY "tick:mask,...", _SHOTS/_SHOT_FRAMES, _MAXFRAMES, _SCORE, _TRACE/_TRACEOBJ, _SF2, _LAUNCHER.
B_LEFT=1 B_RIGHT=2 B_UP=4 B_DOWN=8 B_A=16 B_START=1024.
On screen 2 the pad script "80:1,130:0,140:4,183:0,193:16,198:0" holes in one and loads screen 3.

## Device black screen (2026-12-17) and the 854 px limit
First device run: black screen, static audio. log.txt: thousands of "Frame is too large than screen size" with
`video_driver_setting 640 480 1 img_w:856 img_h:480`. The 16:9 side-bar padding rounded 480*16/9 = 853 up to 856 (multiple of 8),
and the panel is 854 wide, so the driver dropped every frame. `hwdisp_present` now clamps the padded width to 854
(plat/hwdisp.cpp); the frame is 854x480 with 107 px bars. The QEMU stub driver (work/qemu/stubdriver.c) now rejects frames
wider or taller than 854 the way the real one does, so this can be caught in QEMU. Select+Start quits after a 500 ms hold
(taps do nothing by design).

## Drawing only what changed (2026-12-17)
The device log showed ~12 ms of drawing and ~7.5 ms of presenting per picture, with a third of the pictures skipped. Most of
that was copying the whole 640x480 scene twice (scene -> picture, picture -> padded buffer) when only the ball, the golfer,
the power bar and the HUD change. `render_frame` (src/render.c) now keeps the picture between ticks: each object's look is
a small record (`Sig`), objects whose record changed (or came/went) mark the 32x32 blocks they covered, each run of marked
blocks is rebuilt from the scenery and the objects on top are drawn again in order, clipped to the run. Any other writer of the
buffer calls `plat_fb()`, which invalidates (`render_invalidate`) so the next picture is drawn whole; `plat_fb_game()` is for
`render_frame` only. `render_changed()` gives the rebuilt runs to `hwdisp_hint_changed`, so the padded buffer only copies those.
Checks: `MINIGOLF_INCCHECK=1` (test builds) redraws every picture in full and compares (exit 3 on a difference);
`MINIGOLF_FULLDRAW=1` turns the incremental path off; `HWDISP_PADCHECK=1` compares the padded buffer with a fresh padding on
every present. 13 screens x 1500 fuzzed ticks: no difference, and every frame hash is identical to the old full renderer's
(PC and MIPS/QEMU). About 5-13% of the picture is rebuilt per tick in the fuzz runs.
