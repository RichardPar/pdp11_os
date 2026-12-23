#!/usr/bin/env python3
"""mkfs.py [--rl02|--rl01|--ra81] OUT MANIFEST INITIAL_PASSWORDS [IMAGE_PATH:MODE[:UID]=HOST_FILE ...]

Builds the root filesystem.  OUT is truncated after the last used block."""
import hashlib, secrets, struct, sys, time

BLK = 512
BMAP = 1
RP06 = (815 * 19 * 22 - 256, 8192)      # blocks, inodes
RL02 = (20480 - 20 - 256, 2048)         # the last track is the bad-sector list
RL01 = (10240 - 20 - 256, 1024)
RA81 = (891072 - 256, 49152, True)      # an MSCP disk; the controller hides the geometry.  True: reserve
                                        # bitmap space so that resizefs can grow it to a bigger drive
RESERVE = 4096                          # bitmap blocks: 2^24 blocks, 8 GB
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
    def __init__(self, size=RP06):
        self.nblocks, self.ninodes, *r = size
        self.itab = BMAP + (RESERVE if r else (self.nblocks + 4095) // 4096)
        self.data = self.itab + self.ninodes // 8
        self.blocks, self.next, self.inodes, self.dirs = {}, self.data, {}, {}
        self.now = int(time.time())

    def put(self, data):
        b = self.next
        self.next += 1
        self.blocks[b] = data.ljust(BLK, b'\0')
        return b

    def store(self, data):
        blks = []
        for i in range(0, len(data), BLK):
            d = data[i:i + BLK]
            blks.append(self.put(d) if any(d) else 0)   # zeros become a hole
        addr = (blks[:9] + [0] * 9)[:9]
        ind = [self.put(b''.join(map(u32, blks[i:i + 128])))
               for i in range(9, len(blks), 128)]
        if len(ind) > 1 + 128 + 128 * 128:
            sys.exit('mkfs: file too big')
        addr.append(ind[0] if ind else 0)
        dbl = [self.put(b''.join(map(u32, ind[i:i + 128]))) for i in range(1, len(ind), 128)]
        addr.append(dbl[0] if dbl else 0)
        addr.append(self.put(b''.join(map(u32, dbl[1:]))) if dbl[1:] else 0)
        return addr

    def add(self, path, mode, uid, gid, addr=(), size=0, mtime=None):
        ino = len(self.inodes) + 1
        if ino >= self.ninodes:
            sys.exit('mkfs: too many files')
        self.inodes[ino] = [mode, 1, uid, gid, size, list(addr), mtime or self.now]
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

    def file(self, path, mode, uid, gid, data, mtime=None):
        return self.add(path, 0o100000 | mode, uid, gid, self.store(data), len(data), mtime)

    def link(self, path, ino):
        parent, name = path.rsplit('/', 1)
        self.dirs[parent or '/'].append((name, ino))
        self.inodes[ino][1] += 1

    def write(self, out):
        for ents in self.dirs.values():
            data = b''.join(struct.pack('<H14s', i, n.encode()) for n, i in ents)
            ino = self.inodes[ents[0][1]]
            ino[4], ino[5] = len(data), self.store(data)
        if self.next > self.nblocks:
            sys.exit('mkfs: disk full')
        img = bytearray(self.next * BLK)
        img[:28] = b''.join(map(u32, (MAGIC, self.nblocks, self.ninodes, BMAP, self.itab, self.data, self.now)))
        for b in range(self.next):
            img[BMAP * BLK + b // 8] |= 1 << b % 8
        end = (self.itab - BMAP) * 4096          # blocks that do not exist count as used
        for b in range(self.nblocks, min(end, (self.nblocks + 7) // 8 * 8)):
            img[BMAP * BLK + b // 8] |= 1 << b % 8
        img[BMAP * BLK + (self.nblocks + 7) // 8:self.itab * BLK] = b'\xff' * (self.itab * BLK - BMAP * BLK - (self.nblocks + 7) // 8)
        for n, (mode, nl, uid, gid, size, addr, mtime) in self.inodes.items():
            d = struct.pack('<4H', mode, nl, uid, gid) + u32(size) + u32(mtime)
            d += b''.join(map(u32, (addr + [0] * 12)[:12]))
            img[self.itab * BLK + n * 64:self.itab * BLK + n * 64 + 64] = d
        for b, d in self.blocks.items():
            img[b * BLK:b * BLK + BLK] = d
        with open(out, 'wb') as f:
            f.write(img)

def lines(path):
    return [l.strip() for l in open(path) if l.strip() and l[0] != '#']

def main(size, out, manifest, pwfile, *extra):
    fs = FS(size)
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
        path, mode, *owner = dst.split(':')     # path:mode[:uid]
        uid = int(owner[0]) if owner else 0
        if src:
            fs.file(path, int(mode, 8), uid, uid, open(src, 'rb').read())
        else:                       # "/dir:0755=" makes a directory
            fs.add(path, 0o040000 | int(mode, 8), 0, 0)
    fs.write(out)
    print(f'{out}: {len(fs.inodes)} files, {fs.next - fs.data} data blocks')

if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if a not in ('--rl02', '--rl01', '--ra81')]
    if len(args) < 3:
        sys.exit(__doc__)
    main(RA81 if '--ra81' in sys.argv else RL01 if '--rl01' in sys.argv else RL02 if '--rl02' in sys.argv else RP06, *args)
