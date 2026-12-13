#!/usr/bin/env python3
"""mkart.py OUTDIR [PNGDIR]

Draws the pictures the BBS shows to terminals that know ANSI, as .ans files in
CP437, 78 columns wide so that no terminal wraps, each on a cleared screen.
The results are kept in ../data; run this only to change them.  With PNGDIR (and Pillow) it also writes
what they look like.

A picture is of points, two to a character, one above the other.  Each is of a
material and has a brightness from 0 to 1.  Where both points of a character
are of one material, it is a step of that material's ramp, made with the
shading characters; at an edge it is a half block in two plain colours.  A
background can only be one of the first 8 colours."""
import math, sys

K, R, G, Y, B, M, C, W = range(8)               # Y: brown
DG, LR, LG, LY, LB, LM, LC, LW = range(8, 16)
RGB = [(0, 0, 0), (170, 0, 0), (0, 170, 0), (170, 85, 0), (0, 0, 170), (170, 0, 170), (0, 170, 170), (170, 170, 170),
       (85, 85, 85), (255, 85, 85), (85, 255, 85), (255, 255, 85), (85, 85, 255), (255, 85, 255), (85, 255, 255), (255, 255, 255)]
S1, S2, S3, FULL, UP, DOWN = 0xb0, 0xb1, 0xb2, 0xdb, 0xdf, 0xdc

def ramp(*cols):
    """Colours from dark to bright, with three shades between each two."""
    r = []
    for a, b in zip(cols, cols[1:]):
        r.append((FULL, a, K))
        if a < 8:
            r += [(S1, b, a), (S2, b, a), (S3, b, a)]
        elif b < 8:
            r += [(S3, a, b), (S2, a, b), (S1, a, b)]
    return r + [(FULL, cols[-1], K)]

RAMPS = {'sky': ramp(K, B), 'dusk': ramp(K, M), 'red': ramp(K, R, LR), 'grey': ramp(K, DG, W, LW), 'gold': ramp(R, Y, LY),
         'ice': ramp(B, C, LC), 'grass': ramp(K, G, LG), 'moon': ramp(Y, LY), 'plum': ramp(K, M, LM), 'blue': ramp(K, B, LB),
         'teal': ramp(K, C, LC), 'flame': ramp(R, LR), 'fire': ramp(R, Y, LY), 'paper': ramp(W, LW)}
for c in range(16):
    RAMPS[c] = [(FULL, c, K)]                   # a plain colour

FONT = {
    'A': '01110 10001 10001 11111 10001 10001 10001', 'B': '11110 10001 10001 11110 10001 10001 11110',
    'C': '01111 10000 10000 10000 10000 10000 01111', 'D': '11110 10001 10001 10001 10001 10001 11110',
    'E': '11111 10000 10000 11110 10000 10000 11111', 'F': '11111 10000 10000 11110 10000 10000 10000',
    'G': '01111 10000 10000 10011 10001 10001 01111', 'I': '111 010 010 010 010 010 111',
    'L': '10000 10000 10000 10000 10000 10000 11111', 'M': '10001 11011 10101 10101 10001 10001 10001',
    'N': '10001 11001 10101 10011 10001 10001 10001', 'O': '01110 10001 10001 10001 10001 10001 01110',
    'P': '11110 10001 10001 11110 10000 10000 10000', 'S': '01111 10000 10000 01110 00001 00001 11110',
    'H': '10001 10001 10001 11111 10001 10001 10001', 'T': '11111 00100 00100 00100 00100 00100 00100',
    '2': '01110 10001 00001 00110 01000 10000 11111', 'U': '10001 10001 10001 10001 10001 10001 01110', 'Y': '10001 10001 01010 00100 00100 00100 00100',
    '1': '010 110 010 010 010 010 111', '-': '000 000 000 111 000 000 000', ' ': '00 00 00 00 00 00 00', '!': '1 1 1 1 1 0 1'}

class Pic:
    def __init__(self, w, h, f):
        self.w, self.h = w, h
        self.p = [[f(x, y) for x in range(w)] for y in range(h)]
    def dot(self, x, y, c, v=0):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.p[y][x] = (c, v)
    def box(self, x, y, w, h, c, v=0):
        """v: a brightness, or a function of the point."""
        for j in range(y, y + h):
            for i in range(x, x + w):
                self.dot(i, j, c, v(i, j) if callable(v) else v)
    def disc(self, cx, cy, r, c, v=0, inner=-1):
        for y in range(self.h):
            for x in range(self.w):
                if inner < math.hypot(x - cx, y - cy) <= r:
                    self.dot(x, y, c, v(x, y) if callable(v) else v)
    def letters(self, x, y, s, scale=1):
        """The points of some text."""
        for ch in s:
            g = FONT[ch].split()
            for j, row in enumerate(g):
                for i, b in enumerate(row):
                    if b == '1':
                        for k in range(scale * scale):
                            yield x + i * scale + k % scale, y + j * scale + k // scale
            x += (len(g[0]) + 1) * scale
    def logo(self, x, y, s, c, shade):
        """Letters two points thick, lit from above and the left, with a shadow."""
        on = set(self.letters(x, y, s, 2))
        for i, j in on:
            for k in (1, 2):
                if (i + k, j + 1) not in on:
                    self.dot(i + k, j + 1, K)
        for i, j in on:
            v = 1 - ((j - y) // 2) / 7.5
            v = v + (0.1 if (i - 1, j) not in on else -0.1 if (i + 1, j) not in on else 0)
            self.dot(i, j, c, v)
            if j - y < 2 and shade:
                self.dot(i, j, LW)
    def cells(self):
        def step(m, v):
            r = RAMPS[m]
            return r[max(0, min(len(r) - 1, int(v * (len(r) - 1) + 0.5)))]
        def plain(m, v, dark=False):
            ch, f, b = step(m, v)
            c = f if ch in (FULL, S2, S3) else b
            return c & 7 if dark and c != DG else K if dark and c == DG else c
        for y in range(0, self.h, 2):
            row = []
            for x in range(self.w):
                (m, v), (n, u) = self.p[y][x], self.p[y + 1][x]
                if m == n:
                    ch, f, b = step(m, (v + u) / 2)
                    row.append((0x20, None, f) if ch == FULL and f < 8 else (ch, f, b))
                    continue
                t, b = plain(m, v), plain(n, u)
                if t == b:
                    row.append((0x20, None, t) if t < 8 else (FULL, t, K))
                elif b < 8:
                    row.append((UP, t, b))
                elif t < 8:
                    row.append((DOWN, b, t))
                else:
                    row.append((UP, t, plain(n, u, True)))
            yield row
    def ans(self):
        out = bytearray(b"\x1b[2J\x1b[H")      # a clean screen, as TheDraw's begin
        for row in self.cells():
            while row and row[-1] == (0x20, None, K):
                row.pop()
            fg, bg = W, K
            for ch, f, b in row:
                sgr = []
                if f is not None and f != fg:
                    if (f > 7) != (fg > 7):
                        sgr, bg = [0] if f < 8 else [0, 1], K
                        fg = W if f < 8 else LW
                    if f != fg:
                        sgr.append(30 + (f & 7))
                    fg = f
                if b != bg:
                    sgr.append(40 + b)
                    bg = b
                if sgr:
                    out += b'\x1b[' + ';'.join(map(str, sgr)).encode() + b'm'
                out.append(ch)
            out += b'\x1b[0m\r\n'
        return bytes(out)
    def png(self, path):
        from PIL import Image
        im = Image.new('RGB', (self.w * 8, self.h * 8))
        on = {S1: lambda i, j: (i + 2 * (j % 2)) % 4 == 0, S2: lambda i, j: (i + j) % 2, S3: lambda i, j: (i + 2 * (j % 2)) % 4,
              FULL: lambda i, j: 1, 0x20: lambda i, j: 0, UP: lambda i, j: j < 8, DOWN: lambda i, j: j > 7}
        for y, row in enumerate(self.cells()):
            for x, (ch, f, b) in enumerate(row):
                for j in range(16):
                    for i in range(8):
                        im.putpixel((x * 8 + i, y * 16 + j), RGB[f if on[ch](i, j) else b])
        im.save(path)

def stars(p, n, top, seed):
    for i in range(n):
        seed = (seed * 1103515245 + 12345) & 0x7fffffff
        x, y = (seed >> 8) % p.w, (seed >> 18) % top
        if p.p[y][x][0] in ('sky', 'dusk') and p.p[y][x][1] < 0.2:
            p.dot(x, y, (LW, W, DG, LC)[i % 4])

def welcome():
    """A rotary dial telephone, and the name."""
    cx, cy = 13.5, 16.5                                          # of the dial
    def glow(x, y):                                              # light behind it all
        return 'sky', max(0, 0.95 - math.hypot((x - 14) / 1.5, y - 13) / 19, 0.62 - abs(y - 15.5) / 11 - max(0, x - 60) / 40)
    p = Pic(78, 32, glow)
    stars(p, 16, 32, 5)
    for y in range(9, 28):                                       # the body, which widens downwards
        w = 6.5 + 6.5 * min(1, (y - 9) / 14) ** 0.8
        for x in range(28):
            d = (x - cx) / w
            if abs(d) <= 1:
                p.dot(x, y, 'red', 0.62 - 0.42 * d - 0.012 * (y - 9) + (0.3 if y < 11 else 0))
    p.box(1, 28, 26, 2, K)
    for x in (2, 21):                                            # feet
        p.box(x, 28, 4, 1, DG)
    for x in (8, 17):                                            # the hooks
        p.box(x, 6, 3, 3, 'grey', lambda i, j: 0.85 - 0.2 * (i - x))
    def tube(top, h, dim=0):                                     # round, lit from above
        return lambda i, j: 0.98 - dim - 0.8 * abs((j - top) / h - 0.2) - 0.008 * i
    p.box(4, 0, 20, 1, 'red', 0.75)                              # the handset
    p.box(2, 1, 24, 4, 'red', tube(1, 4))
    for x in (0, 20):
        p.box(x + 1, 2, 6, 7, 'red', lambda i, j: 0.95 - 0.07 * (j - 2) - 0.09 * (i - x))
        p.box(x, 4, 8, 4, 'red', lambda i, j: 0.9 - 0.07 * (j - 2) - 0.08 * (i - x))
        p.box(x + 1, 8, 6, 1, DG)
    p.disc(cx, cy, 9.0, K)                                       # the dial
    p.disc(cx, cy, 8.3, 'grey', lambda x, y: 0.76 - 0.022 * (x - cx) - 0.022 * (y - cy))
    p.disc(cx, cy, 3.7, K)
    p.disc(cx, cy, 3.0, 'gold', lambda x, y: 0.9 - 0.07 * (x - cx) - 0.07 * (y - cy))
    for x, y in ((17, 12), (14, 10), (11, 10), (8, 12), (6, 16), (19, 16), (8, 20), (11, 22), (14, 22), (17, 20)):
        p.box(x, y, 2, 2, K)                                     # finger holes
    p.box(20, 20, 3, 1, LW)                                      # the stop
    p.logo(31, 0, 'TELE', 'fire', True)
    p.logo(31, 16, 'HOG', 'ice', True)
    p.logo(67, 16, '2', 'ice', True)
    return p

def strip(title, icon, text, mat):
    """A heading: a bar that fades away to the right."""
    n = 18 + sum(len(FONT[c].split()[0]) + 1 for c in title)
    p = Pic(78, 8, lambda x, y: (mat, 0.5 if x < n else max(0, 0.5 - (x - n + (y // 2) * 3) / 44)))
    icon(p)
    on = set(p.letters(17, 0, title))
    for x, y in on:
        if (x + 1, y + 1) not in on:
            p.dot(x + 1, y + 1, K)
    for x, y in on:
        p.dot(x, y, LW if y < 2 else text)
    return p

def machine(p):
    p.box(2, 0, 12, 8, 'grey', lambda x, y: 0.95 - 0.035 * (x - 2) - 0.03 * y)
    p.box(3, 2, 10, 2, K)
    for i, c in enumerate((LR, LY, LR, LG, LY)):
        p.dot(4 + 2 * i, 2, c)
    p.box(3, 5, 10, 1, M)

def bubbles(p):
    p.box(1, 0, 10, 4, 'grey', lambda x, y: 1.05 - 0.03 * x)
    p.dot(3, 4, W)
    p.box(5, 2, 9, 4, 'fire', lambda x, y: 1.1 - 0.05 * (x - 5))
    p.box(11, 6, 1, 1, Y)
    p.box(12, 6, 1, 1, Y)

def letter(p):
    p.box(1, 0, 14, 8, 'paper', lambda x, y: 1.05 - 0.05 * x - 0.03 * y)
    for i in range(7):
        p.dot(1 + i, i * 5 // 6, DG)
        p.dot(14 - i, i * 5 // 6, DG)
    p.box(7, 4, 2, 2, R)

def disk(p):
    for y in (0, 3, 6):                                          # a pack of platters
        p.box(1, y, 14, 2, 'grey', lambda i, j: 1 - 0.09 * abs(i - 5))
    for y in (2, 5):
        p.box(1, y, 14, 1, K)
        p.box(7, y, 2, 1, W)

def goodbye():
    """A terminal left on at night."""
    def far(x):
        return 15 + 2 * math.sin(x / 7 + 2) + 1.2 * math.sin(x / 3)
    def near(x):
        return 18 + 1.6 * math.sin(x / 10)
    def scene(x, y):
        if y >= near(x):
            return 'grass', 0.68 - 0.06 * (y - near(x)) - 0.004 * abs(x - 33)
        if y >= far(x):
            return 'grass', 0.3 - 0.03 * (y - far(x))
        return 'sky', max((y - 3) / 14, 0.75 - math.hypot((x - 65) / 1.3, y - 6) / 12)
    p = Pic(78, 24, scene)
    stars(p, 26, 10, 11)
    for y in range(24):                                          # a crescent
        for x in range(56, 76):
            if math.hypot(x - 65, y - 6) <= 5.2 and math.hypot(x - 68.2, y - 5) > 4.7:
                p.dot(x, y, 'moon', 1.1 - 0.12 * (x - 60))
    p.box(17, 1, 33, 16, 'grey', lambda x, y: 0.92 - 0.008 * (x - 17) - 0.022 * y)        # the terminal
    p.box(17, 1, 33, 1, LW)
    p.box(19, 3, 29, 12, K)
    p.box(20, 4, 27, 10, 'grass', lambda x, y: 0.24 - math.hypot((x - 33) / 3, y - 9) / 30)  # its screen glows
    for x, y in p.letters(23, 5, 'BYE!'):
        p.dot(x + 1, y, LG)
    p.box(14, 18, 39, 4, 'grey', lambda x, y: 0.85 - 0.01 * (x - 14))
    for y in (18, 20):
        for x in range(16 + y // 2 % 2, 49, 4):
            p.box(x, y, 3, 1, LW)
            p.box(x, y + 1, 3, 1, W)
            p.box(x + 3, y, 1, 2, DG)
    return p

def pictures():
    return {'welcome': welcome(), 'goodbye': goodbye(),
            'main': strip('MAIN MENU', machine, LM, 'plum'), 'messages': strip('MESSAGES', bubbles, LY, 'blue'),
            'mail': strip('MAIL', letter, LY, 'red'), 'files': strip('FILES', disk, LC, 'teal')}

if __name__ == '__main__':
    for n, p in pictures().items():
        d = p.ans()
        with open(f'{sys.argv[1]}/{n}.ans', 'wb') as f:
            f.write(d)
        print(f'{n}.ans: {len(d)} bytes')
        if len(sys.argv) > 2:
            p.png(f'{sys.argv[2]}/{n}.png')
