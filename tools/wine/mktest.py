#!/usr/bin/env python3
"""usage: mktest.py golf.exe out.exe N : a test copy of the original that starts on screen N (0 title, 2 first hole).
The screen chunks 0 and N are swapped, so the program opens screen N first. Never distribute the result."""
import struct, sys


def main(src, dst, n):
    d = open(src, 'rb').read()
    p = -1
    while True:
        p = d.index(b'PAME', p + 1)
        if d[p + 16:p + 18] == b'\x23\x22':
            break
    o, spans, ids = p + 16, [], []
    while o + 8 <= len(d):
        i, _, size = struct.unpack_from('<HHI', d, o)
        ids.append(i)
        if i == 0x3333:
            spans.append((o, o + 8 + size))
        o += 8 + size
        if i == 0x7F7F:
            break
    print('chunks:', ' '.join(hex(i) for i in ids if i != 0x3333), '| screens:', len(spans))
    parts = [d[a:b] for a, b in spans]
    parts[0], parts[n] = parts[n], parts[0]
    out, last = bytearray(), 0
    for (a, b), part in zip(spans, parts):
        out += d[last:a] + part
        last = b
    out += d[last:]
    assert len(out) == len(d)
    open(dst, 'wb').write(out)


main(sys.argv[1], sys.argv[2], int(sys.argv[3]))
