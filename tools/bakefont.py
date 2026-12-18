#!/usr/bin/env python3
"""Bakes Liberation Sans (SIL Open Font License 1.1; metrically like the Arial the game asks for) into src/font.h as
8 bit coverage, characters 32-255 (Latin-1: the game's text has a copyright sign).

usage: bakefont.py LiberationSans-Regular.ttf LiberationSans-Bold.ttf > src/font.h
"""
import sys
from PIL import ImageFont

FIRST, LAST = 32, 255
# (name, pixel size, bold): the game's four fonts, then the port's own screens
FACES = (('a11', 11, 0), ('b13', 13, 1), ('b16', 16, 1), ('a27', 27, 0), ('ui16', 16, 1), ('ui32', 32, 1), ('ui48', 48, 1))

def main():
    paths = sys.argv[1], sys.argv[2]
    out = ['/* Liberation Sans (SIL OFL 1.1: licenses/Liberation-OFL.txt), 8 bit coverage, baked by tools/bakefont.py. */',
           'typedef struct { signed char bx, top; unsigned char w, h, adv; unsigned int off; } Glyph;',
           'typedef struct { int line_h, ascent; const Glyph* g; const unsigned char* cov; } Face;']
    for name, size, bold in FACES:
        font = ImageFont.truetype(paths[bold], size)
        asc, desc = font.getmetrics()
        glyphs, cov = [], bytearray()
        for ch in range(FIRST, LAST + 1):
            c = chr(ch) if ch < 127 or ch >= 160 else ' '
            adv = int(round(font.getlength(c)))
            m = font.getmask(c, mode='L')
            w, h = m.size
            bb = font.getbbox(c)
            off = len(cov)
            if w and h:
                cov += bytes(m)
            glyphs.append((bb[0], bb[1], w, h, adv, off))
        out.append('static const unsigned char font_cov_%s[] = {' % name)
        for i in range(0, len(cov), 32):
            out.append(' ' + ','.join(str(v) for v in cov[i:i + 32]) + ',')
        out.append('};')
        out.append('static const Glyph font_g_%s[%d] = {' % (name, len(glyphs)))
        out += [' {%d,%d,%d,%d,%d,%d},' % g for g in glyphs]
        out.append('};')
        out.append('static const Face face_%s = { %d, %d, font_g_%s, font_cov_%s };' % (name, asc + desc, asc, name, name))
    out.append('static const Face* const faces[%d] = { %s };' % (len(FACES), ', '.join('&face_' + f[0] for f in FACES)))
    print('\n'.join(out))

main()
