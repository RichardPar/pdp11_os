#!/usr/bin/env python3
"""fsck.py IMAGE - check the root filesystem in an RP06 image (read only)."""
import struct, sys

BLK = 512
img = open(sys.argv[1], 'rb')
bad = []

def rd(b):
    img.seek((256 + b) * BLK)
    return img.read(BLK).ljust(BLK, b'\0')
def longs(d):
    w = struct.unpack(f'<{len(d) // 2}H', d)
    return [w[i] << 16 | w[i + 1] for i in range(0, len(w), 2)]

magic, nblocks, ninodes, bmap, itab, data, _ = longs(rd(0)[:28])
if magic != 0x50444631:
    sys.exit('fsck: bad magic')
owner, inodes = {}, {}

def use(b, ino):
    if not data <= b < nblocks:
        bad.append(f'inode {ino}: block {b} out of range')
        return False
    if b in owner:
        bad.append(f'block {b} in inodes {owner[b]} and {ino}')
    owner[b] = ino
    return True
def tree(b, depth, ino, out):
    if b == 0:
        out.extend([0] * 128 ** depth)
    elif use(b, ino):
        if depth == 0:
            out.append(b)
        else:
            for x in longs(rd(b)):
                tree(x, depth - 1, ino, out)

for t in range(0, ninodes, 8):
    d = rd(itab + t // 8)
    for i in range(8):
        e = d[i * 64:i * 64 + 64]
        mode, nl = struct.unpack_from('<2H', e)
        if mode == 0 or t + i == 0:
            continue
        a, blks = longs(e[16:64]), []
        if mode & 0o170000 != 0o020000:
            for x in a[:9]:
                tree(x, 0, t + i, blks)
            tree(a[9], 1, t + i, blks)
            tree(a[10], 2, t + i, blks)
            if a[11]:               # not spelt out when empty: 2 million blocks
                tree(a[11], 3, t + i, blks)
        inodes[t + i] = (mode, nl, longs(e[8:12])[0], blks)

links, todo, seen = {}, [1], {1}
while todo:
    n = todo.pop()
    _, _, size, blks = inodes[n]
    d = b''.join(rd(b) if b else bytes(BLK) for b in blks[:(size + BLK - 1) // BLK])[:size]
    for o in range(0, size, 16):
        ino, name = struct.unpack_from('<H14s', d, o)
        if not ino:
            continue
        if ino not in inodes:
            bad.append(f'dir {n}: {name} -> free inode {ino}')
            continue
        links[ino] = links.get(ino, 0) + 1
        if ino not in seen and inodes[ino][0] & 0o170000 == 0o040000:
            seen.add(ino)
            todo.append(ino)
for n, (mode, nl, _, _) in inodes.items():
    if links.get(n, 0) != nl:
        bad.append(f'inode {n}: nlink {nl}, found {links.get(n, 0)}')
bits = b''.join(rd(b) for b in range(bmap, itab))
for b in range(data, nblocks):
    m = bits[b // 8] >> b % 8 & 1
    if m != (b in owner):
        bad.append(f'block {b}: bitmap {m}, used {b in owner}')
for e in bad[:40]:
    print(e)
print(f'fsck: {len(inodes)} inodes, {len(owner)} blocks, {len(bad)} problems')
sys.exit(bool(bad))
