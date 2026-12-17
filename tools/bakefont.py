#!/usr/bin/env python3
"""Bakes Liberation Mono (SIL Open Font License 1.1) at 12 and 16 pixels (the game's text) and 32 and 48 (the port's own screens), 17 and 22 (the game's text at 1.4 times) into src/font.h as 8 bit coverage.

The game's text objects ask Windows for the raster font "Terminal" at 12 and 16 pixels. Wine, and this port, stand in a
monospaced outline font for it; Liberation Mono is what Wine picks. Needs Pillow.

usage: bakefont.py LiberationMono-Regular.ttf LiberationMono-Bold.ttf > src/font.h
"""
import sys
from PIL import ImageFont

FIRST, LAST = 32, 126
SIZES = (12, 16, 32, 48, 17, 22)

def main():
    path, bold = sys.argv[1], sys.argv[2]
    out = []
    out.append('/* Liberation Mono (SIL OFL 1.1: licenses/Liberation-OFL.txt), 8 bit coverage, baked by tools/bakefont.py. */')
    out.append('typedef struct { signed char bx, top; unsigned char w, h, adv; unsigned int off; } Glyph;')
    out.append('typedef struct { int line_h, ascent; const Glyph* g; const unsigned char* cov; } Face;')
    for si, size in enumerate(SIZES):
        font = ImageFont.truetype(bold if size <= 22 else path, size)   # the small sizes are bold: thin strokes turn to haze at 12-22 pixels
        asc, desc = font.getmetrics()
        glyphs, cov = [], bytearray()
        for ch in range(FIRST, LAST + 1):
            c = chr(ch)
            adv = int(round(font.getlength(c)))
            m = font.getmask(c, mode='L')
            w, h = m.size
            bb = font.getbbox(c)
            bx, top = bb[0], bb[1]
            off = len(cov)
            if w and h:
                cov += bytes(m)
            glyphs.append((bx, top, w, h, adv, off))
        out.append('static const unsigned char font_cov%d[] = {' % size)
        for i in range(0, len(cov), 32):
            out.append(' ' + ','.join(str(v) for v in cov[i:i + 32]) + ',')
        if not cov:
            out.append(' 0')
        out.append('};')
        out.append('static const Glyph font_g%d[%d] = {' % (size, len(glyphs)))
        for g in glyphs:
            out.append(' {%d,%d,%d,%d,%d,%d},' % g)
        out.append('};')
        out.append('static const Face face%d = { %d, %d, font_g%d, font_cov%d };' % (size, asc + desc, asc, size, size))
    out.append('static const Face* const faces[6] = { &face12, &face16, &face32, &face48, &face17, &face22 };')
    print('\n'.join(out))

main()
