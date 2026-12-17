#!/usr/bin/env python3
"""Survey objects, frames and event opcodes of the game."""
import struct, sys, collections, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pame import load, chunks, bank, inflate

d, top = load(sys.argv[1])
top_all = collections.defaultdict(list)
for i, b in top: top_all[i].append(b)
u16 = lambda b, o: struct.unpack_from('<H', b, o)[0]
u32 = lambda b, o: struct.unpack_from('<I', b, o)[0]

h = top_all[0x2223][0]
print('apphdr', h.hex(' '))
mods = top_all[0x2234][0]
n = u16(mods, 0); o = 4; modmap = {}
for _ in range(n):
    t, slot = u16(mods, o), u16(mods, o+2); o += 4 + 4 + 8
    e = mods.index(b'\0', o); name = mods[o:e].decode(); o = e+1
    e = mods.index(b'\0', o); o = e+1
    modmap[t] = name
print('modules', modmap)

ob = top_all[0x2229][0]
cnt = u32(ob, 0)
print('object count', cnt)
objs = {}
o = 4
while o + 8 <= len(ob):
    cur = None
    for cid, body in chunks(ob, o):
        i, f, s = struct.unpack_from('<HHI', ob, o); o += 8 + s
        if cid == 0x4444: cur = {'hdr': body, 'id': u16(body,0), 'type': u16(body,2)}
        elif cid == 0x4445: cur['name'] = body.split(b'\0')[0].decode('latin1')
        elif cid == 0x4446: cur['def'] = body
    if cur: objs[cur['id']] = cur
types = collections.Counter(x['type'] for x in objs.values())
print('objects by type', dict(types))
for k, x in sorted(objs.items()):
    print('  obj %3d type %2d %-30r deflen %d tag %r' % (k, x['type'], x.get('name',''), len(x.get('def',b'')), x.get('def',b'')[0x2c:0x30]))

frames = []
for fb in top_all[0x3333]:
    sub = dict(chunks(fb, 0))
    # password frames may continue after a terminator
    frames.append(sub)
acts = collections.Counter(); conds = collections.Counter(); exprs = collections.Counter(); params = collections.Counter()
SIGNED = lambda v: v - 256 if v > 127 else v
def walk_expr(p):
    o = 6
    while o + 4 <= len(p):
        if p[o:o+2] == b'\0\0': break
        t, num, sz = SIGNED(p[o]), p[o+1], u16(p, o+2)
        exprs[(t, num)] += 1
        o += sz
for fi, f in enumerate(frames):
    fh = f.get(0x3334, b'')
    w, hh = struct.unpack_from('<HH', fh)
    pl = f.get(0x3338, b'\0\0\0\0')
    ev = f.get(0x333D, b'')
    nev = 0; progs = 0
    if ev:
        tail = u16(ev, 0x2c); o = 0x2e + 4*tail
        assert ev[o:o+4] == b'ERes', ev[o:o+8]
        o += 8
        while ev[o:o+4] == b'ERev':
            size = u32(ev, o+4); o += 8; end = o + size; progs += 1
            while o < end:
                rs = -struct.unpack_from('<h', ev, o)[0]
                rec = ev[o:o+rs]; o += rs; nev += 1
                nc, na = rec[2], rec[3]
                q = 14
                for kind in ['c']*nc + ['a']*na:
                    ls = u16(rec, q); r = rec[q:q+ls]; q += ls
                    hl = 14 if kind == 'c' else 12
                    key = (SIGNED(r[2]), SIGNED(r[3]))
                    (conds if kind=='c' else acts)[key] += 1
                    pn = r[hl-1] if True else 0
                    po = hl
                    while po + 4 <= len(r):
                        ps, pt = u16(r, po), u16(r, po+2)
                        if ps < 4: break
                        params[pt] += 1
                        if pt in (15,22,23,27,45): walk_expr(r[po:po+ps])
                        po += ps
                assert q == rs, (q, rs, nc, na, rec.hex(' '))
        assert ev[o:o+4] == b'<<ER', ev[o:o+8]
    print('frame %2d %4dx%-4d %-28r placed %4d events %4d progs %d chunks %s' % (fi, w, hh, f.get(0x3335,b'').split(b'\0')[0].decode('latin1'), u32(pl,0), nev, progs, [hex(k) for k in f]))
for nm, c in [('conditions',conds),('actions',acts),('expressions',exprs)]:
    print(nm, 'distinct', len(c), 'total', sum(c.values()))
    for k, v in sorted(c.items()): print('   ', k, v)
print('param types', sorted(params.items()))
for bid in (0x6666,0x6667,0x6668,0x6669):
    items = list(bank(top_all[bid][0]))
    print(hex(bid), len(items), 'decoded bytes', sum(len(x) for _,x in items))
    if bid != 0x6666:
        for hd, x in items:
            print('   ', hd, len(x), x[:110])
