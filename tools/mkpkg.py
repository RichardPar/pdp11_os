#!/usr/bin/env python3
"""Make packages for cmd/pkg.c, and a repository's index.

  mkpkg.py pkg NAME VERSION ROOTDIR OUTDIR [-d DEPENDS] [-m DESCRIPTION] [-i INSTALL] [-r REMOVE] [-z]
      ROOTDIR's tree, as it goes under /, becomes OUTDIR/NAME-VERSION.pkg
      (a ustar archive with +CONTROL first; -z gzips it).  -i and -r name
      shell scripts that become +INSTALL (run after the files go in) and
      +REMOVE (run before they are taken away)
  mkpkg.py index DIR
      DIR/Packages from the *.pkg in DIR: each one's +CONTROL, with Filename,
      Size and CRC (CRC-32C) added.  Serve DIR with httpd, or copy it to a
      DECnet node, or mount it.
"""
import argparse, glob, io, os, sys, tarfile

def crc32c(data):
    tab = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ 0x82F63B78 if c & 1 else c >> 1
        tab.append(c)
    c = 0xFFFFFFFF
    for b in data:
        c = tab[(c ^ b) & 255] ^ (c >> 8)
    return c ^ 0xFFFFFFFF

def make(a):
    ctl = 'Package: %s\nVersion: %s\n' % (a.name, a.version)
    if a.d:
        ctl += 'Depends: %s\n' % a.d
    ctl += 'Description: %s\n' % (a.m or a.name)
    out = os.path.join(a.outdir, '%s-%s.pkg' % (a.name, a.version))
    os.makedirs(a.outdir, exist_ok=True)
    with tarfile.open(out, 'w:gz' if a.z else 'w', format=tarfile.USTAR_FORMAT) as t:
        ti = tarfile.TarInfo('+CONTROL')
        ti.size, ti.mode, ti.mtime = len(ctl), 0o644, 0
        t.addfile(ti, io.BytesIO(ctl.encode()))
        for member, path in (('+INSTALL', a.i), ('+REMOVE', a.r)):
            if path:
                data = open(path, 'rb').read()
                ti = tarfile.TarInfo(member)
                ti.size, ti.mode, ti.mtime = len(data), 0o755, 0
                t.addfile(ti, io.BytesIO(data))
        for root, dirs, files in os.walk(a.root):
            dirs.sort()
            for n in sorted(dirs + files):
                p = os.path.join(root, n)
                ti = t.gettarinfo(p, os.path.relpath(p, a.root))
                ti.uid = ti.gid = 0
                ti.uname = ti.gname = ''
                if ti.isreg():
                    with open(p, 'rb') as f:
                        t.addfile(ti, f)
                elif ti.isdir():
                    t.addfile(ti)
    print(out)

def index(a):
    recs = []
    for p in sorted(glob.glob(os.path.join(a.dir, '*.pkg'))):
        with tarfile.open(p) as t:
            ctl = t.extractfile('+CONTROL').read().decode().rstrip('\n')
        data = open(p, 'rb').read()
        recs.append('%s\nFilename: %s\nSize: %d\nCRC: %08x\n' %
                    (ctl, os.path.basename(p), len(data), crc32c(data)))
    with open(os.path.join(a.dir, 'Packages'), 'w') as f:
        f.write('\n'.join(recs))
    print('%d packages' % len(recs))

ap = argparse.ArgumentParser()
sp = ap.add_subparsers(dest='cmd', required=True)
p = sp.add_parser('pkg')
p.add_argument('name'); p.add_argument('version'); p.add_argument('root'); p.add_argument('outdir')
p.add_argument('-d'); p.add_argument('-m'); p.add_argument('-i'); p.add_argument('-r'); p.add_argument('-z', action='store_true')
p.set_defaults(f=make)
p = sp.add_parser('index')
p.add_argument('dir')
p.set_defaults(f=index)
a = ap.parse_args()
a.f(a)
