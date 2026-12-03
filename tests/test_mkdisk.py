#!/usr/bin/env python3
"""Host-only test of tools/mkdisk.py using synthetic a.out files."""
import os, struct, subprocess, sys, tempfile
TOOL = os.path.join(os.path.dirname(__file__), '..', 'tools', 'mkdisk.py')

def aout(magic, text, data=b'', bss=0):
    return struct.pack('<8H', magic, len(text), len(data), bss, 0, 0, 0, 0) + text + data

with tempfile.TemporaryDirectory() as d:
    def run(boot, kern, ld=aout(0o407, b'L' * 700)):
        for n, c in (('b', boot), ('l', ld), ('k', kern), ('f', b'F' * 512)):
            with open(f'{d}/{n}', 'wb') as f:
                f.write(c)
        return subprocess.run([sys.executable, TOOL] + [f'{d}/{x}' for x in 'blkfi'],
                              capture_output=True).returncode
    good = aout(0o407, b'B' * 512)
    assert run(good, aout(0o411, b'K' * 600, b'D' * 100, 50)) == 0
    assert os.path.getsize(f'{d}/i') == 815 * 19 * 22 * 512
    with open(f'{d}/i', 'rb') as f:
        img = f.read(257 * 512)
    assert img[:512] == b'B' * 512
    assert img[512:1212] == b'L' * 700
    k = b'K' * 600 + bytes(40) + b'D' * 100
    ksum = sum(struct.unpack('<370H', k)) & 0xffff
    assert struct.unpack_from('<3H', img, 15 * 512) == (0x4b31, 2, ksum)
    assert img[16 * 512:18 * 512] == k.ljust(1024, b'\0')
    assert img[256 * 512:] == b'F' * 512
    assert run(aout(0o407, b'B' * 500), aout(0o411, b'K')) != 0    # short boot block
    assert run(good, aout(0o407, b'K')) != 0                       # wrong magic
    assert run(good, aout(0o411, b'K', bss=40000)) != 0            # data too big
    assert run(good, aout(0o411, b'K'), aout(0o407, b'L' * 7170)) != 0    # loader too big
    # the last 8 KB of text and 3 KB of data space belong to a module
    assert run(good, aout(0o411, b'K' * 57344, b'D' * 29696)) == 0
    assert run(good, aout(0o411, b'K' * 57346)) != 0               # text too big
    assert run(good, aout(0o411, b'K', b'D' * 29696, 2)) != 0      # data too big
print('mkdisk: ok')
