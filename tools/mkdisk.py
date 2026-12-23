#!/usr/bin/env python3
"""mkdisk.py [--rl02|--rl01|--ra81] BOOT LOADER KERNEL FS IMAGE - assemble a disk image,
for an RP06 unless told otherwise.

Block 0: boot block.  1-14: second-stage loader.  15: kernel header (magic,
blocks, checksum).  16-255: kernel.  256-: root filesystem."""
import struct, sys

BLK = 512
RP06_BLOCKS = 815 * 19 * 22
RL02_BLOCKS = 20480
RL01_BLOCKS = 10240
RA81_BLOCKS = 891072
FSBASE = 256
KTEXT_MAX = 59392               # kernel I pages 0-6 and 2 KB of 7; the rest of 7 is a module's
LOAD_MAX = 14 * BLK
HDR, MAGIC = 15, 0x4b31         # must match boot/load.c
KDATA_MAX = 0x7400              # kernel D pages 0-3, less 3 KB for a module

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

def main(blocks, boot, loader, kern, fs, out):
    t, d, _ = load(boot, 0o407)
    b = t + d
    if len(b) != BLK:
        sys.exit(f'{boot}: boot block is {len(b)} bytes, must be {BLK}')
    t, d, _ = load(loader, 0o407)
    ld = t + d
    if len(ld) > LOAD_MAX:
        sys.exit(f'{loader}: {len(ld)} bytes exceeds {LOAD_MAX}')
    t, d, bss = load(kern, 0o411)
    if len(d) + bss > KDATA_MAX:
        sys.exit(f'{kern}: data+bss {len(d) + bss} exceeds {KDATA_MAX}')
    k = t + bytes(-len(t) % 64) + d      # low.s maps data at the next click
    if len(t) > KTEXT_MAX:
        sys.exit(f'{kern}: text {len(t)} exceeds {KTEXT_MAX}')
    k += bytes(-len(k) % BLK)
    n = len(k) // BLK
    ksum = sum(struct.unpack(f'<{len(k) // 2}H', k)) & 0xffff
    with open(out, 'wb') as f:
        f.write(b)
        f.write(ld)
        f.seek(HDR * BLK)
        f.write(struct.pack('<3H', MAGIC, n, ksum))
        f.seek((HDR + 1) * BLK)
        f.write(k)
        f.seek(FSBASE * BLK)
        with open(fs, 'rb') as s:
            f.write(s.read())
        f.truncate(blocks * BLK)
    print(f'{out}: kernel text {len(t)} data {len(d)} bss {bss}, loader {len(ld)}')

if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if a not in ('--rl02', '--rl01', '--ra81')]
    if len(args) != 5:
        sys.exit(__doc__)
    main(RA81_BLOCKS if '--ra81' in sys.argv else RL01_BLOCKS if '--rl01' in sys.argv else RL02_BLOCKS if '--rl02' in sys.argv else RP06_BLOCKS, *args)
