#!/usr/bin/env python3
"""mkmod.py KERNEL MODULE_AOUT OUT - wrap a linked module for modload.

Header, 8 words: magic, kernel checksum (2), text, data, bss, address of
struct module, 0.  The checksum is the one in sys/kern/mod.c."""
import struct, sys

def aout(path):
    d = open(path, 'rb').read()
    h = struct.unpack_from('<8H', d)
    if h[0] != 0o411:
        sys.exit(f'{path}: magic {h[0]:o}, expected 411')
    return h, d[16:16 + h[1]], d[16 + h[1]:16 + h[1] + h[2]]

def main(kern, mod, out):
    h, t, d = aout(kern)
    a, b = h[1], h[2] + h[3]            # _etext, _end
    for (w,) in struct.iter_unpack('<H', t + bytes(len(t) % 2)):
        a = (a + w) & 0xffff
        b = (b + a) & 0xffff
    h, t, d = aout(mod)
    if len(t) > 8192 or len(d) + h[3] > 32768 - 0x7400:
        sys.exit(f'{mod}: too big: text {len(t)} data {len(d) + h[3]}')
    with open(out, 'wb') as f:
        f.write(struct.pack('<8H', 0x4b4d, a, b, len(t), len(d), h[3], h[5], 0) + t + d)
    print(f'{out}: text {len(t)} data {len(d) + h[3]}')

if __name__ == '__main__':
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
