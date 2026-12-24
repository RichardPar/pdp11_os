#!/usr/bin/env python3
"""upgrade.py [--force] RUN_IMAGE NEW_IMAGE

Install the kernel and programs of NEW_IMAGE in RUN_IMAGE, keeping accounts,
settings and files.  The filesystem is rebuilt and checked before anything
is replaced, and the old image is kept beside it under a dated name.

From the new build:  boot block, kernel, /dev, and every file it supplies.
Kept from the old:   the files in KEEP, and everything the build does not supply.
A disk divided by tools/part.py keeps its table and every partition after the
first as they are; the filesystem stays the size of partition 1."""
import glob, os, struct, subprocess, sys, time
import mkfs

BLK, FSBASE = 512, 256
KEEP = {'/etc/passwd', '/etc/shadow', '/etc/motd', '/etc/issue', '/etc/rc', '/etc/crontab', '/etc/net',
        '/etc/decnet', '/etc/dnnodes', '/etc/ftpusers', '/etc/pkg/sources.list'}
DROP = {'/etc/utmp'}
# Settings files as an earlier build shipped them: if unedited, take the new.
STOCK = {'/etc/net': b'# This machine: address, netmask, gateway.  These suit simh\'s NAT network.\n'
                     b'10.0.2.15\n255.255.255.0\n10.0.2.2\n'}
DIR, CHR = 0o040000, 0o020000

class Image:
    """Read-only view: self.files maps path -> (ino, mode, uid, gid, mtime, data/rdev)."""
    def __init__(self, path):
        self.f = open(path, 'rb')
        sb = self.longs(self.rd(0))
        self.itab, self.size = sb[4], (sb[1], sb[2])
        self.files = {}
        self.walk('/', 1)
    def rd(self, b):
        self.f.seek((FSBASE + b) * BLK)
        return self.f.read(BLK).ljust(BLK, b'\0')
    def longs(self, d):
        w = struct.unpack(f'<{len(d) // 2}H', d)
        return [w[i] << 16 | w[i + 1] for i in range(0, len(w), 2)]
    def blocks(self, b, depth):
        if depth == 0:
            return [self.rd(b) if b else bytes(BLK)]
        if b == 0:
            return [bytes(BLK)] * 128 ** depth
        return [x for p in self.longs(self.rd(b)) for x in self.blocks(p, depth - 1)]
    def walk(self, path, ino):
        e = self.rd(self.itab + ino // 8)[ino % 8 * 64:][:64]
        mode, _, uid, gid = struct.unpack_from('<4H', e)
        size, mtime, *a = self.longs(e[8:])
        kind = mode & 0o170000
        if kind == CHR:
            data = a[0]
        else:
            n = (size + BLK - 1) // BLK
            b = [x for p in a[:9] for x in self.blocks(p, 0)]
            if n > 9:
                b += self.blocks(a[9], 1)
            if n > 9 + 128:
                b += self.blocks(a[10], 2)
            if n > 9 + 128 + 128 * 128:
                b += self.blocks(a[11], 3)
            data = b''.join(b[:n])[:size]
        self.files[path] = (ino, mode, uid, gid, mtime, data)
        if kind == DIR:
            for o in range(0, size, 16):
                i, name = struct.unpack_from('<H14s', data, o)
                name = name.rstrip(b'\0').decode('latin1')
                if i and name not in ('.', '..'):
                    self.walk(path.rstrip('/') + '/' + name, i)

def merge(old, new):
    """The upgraded tree, as path -> entry."""
    out = dict(old)
    for p in [p for p in old if p.startswith('/dev/') or p in DROP]:
        del out[p]
    for p, e in new.items():
        if p in old and p in KEEP and old[p][5] != STOCK.get(p):
            continue
        if p in old and (old[p][1] ^ e[1]) & 0o170000:
            sys.exit(f'upgrade: {p} is a different kind of file in the new build; move it first')
        if p in old and e[1] & 0o170000 == DIR:
            continue
        out[p] = (None,) + e[1:]        # no hard links from the old tree
    if '/etc/ttys' in old:              # keep edits, add lines for new hardware
        o, n = (t['/etc/ttys'][5].decode('latin1').splitlines() for t in (old, new))
        o = [l for l in o if not l.lstrip('#').startswith('ttyp')]    # telnetd starts their logins now
        o += [l for l in n if l and l not in o and '#' + l not in o]
        e = old['/etc/ttys']
        out['/etc/ttys'] = e[:5] + (('\n'.join(o) + '\n').encode('latin1'),)
    return out

def build(tree, path, size):
    fs, inos = mkfs.FS(size), {}
    for p in sorted(tree, key=lambda p: [x for x in p.split('/') if x]):
        ino, mode, uid, gid, mtime, data = tree[p]
        if ino in inos:
            fs.link(p, inos[ino])
            continue
        if mode & 0o170000 == DIR:
            fs.add(p, mode, uid, gid, mtime=mtime)
        elif mode & 0o170000 == CHR:
            fs.add(p, mode, uid, gid, [data], mtime=mtime)
        else:
            n = fs.file(p, mode & 0o7777, uid, gid, data, mtime)
            if ino:
                inos[ino] = n
    fs.write(path)

def fsck(path):
    r = subprocess.run([sys.executable, os.path.join(os.path.dirname(__file__), 'fsck.py'), path],
                       capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr

def attaches(ini, base, st):
    """Whether an attach line of simh's ini names the file st is of.  A
    relative name is taken from base, where the ini was found."""
    try:
        lines = open(ini, errors='replace').read().splitlines()
    except OSError:
        return False
    for l in lines:
        w = l.split(';')[0].split()
        if len(w) >= 3 and w[0].lower().startswith('at'):
            try:
                s = os.stat(os.path.join(base, w[-1]))
            except OSError:
                continue
            if (s.st_dev, s.st_ino) == (st.st_dev, st.st_ino):
                return True
    return False

def inuse(path):
    """(pid, sure) of a process with path open, or (None, True).  A simh with
    file capabilities (for a TAP) cannot be looked inside, even by its owner:
    then its .ini files are searched for the image's name, and if they cannot
    be found either, it might be using it (sure False)."""
    st = os.stat(path)
    maybe = None
    for d in glob.glob('/proc/[0-9]*'):
        pid = d.split('/')[2]
        try:
            fds = os.listdir(d + '/fd')
        except OSError:
            fds = None
        for fd in fds or ():
            try:
                s = os.stat(f'{d}/fd/{fd}')
            except OSError:
                continue
            if (s.st_dev, s.st_ino) == (st.st_dev, st.st_ino):
                return pid, True
        if fds is not None:
            continue
        try:
            av = open(d + '/cmdline', 'rb').read().decode(errors='replace').split('\0')
        except OSError:
            continue
        if not av[0] or not os.path.basename(av[0]).startswith('pdp11'):
            continue
        inis = [a for a in av[1:] if a]
        found = False
        for a in inis:
            for base in ('', os.path.dirname(os.path.abspath(path)),
                         os.path.dirname(os.path.dirname(os.path.abspath(path)))):
                f = os.path.join(base, a)
                if os.path.isfile(f):
                    found = True
                    if attaches(f, base, st):
                        return pid, True
                    break
        if not found:
            maybe = maybe or pid
    return maybe, maybe is None

def p1end(path):
    """The end of partition 1 if the disk has a table (tools/part.py), else None."""
    with open(path, 'rb') as f:
        b = f.read(BLK)
    if b[510:] != b'\x55\xaa' or b[446 + 4] != 0x7f:
        return None
    start, n = struct.unpack('<II', b[446 + 8:446 + 16])
    return start + n

def main(run, newimg, force=False):
    pid, sure = inuse(run)
    if pid and sure:
        sys.exit(f'upgrade: {run} is in use by process {pid}; halt the system and quit simh first')
    if pid and not force:
        sys.exit(f'upgrade: {run} may be in use by simulator process {pid}, which cannot be looked '
                 f'inside; quit it, or give --force if it is not using {run}')
    rc, out = fsck(run)
    if rc:
        sys.exit(f'{out}upgrade: {run} is damaged; nothing changed')
    old, new = Image(run), Image(newimg)
    end = p1end(run)
    if os.path.getsize(run) != os.path.getsize(newimg) or old.size[1] != new.size[1] or \
       (old.size != new.size and not (end and old.size[0] + FSBASE <= end)):
        sys.exit(f'upgrade: {run} and {newimg} are for different disks; nothing changed')
    if end:
        new.size = old.size             # partition 1's, not the whole disk's
    size, old, new = new.size, old.files, new.files
    tree = merge(old, new)
    tmp = run + '.tmp'
    build(tree, tmp + '.fs', size)
    with open(newimg, 'rb') as n, open(tmp + '.fs', 'rb') as f, open(tmp, 'wb') as o:
        o.write(n.read(FSBASE * BLK))
        while d := f.read(1 << 16):
            if any(d):
                o.write(d)
            else:
                o.seek(len(d), 1)
        o.truncate(os.path.getsize(newimg))
        if end:                         # the table, and what follows partition 1
            with open(run, 'rb') as r:
                b0 = r.read(BLK)
                o.seek(446)
                o.write(b0[446:])
                r.seek(end * BLK)
                o.seek(end * BLK)
                while d := r.read(1 << 20):
                    if any(d):
                        o.write(d)
                    else:
                        o.seek(len(d), 1)
    os.remove(tmp + '.fs')
    rc, out = fsck(tmp)
    # read the result back and compare every file with what was intended
    got = Image(tmp).files
    same = got.keys() == tree.keys() and all(
        got[p][1:5] == e[1:5] and (e[1] & 0o170000 == DIR or got[p][5] == e[5])
        for p, e in tree.items())
    if rc or not same:
        sys.exit(f'{out}upgrade: the new image failed its check; {run} is unchanged (see {tmp})')
    base, ext = os.path.splitext(run)
    bak = f'{base}-{time.strftime("%Y%m%d-%H%M%S")}{ext}'
    if os.path.exists(bak):
        sys.exit(f'upgrade: {bak} exists; try again')
    os.link(run, bak)
    os.replace(tmp, run)
    kept = [p for p in tree if p in old and p not in new]
    print(f'{run} upgraded: {len(new)} files from the new build, {len(kept)} of your own kept')
    print(f'kept settings: {" ".join(sorted(p for p in KEEP & old.keys() if old[p][5] != STOCK.get(p)))}')
    print(f'previous image: {bak}')

if __name__ == '__main__':
    args = [a for a in sys.argv[1:] if a != '--force']
    if len(args) != 2:
        sys.exit(__doc__)
    main(*args, force='--force' in sys.argv[1:])
