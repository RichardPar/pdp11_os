#!/usr/bin/env python3
"""mkfs.py OUT MANIFEST INITIAL_PASSWORDS [IMAGE_PATH:MODE=HOST_FILE ...]

Builds the root filesystem.  OUT is truncated after the last used block."""
import hashlib, secrets, struct, sys, time

BLK = 512
NBLOCKS = 815 * 19 * 22 - 256
NINODES = 8192
BMAP = 1
ITAB = BMAP + (NBLOCKS + 4095) // 4096
DATA = ITAB + NINODES // 8
MAGIC = 0x50444631

def u32(v):                     # PDP-11 order: high word first
    return struct.pack('<HH', v >> 16, v & 0xffff)

def pwhash(salt, pw):           # must match lib/libc/pw.c
    p = pw.encode()[:23]
    h = hashlib.sha256(salt.encode() + p).digest()
    for _ in range(100):
        h = hashlib.sha256(h + p).digest()
    return h.hex()

class FS:
    def __init__(self):
        self.blocks, self.next, self.inodes, self.dirs = {}, DATA, {}, {}
        self.now = int(time.time())

    def put(self, data):
        b = self.next
        self.next += 1
        self.blocks[b] = data.ljust(BLK, b'\0')
        return b

    def store(self, data):
        blks = [self.put(data[i:i + BLK]) for i in range(0, len(data), BLK)]
        addr = blks[:9]
        if len(blks) > 9 + 128:
            sys.exit('mkfs: file too big')
        if len(blks) > 9:
            addr.append(self.put(b''.join(map(u32, blks[9:]))))
        return addr

    def add(self, path, mode, uid, gid, addr=(), size=0):
        ino = len(self.inodes) + 1
        self.inodes[ino] = [mode, 1, uid, gid, size, list(addr)]
        if path == '/':
            self.dirs['/'] = [('.', ino), ('..', ino)]
        else:
            parent, name = path.rsplit('/', 1)
            parent = parent or '/'
            if len(name) > 14 or parent not in self.dirs:
                sys.exit(f'mkfs: bad path {path}')
            self.dirs[parent].append((name, ino))
            if mode & 0o170000 == 0o040000:
                pino = self.dirs[parent][0][1]
                self.dirs[path] = [('.', ino), ('..', pino)]
                self.inodes[pino][1] += 1
        if mode & 0o170000 == 0o040000:
            self.inodes[ino][1] += 1
        return ino

    def file(self, path, mode, uid, gid, data):
        self.add(path, 0o100000 | mode, uid, gid, self.store(data), len(data))

    def write(self, out):
        for ents in self.dirs.values():
            data = b''.join(struct.pack('<H14s', i, n.encode()) for n, i in ents)
            ino = self.inodes[ents[0][1]]
            ino[4], ino[5] = len(data), self.store(data)
        img = bytearray(self.next * BLK)
        img[:28] = b''.join(map(u32, (MAGIC, NBLOCKS, NINODES, BMAP, ITAB, DATA, self.now)))
        for b in range(self.next):
            img[BMAP * BLK + b // 8] |= 1 << b % 8
        for b in range(NBLOCKS, (ITAB - BMAP) * 4096):
            img[BMAP * BLK + b // 8] |= 1 << b % 8
        for n, (mode, nl, uid, gid, size, addr) in self.inodes.items():
            d = struct.pack('<4H', mode, nl, uid, gid) + u32(size) + u32(self.now)
            d += b''.join(map(u32, (addr + [0] * 12)[:12]))
            img[ITAB * BLK + n * 64:ITAB * BLK + n * 64 + 64] = d
        for b, d in self.blocks.items():
            img[b * BLK:b * BLK + BLK] = d
        with open(out, 'wb') as f:
            f.write(img)

def lines(path):
    return [l.strip() for l in open(path) if l.strip() and l[0] != '#']

def main(out, manifest, pwfile, *extra):
    fs = FS()
    for l in lines(manifest):
        path, mode, uid, gid, kind = l.split()
        mode, uid, gid = int(mode, 8), int(uid), int(gid)
        if kind == 'd':
            fs.add(path, 0o040000 | mode, uid, gid)
        elif kind[0] == 'c':
            ma, mi = map(int, kind[2:].split(','))
            fs.add(path, 0o020000 | mode, uid, gid, [ma << 8 | mi])
        else:
            fs.file(path, mode, uid, gid, open(kind[2:], 'rb').read())
    sh = ''
    for l in lines(pwfile):
        user, pw = l.split(':', 1)
        salt = secrets.token_hex(4)
        sh += f'{user}:{salt}:{pwhash(salt, pw)}\n'
    fs.file('/etc/shadow', 0o600, 0, 0, sh.encode())
    for e in extra:
        dst, src = e.split('=')
        path, mode = dst.split(':')
        fs.file(path, int(mode, 8), 0, 0, open(src, 'rb').read())
    fs.write(out)
    print(f'{out}: {len(fs.inodes)} files, {fs.next - DATA} data blocks')

if __name__ == '__main__':
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
