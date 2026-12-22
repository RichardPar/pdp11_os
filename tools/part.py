#!/usr/bin/env python3
"""part.py IMAGE MB [--ext3 DIR | --ext2 DIR | --ext4 DIR]

Divide a disk image: partition 1, the first MB megabytes, keeps the boot
block, kernel and this system's filesystem; partition 2, the rest, is for
another, which the PDP-11 mounts read-only as devicep2 (mount /dev/rootp2 /mnt).
The table is the PC's (MBR), so Linux sees the partitions too (losetup -P).

The filesystem is cut down to fit partition 1, which it must already do: no
block it uses may lie beyond.  It must be clean (tools/fsck.py).  With --ext3
or --ext2, partition 2 gets a new filesystem of that kind holding a copy of
DIR (mke2fs -d); --ext4 makes one the PDP-11 should refuse.  Nothing is
changed if anything is wrong."""
import os, struct, subprocess, sys

BLK, FSBASE, MAGIC = 512, 256, 0x50444631

def longs(d, n):                # PDP-11 order: high word first
    w = struct.unpack(f'<{2 * n}H', d[:4 * n])
    return [w[i] << 16 | w[i + 1] for i in range(0, 2 * n, 2)]

def u32(v):
    return struct.pack('<HH', v >> 16, v & 0xffff)

def entry(t, start, n):
    return struct.pack('<B3sB3sII', 0, b'\xff' * 3, t, b'\xff' * 3, start, n)

def divide(path, mb, ext=None, src=None):
    end = mb * 2048
    with open(path, 'r+b') as f:
        total = os.fstat(f.fileno()).st_size // BLK
        if end < FSBASE + 64 or end + 2048 > total:
            sys.exit(f'part: {path} has {total // 2048} MB; partition 1 must have room for the system and leave 1 MB')
        f.seek(0)
        b0 = bytearray(f.read(BLK))
        if b0[510:] != b'\x55\xaa' and any(b0[446:510]):
            sys.exit('part: the boot block uses the bytes the table goes in')
        f.seek(FSBASE * BLK)
        sb = bytearray(f.read(BLK))
        magic, nblocks, ninodes, bmap, itab, data, _, state = longs(sb, 8)
        if magic != MAGIC:
            sys.exit(f'part: {path}: no filesystem at block {FSBASE}')
        if state:
            sys.exit(f'part: {path}: the filesystem is not clean; fsck it first')
        n = end - FSBASE
        if n < nblocks:             # cut down: what goes must be unused
            f.seek((FSBASE + bmap) * BLK)
            bm = bytearray(f.read((itab - bmap) * BLK))
            used = [b for b in range(n, nblocks) if bm[b >> 3] >> (b & 7) & 1]
            if used:
                sys.exit(f'part: {path}: blocks from {used[0]} on are in use; partition 1 must be bigger')
            for b in range(n, (itab - bmap) * 4096):   # blocks that do not exist count as used
                bm[b >> 3] |= 1 << (b & 7)
            f.seek((FSBASE + bmap) * BLK)
            f.write(bm)
            sb[4:8] = u32(n)
            f.seek(FSBASE * BLK)
            f.write(sb)
        b0[446:510] = entry(0x7f, 1, end - 1) + entry(0x83, end, total - end) + bytes(32)
        b0[510:] = b'\x55\xaa'
        f.seek(0)
        f.write(b0)
    if ext:
        kb = (total - end) // 2
        cmd = ['mke2fs', '-q', '-F', '-t', ext, '-b', '1024', '-N', '8192',
               '-E', f'offset={end * BLK}', '-L', 'pdp11', '-d', src, path, str(kb)]
        if ext == 'ext4':
            cmd[-4:-4] = ['-O', '^metadata_csum']
        r = subprocess.run(cmd, capture_output=True, text=True,
                           env={**os.environ, 'PATH': os.environ.get('PATH', '') + ':/usr/sbin:/sbin'})
        if r.returncode:
            sys.exit(f'part: mke2fs: {r.stderr.strip()}')
    print(f'{path}: partition 1 {mb} MB (pdp11_os), partition 2 {(total - end) // 2048} MB'
          + (f' ({ext}, from {src})' if ext else ''))

if __name__ == '__main__':
    a = sys.argv[1:]
    ext = src = None
    for k in ('--ext2', '--ext3', '--ext4'):
        if k in a:
            i = a.index(k)
            ext, src = k[2:], a[i + 1]
            del a[i:i + 2]
    if len(a) != 2 or not a[1].isdigit():
        sys.exit(__doc__)
    divide(a[0], int(a[1]), ext, src)
