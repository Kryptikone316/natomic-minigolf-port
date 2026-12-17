#!/usr/bin/env python3
"""Checks that every message in the game fits its box when lines are wrapped with the font they are drawn in.

Reads the event listings (work/dump/, made by tools/dump.py) and the glyph widths in src/font.h.
usage: textfit.py [textbox-width]
"""
import glob
import os
import re
import sys

os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
faces = open('src/font.h').read().split('font_glyphs')[1].split('\n {\n')[1:4]
ADV = [[int(m) for m in re.findall(r'\{-?\d+,-?\d+,\d+,\d+,(\d+),\{', f.split('\n },')[0])] for f in faces]


def width(face, s):
    return sum(ADV[face][ord(c) - 32 if 32 <= ord(c) < 127 else ord('?') - 32] for c in s)


def wrap(face, text, w):
    lines = []
    for para in text.replace('\r', '').split('\n'):
        line = None
        for word in para.split(' '):
            if line is None:
                line = word
            elif width(face, (line + ' ' + word).rstrip()) <= w:
                line += ' ' + word
            else:
                lines.append(line)
                line = word
        lines.append(line or '')
    return lines


def messages(name):
    found = set()
    for f in glob.glob('work/dump/frame*.txt'):
        for m in re.finditer(r'-> %s#\d+\.ext56\((["\'])(.*)\1\)\n' % name, open(f).read()):
            found.add(m.group(2).encode().decode('unicode_escape'))
    return sorted(found)


box = int(sys.argv[1]) if len(sys.argv) > 1 else 150
for name, face, w, most in (('Textboxtext', 1, box, 3), ('BottomTextText', 0, 150, 2), ('Charaname', 0, 69, 1)):
    texts = messages(name)
    counts, bad = {}, []
    for t in texts:
        lines = wrap(face, t, w)
        while lines and not lines[-1].strip():
            lines.pop()
        counts[len(lines)] = counts.get(len(lines), 0) + 1
        wide = max((width(face, l.rstrip()) for l in lines), default=0)
        if len(lines) > most or wide > w:
            bad.append((lines, wide))
    print('%s: %d messages, width %d, lines needed %s, do not fit %d' % (name, len(texts), w, dict(sorted(counts.items())), len(bad)))
    for lines, wide in bad:
        print('    widest %3d: %s' % (wide, ' | '.join(lines)))
