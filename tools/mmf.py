#!/usr/bin/env python3
"""Full object model of the MMF 1.5 package (research tool, pairs with pame.py)."""
import struct
from pame import load, chunks, bank


def S(fmt, b, o):
    return struct.unpack_from('<' + fmt, b, o)


def U16(b, o):
    return S('H', b, o)[0]


def cstr(b, o=0):
    e = b.find(b'\0', o)
    return b[o:e if e >= 0 else len(b)].decode('latin1')


def movement(b, o):
    player, kind, moving = S('HHB', b, o)
    m = {'player': player, 'type': kind, 'moving': moving, 'dirs': S('I', b, o + 8)[0]}
    p = o + 12
    if kind == 3:
        m.update(zip(('speed', 'acc', 'dec', 'bounce', 'directions'), S('HHHHI', b, p)))
    elif kind == 4:
        m.update(zip(('speed', 'randomizer', 'angles', 'security', 'dec'), S('5H', b, p)))
    elif kind == 5:
        n, lo, hi, loop, repos, rev = S('HHHBBB', b, p)
        m.update(min=lo, max=hi, loop=loop, reposition=repos, reverse=rev, steps=[])
        q = p + 10
        for _ in range(n):
            size = b[q + 1]
            sp, dr, dx, dy, cs, sn, ln, pause = S('BBhhhhhh', b, q + 2)
            m['steps'].append((sp, dr, dx, dy, cs, sn, ln, pause))
            q += size
    return m


def animations(b, a):
    n = U16(b, a + 2)
    out = {}
    for i in range(n):
        ao = U16(b, a + 4 + 2 * i)
        if not ao:
            continue
        dirs = {}
        for d in range(32):
            do = U16(b, a + ao + 2 * d)
            if do:
                q = a + ao + do
                mn, mx, rep, back, cnt = S('BBhHH', b, q)
                dirs[d] = {'min': mn, 'max': mx, 'repeat': rep, 'back': back,
                           'frames': list(S('%dH' % cnt, b, q + 8))}
        out[i] = dirs
    return out, n


def definition(o):
    b, t = o['def'], o['type']
    if t == 0:
        o['obstacle'], o['colmode'], o['w'], o['h'], border = S('HHHHH', b, 4)
        o['border'] = border
        o['bordercolor'] = S('I', b, 14)[0]
        o['shape'], o['fill'] = S('HH', b, 18)
        o['fillargs'] = bytes(b[22:])
        if o['fill'] == 3:
            o['image'] = U16(b, 22)
        return
    if t == 1:
        o['obstacle'], o['colmode'], o['image'] = S('HHH', b, 4)
        return
    mv, an = S('HH', b, 4)
    cnt, sysoff = S('HH', b, 10)
    o['oeflags'] = U16(b, 0x12)
    quals = []
    for i in range(8):
        q = U16(b, 0x14 + 2 * i)
        if q == 0xFFFF:
            break
        quals.append(q)
    o['qualifiers'] = quals
    ext, values = S('HH', b, 0x24)
    o['flags'] = U16(b, 0x28)
    o['tag'] = b[0x2C:0x30].decode('latin1')
    o['backcolor'] = S('I', b, 0x30)[0]
    if mv:
        o['movement'] = movement(b, mv)
    if an:
        o['anims'], o['nanims'] = animations(b, an)
    if values:
        n = U16(b, values)
        o['values'] = list(S('%di' % n, b, values + 2))
    if t == 7 and cnt:
        o['initial'], o['minimum'], o['maximum'] = S('iii', b, cnt + 2)
    if t in (5, 6, 7) and sysoff:
        w, h, player, disp, fl = S('HHHHH', b, sysoff + 4)
        o.update(w=w, h=h, player=player, display=disp, cflags=fl)
        if disp in (1, 4):
            n = U16(b, sysoff + 14)
            o['digits'] = list(S('%dH' % n, b, sysoff + 16))
    if t == 3 and sysoff:
        w, h, n = S('HHH', b, sysoff + 4)
        paras = []
        for i in range(n):
            p = sysoff + U16(b, sysoff + 10 + 2 * i)
            size, font, color, fl = S('HHIH', b, p)
            paras.append({'font': font, 'color': color, 'flags': fl, 'text': cstr(b, p + 10)})
        o.update(w=w, h=h, paragraphs=paras)
    if ext and t >= 32:
        o['editdata'] = bytes(b[ext:])


def expression(p, o):
    """Tokens from offset o up to the (0,0) terminator."""
    toks = []
    while True:
        t, num = S('bB', p, o)
        if t == 0 and num == 0:
            return toks
        size = U16(p, o + 2)
        tk = {'t': t, 'n': num}
        body = p[o + 4:o + size]
        if t == -1:
            if num == 0:
                tk['int'] = S('i', body, 0)[0]
            elif num == 3:
                tk['str'] = cstr(body)
            elif num == 23:
                tk['float'] = S('d', body, 0)[0]
            elif num == 24 or num == 50:
                tk['raw'] = body.hex()
        elif t >= 2 or t == -7:
            tk['obj'], tk['list'] = S('Hh', body, 0)
            if len(body) > 4:
                tk['extra'] = S('H', body, 4)[0]
        elif body:
            tk['raw'] = body.hex()
        toks.append(tk)
        o += size


def parameter(r):
    size, t = S('HH', r, 0)
    d = r[4:size]
    q = {'type': t, 'raw': bytes(d)}
    if t == 1:
        q['list'], q['obj'], q['otype'] = S('hHH', d, 0)
    elif t == 2:
        q['ms'], q['loops'] = S('ii', d, 0)
    elif t in (3, 4, 10, 11, 12):
        q['value'] = S('h', d, 0)[0]
    elif t == 5:
        q['value'] = S('i', d, 0)[0]
    elif t in (6, 7):
        q['handle'], q['sflags'] = S('HH', d, 0)
        q['name'] = cstr(d, 4)
    elif t in (9, 16, 18, 21):
        (q['parent'], q['pflags'], q['x'], q['y'], q['slope'], q['angle'], q['dir'],
         q['parenttype'], q['plist'], q['layer']) = S('HHhhhhihhh', d, 0)
        if t in (9, 18):
            q['instance'], q['obj'] = S('HH', d, 22)
            if t == 18:
                q['shootspeed'] = S('H', d, 30)[0]
    elif t == 13:
        q['ms'] = S('i', d, 0)[0]
    elif t == 14:
        q['key'] = S('H', d, 0)[0]
    elif t in (15, 22, 23, 27, 45, 46, 52, 53, 54):
        q['cmp'] = S('h', d, 0)[0]
        q['expr'] = expression(d, 2)
    elif t == 19:
        q['zone'] = S('hhhh', d, 0)
    elif t == 24:
        q['color'] = S('I', d, 0)[0]
    elif t == 26:
        q['item'] = S('H', d, 0)[0]
    elif t == 29:
        q['mask'] = S('I', d, 0)[0]
    elif t == 38:
        q['gflags'], q['id'] = S('HH', d, 0)
        q['name'] = cstr(d, 4)
    elif t == 39:
        q['pointer'], q['id'] = S('ih', d, 0)
    elif t == 49 or t == 50:
        q['index'] = S('H', d, 0)[0]
    elif t == 44:
        q['key'] = S('H', d, 0)[0]
    elif t == 45:
        pass
    return q


def ace(r, cond):
    size, t, num, obj, lst, fl, fl2, np, deft = S('HbbHhBBBB', r, 0)
    a = {'t': t, 'n': num, 'obj': obj, 'list': lst, 'flags': fl, 'flags2': fl2,
         'def': deft, 'params': []}
    o = 12
    if cond:
        a['ident'] = U16(r, 12)
        o = 14
    for _ in range(np):
        ps = U16(r, o)
        a['params'].append(parameter(r[o:o + ps]))
        o += ps
    assert o <= size, (o, size)
    return a


def events(ev):
    if not ev:
        return {'header': b'', 'programs': []}
    start = 0x2e + 4 * U16(ev, 0x2c)
    assert ev[start:start + 4] == b'ERes'
    head, o = bytes(ev[:start]), start + 8
    programs = []
    while ev[o:o + 4] == b'ERev':
        size = S('I', ev, o + 4)[0]
        o += 8
        end, rows = o + size, []
        while o < end:
            rs = -S('h', ev, o)[0]
            rec = ev[o:o + rs]
            o += rs
            nc, na = rec[2], rec[3]
            row = {'head': bytes(rec[:14]), 'flags': U16(rec, 4), 'line': U16(rec, 10),
                   'conds': [], 'acts': []}
            q = 14
            for i in range(nc + na):
                ls = U16(rec, q)
                row['conds' if i < nc else 'acts'].append(ace(rec[q:q + ls], i < nc))
                q += ls
            assert q == rs
            rows.append(row)
        programs.append(rows)
    assert ev[o:o + 4] == b'<<ER'
    return {'header': head, 'programs': programs}


def qualifier_table(head):
    """Bytes of the ER>> header; kept raw for study."""
    return head


class App:
    def __init__(self, path):
        _, top = load(path)
        multi = {}
        for i, b in top:
            multi.setdefault(i, []).append(b)
        one = {k: v[0] for k, v in multi.items()}
        h = one[0x2223]
        self.header = h
        self.name = cstr(one[0x2224])
        ob = one[0x2229]
        self.objects = {}
        o, cur = 4, None
        while o + 8 <= len(ob):
            size = S('I', ob, o + 4)[0]
            cid, body = next(chunks(ob, o))
            o += 8 + size
            if cid == 0x4444:
                oid, typ = S('HH', body, 0)
                ink, inkflags, amount = S('HHI', body, 8)
                cur = {'id': oid, 'type': typ, 'ink': ink, 'inkflags': inkflags,
                       'inkamount': amount, 'name': ''}
                self.objects[oid] = cur
            elif cid == 0x4445:
                cur['name'] = cstr(body)
            elif cid == 0x4446:
                cur['def'] = body
        for x in self.objects.values():
            definition(x)
        self.item_table = list(S('%dH' % (len(one[0x222B]) // 2), one[0x222B], 0))
        self.frames = []
        for fb in multi[0x3333]:
            sub = {}
            for cid, body in chunks(fb, 0):
                sub[cid] = body
            fh = sub[0x3334]
            f = {'w': U16(fh, 0), 'h': U16(fh, 2), 'bg': bytes(fh[4:8]),
                 'flags': U16(fh, 8), 'name': cstr(sub.get(0x3335, b'')), 'placed': [],
                 'raw': sub}
            pl = sub.get(0x3338)
            if pl:
                for k in range(S('I', pl, 0)[0]):
                    iid, oid, x, y, link = S('HHhhI', pl, 4 + 12 * k)
                    f['placed'].append({'iid': iid, 'obj': oid, 'x': x, 'y': y, 'link': link})
            f['events'] = events(sub.get(0x333D))
            self.frames.append(f)
        self.images = dict(bank(one[0x6666]))
        self.fonts = dict(bank(one[0x6667]))
        self.sounds = dict(bank(one[0x6668]))
        self.music = dict(bank(one[0x6669])) if 0x6669 in one else {}
