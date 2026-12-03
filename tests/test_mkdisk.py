#!/usr/bin/env python3
"""Host-only test of tools/mkdisk.py using synthetic a.out files."""
import os, struct, subprocess, sys, tempfile
TOOL = os.path.join(os.path.dirname(__file__), '..', 'tools', 'mkdisk.py')

def aout(magic, text, data=b'', bss=0):
    return struct.pack('<8H', magic, len(text), len(data), bss, 0, 0, 0, 0) + text + data

with tempfile.TemporaryDirectory() as d:
    def run(boot, kern):
        for n, c in (('b', boot), ('k', kern), ('f', b'F' * 512)):
            with open(f'{d}/{n}', 'wb') as f:
                f.write(c)
        return subprocess.run([sys.executable, TOOL] + [f'{d}/{x}' for x in 'bkfi'],
                              capture_output=True).returncode
    good = aout(0o407, b'B' * 512)
    assert run(good, aout(0o411, b'K' * 600, b'D' * 100, 50)) == 0
    assert os.path.getsize(f'{d}/i') == 815 * 19 * 22 * 512
    with open(f'{d}/i', 'rb') as f:
        img = f.read(257 * 512)
    assert img[:510] == b'B' * 510
    assert struct.unpack_from('<H', img, 510)[0] == 65536 - 370
    assert img[512:1252] == b'K' * 600 + bytes(40) + b'D' * 100
    assert img[256 * 512:] == b'F' * 512
    assert run(aout(0o407, b'B' * 500), aout(0o411, b'K')) != 0    # short boot block
    assert run(good, aout(0o407, b'K')) != 0                       # wrong magic
    assert run(good, aout(0o411, b'K', bss=40000)) != 0            # data too big
print('mkdisk: ok')
