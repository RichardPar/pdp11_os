#!/usr/bin/env python3
"""mkdisk.py BOOT KERNEL FS IMAGE - assemble an RP06 image.

Block 0: boot block.  Blocks 1-255: kernel.  Blocks 256-: root filesystem."""
import struct, sys

BLK = 512
RP06_BLOCKS = 815 * 19 * 22
FSBASE = 256
KERN_MAX = 0o157000 - 512       # stay below the relocated boot block + stack
KDATA_MAX = 32768               # kernel D pages 0-3
WC_OFF = 0o776

def load(path, magic):
    d = open(path, 'rb').read()
    if len(d) < 16:
        sys.exit(f'{path}: not an a.out')
    m, text, data, bss = struct.unpack_from('<4H', d)
    if m != magic:
        sys.exit(f'{path}: magic {m:o}, expected {magic:o}')
    if len(d) < 16 + text + data:
        sys.exit(f'{path}: truncated')
    return d[16:16 + text], d[16 + text:16 + text + data], bss

def main(boot, kern, fs, out):
    t, d, _ = load(boot, 0o407)
    b = t + d
    if len(b) != BLK:
        sys.exit(f'{boot}: boot block is {len(b)} bytes, must be {BLK}')
    t, d, bss = load(kern, 0o411)
    if len(d) + bss > KDATA_MAX:
        sys.exit(f'{kern}: data+bss {len(d) + bss} exceeds {KDATA_MAX}')
    k = t + bytes(-len(t) % 64) + d      # low.s maps data at the next click
    if len(k) > KERN_MAX:
        sys.exit(f'{kern}: {len(k)} bytes exceeds {KERN_MAX}')
    b = b[:WC_OFF] + struct.pack('<H', -((len(k) + 1) // 2) & 0xffff)
    with open(out, 'wb') as f:
        f.write(b)
        f.write(k)
        f.seek(FSBASE * BLK)
        with open(fs, 'rb') as s:
            f.write(s.read())
        f.truncate(RP06_BLOCKS * BLK)
    print(f'{out}: kernel text {len(t)} data {len(d)} bss {bss}')

if __name__ == '__main__':
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
