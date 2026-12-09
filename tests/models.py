#!/usr/bin/env python3
"""Boot build/disk.img under each CPU model simh has that the kernel runs on, and
check that the boot banner names it: cpu 11/xx."""
import os, re, select, shutil, subprocess, sys, tempfile, time

simh = os.path.abspath(sys.argv[1])
tmp = tempfile.mkdtemp(prefix='pdp11os-models-')
shutil.copy('build/disk.img', f'{tmp}/disk.img')
ini = open('sim/boot.ini').read().replace('run/disk.img', f'{tmp}/disk.img').replace('attach dz 127.0.0.1:2311\n', '')
bad = 0
# a Q-bus KDJ11-B (the 11/83 and the 11/73B) cannot be told apart, so the banner names the board
for model in ('11/70', '11/44', '11/84', '11/94', '11/53', '11/73', '11/73B', '11/83', '11/93'):
    want = 'KDJ11-B' if model in ('11/73B', '11/83') else model
    open(f'{tmp}/boot.ini', 'w').write(ini.replace('set cpu 11/70', f'set cpu {model}'))
    p = subprocess.Popen([simh, f'{tmp}/boot.ini'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out, end = b'', time.time() + 30
    while time.time() < end and b'login:' not in out:
        if select.select([p.stdout], [], [], 1)[0]:
            out += os.read(p.stdout.fileno(), 4096)
    p.kill()
    p.wait()
    m = re.search(rb'cpu (11/\w+|KDJ11-B)', out)
    ok = m is not None and m.group(1).decode() == want and b'login:' in out
    bad += not ok
    print(('ok   ' if ok else 'FAIL ') + f'{model}: banner says {m.group(1).decode() if m else None}, login {"yes" if b"login:" in out else "no"}')
sys.exit(1 if bad else 0)
