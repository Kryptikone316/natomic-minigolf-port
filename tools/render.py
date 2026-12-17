#!/usr/bin/env python3
"""Render each frame's start layout to PNG (research check, local only)."""
import struct, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pame import *
from PIL import Image

app, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
d, top = load(app)
t = dict(top)
S = lambda f, b, o: struct.unpack_from('<' + f, b, o)

def image(x):
    w, h = S('HH', x, 10)
    hx, hy = S('hh', x, 16)
    data = x[24:]
    row = w + ((w * 3) % 2)          # rows padded to an even byte count
    px = bytearray(w * h * 3)
    p = pos = 0
    def put(c):
        nonlocal pos
        cx, cy = pos % row, pos // row
        if cx < w and cy < h:
            px[(cy * w + cx) * 3:(cy * w + cx) * 3 + 3] = c[::-1]
        pos += 1
    while p < len(data):
        c = data[p]; p += 1
        if c == 0: break
        if c > 128:
            for _ in range(c - 128):
                put(data[p:p+3]); p += 3
        else:
            for _ in range(c): put(data[p:p+3])
            p += 3
    return Image.frombytes('RGB', (w, h), bytes(px)), hx, hy, pos, row * h

imgs = {}
short = 0
for h, x in bank(t[0x6666]):
    im, hx, hy, pos, need = image(x)
    short += pos != need
    imgs[h] = (im, hx, hy)
print('images', len(imgs), 'size mismatches', short)

objs = {}
ob = t[0x2229]; o = 4
while o + 8 <= len(ob):
    s = S('I', ob, o + 4)[0]
    cid, body = next(chunks(ob, o)); o += 8 + s
    if cid == 0x4444: cur = {'type': S('H', body, 2)[0], 'ink': S('H', body, 8)[0], 'inkflags': S('H', body, 10)[0]}; objs[S('H', body, 0)[0]] = cur
    if cid == 0x4446: cur['def'] = body

def first_image(ob):
    b = ob['def']; ty = ob['type']
    if ty == 1:
        return S('H', b, 8)[0], None
    if ty == 0:
        return None, None
    a = S('H', b, 6)[0]
    if not a: return None, None
    n = S('H', b, a + 2)[0]
    for i in range(n):
        ao = S('H', b, a + 4 + 2 * i)[0]
        if not ao: continue
        for dr in range(32):
            do = S('H', b, a + ao + 2 * dr)[0]
            if do:
                q = a + ao + do
                cnt = S('H', b, q + 6)[0]
                return S('H', b, q + 8)[0], S('B', b, 0x28)[0]
    return None, None

from collections import Counter
bad = Counter()
for fi, fb in enumerate(v for i, v in top if i == 0x3333):
    sub = dict(chunks(fb, 0))
    w, h = S('HH', sub[0x3334], 0)
    bg = sub[0x3334][4:7]
    can = Image.new('RGB', (w, h), (bg[0], bg[1], bg[2]))
    pl = sub.get(0x3338, b'\0\0\0\0')
    for k in range(S('I', pl, 0)[0]):
        iid, oid, x, y, link = S('HHhhI', pl, 4 + 12 * k)
        if link: continue
        ob = objs[oid]
        hdl, fl = first_image(ob)
        if hdl is None or hdl not in imgs:
            bad[ob['type']] += 1; continue
        if ob['type'] == 2 and not fl & 8: continue   # starts hidden
        im, hx, hy = imgs[hdl]
        if ob['type'] == 1: hx = hy = 0
        key = im.getpixel((0, 0))
        rgba = im.convert('RGBA')
        if ob['type'] != 1 or ob['inkflags'] & 0x1000 or ob['ink'] == 1:
            rgba.putdata([(r, g, b, 0 if (r, g, b) == (0, 0, 0) else 255) for r, g, b, a in rgba.getdata()])
        can.paste(rgba, (x - hx, y - hy), rgba)
    can.save('%s/frame%02d.png' % (out, fi))
print('not drawn by type', dict(bad))
