#!/usr/bin/env python3
"""Reader for the Multimedia Fusion 1.5 package inside Mini Golf.exe (research tool).

Usage: pame.py Mini Golf.exe            -> summary on stdout
Formats follow the public KlikBack MMF 1.0/1.5 specs and Anaconda's notes.
"""
import struct, sys

CLC = [18, 17, 16] + list(range(16))
LBASE = [3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258]
LEXT = [0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0]
DBASE = [1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577]
DEXT = [0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13]


def inflate(data, pos=0):
    """One Clickteam stream: 3-bit type (5 fixed, 6 dynamic, 7 stored) + final bit."""
    bit = pos * 8
    out = bytearray()

    def bits(n):
        nonlocal bit
        v = 0
        for i in range(n):
            v |= ((data[bit >> 3] >> (bit & 7)) & 1) << i
            bit += 1
        return v

    def tree(lengths):
        count = [0] * 16
        for l in lengths:
            count[l] += 1
        count[0] = 0
        syms = sorted((l, s) for s, l in enumerate(lengths) if l)
        return count, [s for _, s in syms]

    def sym(t):
        count, table = t
        s = cur = ln = 0
        while True:
            cur = 2 * cur + bits(1)
            ln += 1
            s += count[ln]
            cur -= count[ln]
            if cur < 0:
                return table[s + cur]

    while True:
        kind = bits(3)
        final = bits(1)
        if kind == 7:
            bit = (bit + 7) & ~7
            n = bits(16)
            p = bit >> 3
            out += data[p:p + n]
            bit += n * 8
        elif kind in (5, 6):
            if kind == 5:
                lt = tree([8] * 144 + [9] * 112 + [7] * 24 + [8] * 8)
                dt = tree([5] * 32)
            else:
                hl, hd, hc = bits(5) + 257, bits(5) + 1, bits(4) + 4
                cl = [0] * 19
                for i in range(hc):
                    cl[CLC[i]] = bits(3)
                ct = tree(cl)
                L = []
                while len(L) < hl + hd:
                    s = sym(ct)
                    if s == 16: L += [L[-1]] * (bits(2) + 3)
                    elif s == 17: L += [0] * (bits(3) + 3)
                    elif s == 18: L += [0] * (bits(7) + 11)
                    else: L.append(s)
                lt, dt = tree(L[:hl]), tree(L[hl:])
            while True:
                s = sym(lt)
                if s == 256: break
                if s < 256: out.append(s)
                else:
                    s -= 257
                    n = LBASE[s] + bits(LEXT[s])
                    d = sym(dt)
                    off = DBASE[d] + bits(DEXT[d])
                    for _ in range(n):
                        out.append(out[-off])
        else:
            raise ValueError('block type %d' % kind)
        if final:
            return bytes(out), (bit + 7) // 8


def chunks(b, o=0):
    while o + 8 <= len(b):
        i, f, s = struct.unpack_from('<HHI', b, o)
        body = b[o + 8:o + 8 + s]
        assert len(body) == s, 'truncated chunk'
        if f & 1:
            want = struct.unpack_from('<I', body)[0]
            dec, p = bytearray(), 4
            while len(dec) < want:
                x, p = inflate(body, p)
                dec += x
            assert len(dec) == want
            body = bytes(dec)
        o += 8 + s
        yield i, body
        if i == 0x7F7F:
            return


def load(path):
    d = open(path, 'rb').read()
    p = -1
    while True:
        p = d.index(b'PAME', p + 1)
        if d[p + 16:p + 18] == b'\x23\x22':
            return d, list(chunks(d, p + 16))


def bank(body):
    n = struct.unpack_from('<I', body)[0]
    o = 4
    for _ in range(n):
        h, size = struct.unpack_from('<II', body, o)
        data, o = inflate(body, o + 8)
        assert len(data) == size, (h, len(data), size)
        yield h, data


if __name__ == '__main__':
    d, top = load(sys.argv[1])
    for i, b in top:
        print(hex(i), len(b), b[:60] if i < 0x3000 else '')
