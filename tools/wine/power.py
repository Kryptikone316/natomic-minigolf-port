#!/usr/bin/env python3
"""usage: power.py screenshot... : how long the POWER bar's blue fill is, in pixels (the bar moves from hole to hole).
Screenshots of the whole 1024x768 virtual screen (window at 192,167) or of the game's own 640x480 picture."""
import sys
from PIL import Image

for f in sys.argv[1:]:
    im = Image.open(f).convert('RGB')
    if im.size == (1024, 768):
        im = im.crop((192, 167, 832, 647))
    best = (0, 0, 0)
    for y in range(100, 300):
        run = 0
        for x in range(60, 460):
            r, g, b = im.getpixel((x, y))
            run = run + 1 if abs(r - 41) < 12 and abs(g - 85) < 12 and abs(b - 156) < 14 else 0
            best = max(best, (run, x, y))
    print(f, 'fill %d px, ends at x %d' % best[:2])
