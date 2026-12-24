#!/usr/bin/env python3
"""Screenshots for the docs: boot build/disk.img in simh, run some sessions on
the console, and draw what the terminal showed as PNG files in docs/images.

    python3 tools/screenshots.py [simh] [scene...]

simh defaults to SIMH from config.mk.  Scenes: boot system shell edit config network
web disks text bbs decnet mount sethost x (default all).  decnet, mount, sethost
and x need cppdecnet's decnetd and dnfal (CPPDECNET, as for tests/login.py
--decnet); they are skipped without them.  The web scene photographs httpd's
pages with headless Chromium, and is skipped without it.  The x scene runs the
X programs and photographs their windows, which appear on this screen: leave
them alone until it ends.  It needs $DISPLAY, xwd and PathNoWorks's pnw-x11
(PNWX11).  Needs Pillow and the DejaVu Sans Mono font."""

import base64, os, pty, re, shutil, socket, struct, subprocess, sys, tempfile, threading, time, urllib.request
from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'docs', 'images')
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf'
BOLD = '/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf'


def simh_path():
    for a in sys.argv[1:]:
        if os.path.sep in a:
            return a
    for f in ('config.local.mk', 'config.mk'):
        try:
            m = re.search(r'(?m)^SIMH\s*[:?]?=\s*(\S+)', open(os.path.join(ROOT, f)).read())
            if m:
                return os.path.join(ROOT, os.path.expanduser(m[1].replace('$(TOP)', ROOT)))
        except OSError:
            pass
    return 'pdp11'


# ---- a small VT100: enough for the shell and edit ----

class Screen:
    def __init__(self, cols=80, rows=24, scroll=True, color=False, enc='latin-1'):
        self.cols, self.rows, self.scroll, self.enc = cols, rows, scroll, enc
        self.lines = [[' '] * cols for _ in range(rows)]
        self.color = color      # keep each cell's colours too, as (fg, bg, bold) with ANSI numbers
        self.at = [[None] * cols for _ in range(rows)]
        self.sgr = None         # the colours being written with
        self.gfx = False        # ESC ( 0: the DEC line drawing
        self.saved = (0, 0)
        self.r = self.c = 0
        self.esc = None

    GFX = dict(zip('qxlkmjtuvwna`', '─│┌┐└┘├┤┴┬┼▒◆'))

    def feed(self, data):
        for ch in data.decode(self.enc, 'replace'):
            if self.esc is not None:
                self.esc += ch
                if self.esc in ('(', ')') or self.esc == '[' or (self.esc.startswith('[') and not ch.isalpha()):
                    continue
                if self.esc[0] in '()':
                    self.gfx = self.esc == '(0'
                else:
                    self.escape(self.esc)
                self.esc = None
            elif ch == '\x1b':
                self.esc = ''
            elif ch == '\r':
                self.c = 0
            elif ch == '\n':
                self.down()
            elif ch == '\b':
                self.c = max(0, self.c - 1)
            elif ch == '\t':
                self.c = min(self.cols - 1, (self.c // 8 + 1) * 8)
            elif ch == '\x07' or ord(ch) < 32 or ord(ch) == 127:
                pass
            else:
                if self.c >= self.cols:
                    self.c = 0
                    self.down()
                self.lines[self.r][self.c] = self.GFX.get(ch, ch) if self.gfx else ch
                self.at[self.r][self.c] = self.sgr
                self.c += 1

    def down(self):
        self.r += 1
        if self.r >= self.rows:
            if self.scroll:
                self.lines.append([' '] * self.cols)
                self.at.append([None] * self.cols)
                self.rows += 1
            else:
                self.lines.pop(0)
                self.at.pop(0)
                self.lines.append([' '] * self.cols)
                self.at.append([None] * self.cols)
                self.r = self.rows - 1

    def escape(self, e):
        if not e.startswith('[') or '?' in e:
            return
        cmd, args = e[-1], [int(x) if x else 0 for x in e[1:-1].split(';')] if len(e) > 2 else []
        if cmd in 'Hf':
            self.r = (args[0] if args and args[0] else 1) - 1
            self.c = (args[1] if len(args) > 1 and args[1] else 1) - 1
            if not self.scroll:     # a program finding the screen's size asks for 999;999
                self.r, self.c = min(self.r, self.rows - 1), min(self.c, self.cols - 1)
            while self.r >= len(self.lines):
                self.lines.append([' '] * self.cols)
                self.at.append([None] * self.cols)
        elif cmd == 'J':
            self.lines = [[' '] * self.cols for _ in range(len(self.lines))]
            self.at = [[None] * self.cols for _ in range(len(self.lines))]
        elif cmd == 'K':
            for i in range(self.c, self.cols):
                self.lines[self.r][i] = ' '
                self.at[self.r][i] = self.sgr
        elif cmd == 's':
            self.saved = (self.r, self.c)
        elif cmd == 'u':
            self.r, self.c = self.saved
        elif cmd == 'm':
            fg, bg, bold = self.sgr or (7, 0, 0)
            for a in args or [0]:
                if a == 0:
                    fg, bg, bold = 7, 0, 0
                elif a == 1:
                    bold = 1
                elif 30 <= a <= 37:
                    fg = a - 30
                elif 40 <= a <= 47:
                    bg = a - 40
            self.sgr = (fg, bg, bold)
        elif cmd == 'A':
            self.r = max(0, self.r - (args[0] if args else 1))
        elif cmd == 'C':
            self.c = min(self.cols - 1, self.c + (args[0] if args else 1))
        elif cmd == 'D':
            self.c = max(0, self.c - (args[0] if args else 1))

    def text(self):
        out = [''.join(l).rstrip() for l in self.lines]
        while out and not out[-1]:
            out.pop()
        return out


# ---- drawing ----

BG, FG, CMD, TITLE_BG, TITLE_FG = (16, 20, 26), (214, 218, 222), (255, 196, 92), (44, 50, 60), (170, 178, 190)


ANSI = [(0, 0, 0), (205, 49, 49), (13, 188, 121), (229, 229, 16), (36, 114, 200), (188, 63, 188), (17, 168, 205), (204, 204, 204)]
BRIGHT = [(102, 102, 102), (241, 76, 76), (35, 209, 139), (245, 245, 67), (59, 142, 234), (214, 112, 214), (41, 184, 219), (255, 255, 255)]


def draw(lines, title, path, maxrows=46, fullscreen=False, cursor=None, cells=None):
    if not fullscreen:
        while lines and not lines[0].strip():
            lines.pop(0)
        lines = lines[-maxrows:]
    font, bold = ImageFont.truetype(FONT, 15), ImageFont.truetype(BOLD, 15)
    cw = round(font.getlength('M'))
    lh, pad, bar = 20, 16, 30
    rows = 24 if fullscreen else len(lines)
    w, h = 80 * cw + 2 * pad, bar + rows * lh + 2 * pad
    im = Image.new('RGB', (w, h), BG)
    d = ImageDraw.Draw(im)
    d.rectangle([0, 0, w, bar], fill=TITLE_BG)
    for i, col in enumerate(((237, 106, 94), (245, 191, 79), (98, 197, 84))):
        d.ellipse([12 + i * 20, 9, 24 + i * 20, 21], fill=col)
    tw = font.getlength(title)
    d.text(((w - tw) / 2, 6), title, font=font, fill=TITLE_FG)
    if cells:       # a full-screen program's colours: per cell
        for i, row in enumerate(lines[:24]):
            for j, ch in enumerate(row):
                fg, bg, b = cells[i][j] or (7, 0, 0)
                x, y = pad + j * cw, bar + pad + i * lh
                if bg:
                    d.rectangle([x, y, x + cw - 1, y + lh - 1], fill=ANSI[bg])
                if ch != ' ':
                    d.text((x, y), ch, font=bold if b else font, fill=(BRIGHT if b else ANSI)[fg])
        lines = []
    for i, l in enumerate(lines):
        y = bar + pad + i * lh
        m = re.match(r'^([#$] )(.*)$', l) if not fullscreen else None
        if m:   # a command typed at the prompt
            d.text((pad, y), m[1], font=font, fill=FG)
            d.text((pad + 2 * cw, y), m[2], font=bold, fill=CMD)
        else:
            d.text((pad, y), l, font=font, fill=FG)
    if cursor:
        x, y = pad + cursor[1] * cw, bar + pad + cursor[0] * lh
        d.rectangle([x, y + 1, x + cw - 1, y + lh - 2], fill=FG)
        ch = lines[cursor[0]][cursor[1]:cursor[1] + 1] if cursor[0] < len(lines) else ''
        if ch.strip():
            d.text((x, y), ch, font=font, fill=BG)
    im.save(path, optimize=True)
    print('wrote', os.path.relpath(path, ROOT))


# ---- driving simh ----

class Console:
    def __init__(self, simh, ini):
        self.fd, slave = pty.openpty()
        self.p = subprocess.Popen([simh, ini], stdin=slave, stdout=slave, stderr=slave,
                                  start_new_session=True)
        os.close(slave)
        os.set_blocking(self.fd, False)
        self.buf = b''
        self.log = b''

    def read(self):
        try:
            d = os.read(self.fd, 65536)
        except OSError:
            d = b''
        self.buf += d
        self.log += d
        return d

    def expect(self, pat, timeout=60):
        end = time.time() + timeout
        while time.time() < end:
            m = re.search(pat, self.buf)
            if m:
                self.buf = self.buf[m.end():]
                return m
            if not self.read():
                time.sleep(0.02)
        raise RuntimeError(f'no {pat!r} in {self.buf[-300:]!r}')

    def send(self, s, slow=False):
        for ch in s:
            os.write(self.fd, ch.encode())
            time.sleep(0.03 if slow else 0.004)

    def cmd(self, c, timeout=60, settle=0.0):
        self.send(c + '\r')
        self.expect(re.escape(c.encode()) + rb'\r*\n', timeout)
        self.expect(rb'(?:^|\n)[#$] $', timeout)
        time.sleep(settle)
        self.read()

    def mark(self):
        """Start a capture, at a fresh prompt."""
        self.read()
        self.buf = b''
        n = len(self.log)
        self.send('\r')
        self.expect(rb'[#$] $')
        return n

    def shot(self, start, title, name, boot=False, **kw):
        s = Screen()
        s.feed(self.log[start:])
        lines = s.text()
        if boot:    # simh's banner, then the boot; not its attach messages
            at = next(i for i, l in enumerate(lines) if l.startswith('boot'))
            lines = [l for l in lines if l.startswith('PDP-11 simulator')][:1] + [''] + lines[at:]
        draw(lines, title, os.path.join(OUT, name), **kw)

    def close(self):
        self.p.kill()


def free_port(kind=socket.SOCK_STREAM):
    with socket.socket(socket.AF_INET, kind) as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def ini(tmp, disk, xu):
    path = os.path.join(tmp, 'boot.ini')
    open(path, 'w').write(f'''set cpu 11/70 4M
set cpu idle
set rp0 rp06
attach -f rp0 SIMH {disk}
set rp1 rp06
attach -n -f rp1 SIMH {tmp}/rp1.dsk
set rl enabled
set rl0 rl02
attach -n -f rl0 SIMH {tmp}/rl0.dsk
set dz lines=8
attach dz 127.0.0.1:{free_port()}
set xu enabled
set xu mac=08:00:2B:11:70:02
{xu}
set noasynch
boot rp0
''')
    return path


def login(con):
    con.expect(rb'login: ', 120)
    con.send('root\r')
    con.expect(rb'Password: ')
    con.send('root\r')
    con.expect(rb'# $')


# ---- scenes ----

def nat_session(simh, tmp, disk, scenes):
    tel, web = free_port(), free_port()
    con = Console(simh, ini(tmp, disk, f'attach xu nat:tcp={tel}:10.0.2.15:23,tcp={web}:10.0.2.15:80'))
    try:
        start = 0
        login(con)
        if 'boot' in scenes:
            con.shot(start, 'simh — PDP-11/70 booting pdp11_os', 'boot.png', boot=True)
        if 'system' in scenes:
            s = con.mark()
            con.cmd('sysinfo')
            con.cmd('mkfs /dev/rp1 > /dev/null; mount /dev/rp1 /mnt; df', 120)
            con.cmd('ps -l')
            con.cmd('mem')
            con.shot(s, 'console — the machine and the system', 'system.png')
            con.cmd('umount /mnt')
        if 'shell' in scenes:
            s = con.mark()
            con.send('dn', slow=True)
            con.send('\t')
            time.sleep(1.5)
            con.send('\x15')        # ^U: the line was only for the list
            time.sleep(0.5)
            con.cmd('ls /bin | wc')
            con.cmd('for f in /etc/passwd /etc/ttys /etc/rc; do echo "$f:$(wc < $f)"; done')
            con.cmd('grep root /etc/passwd | cut -d: -f1,6')
            con.cmd('x=3; while [ $x -gt 0 ]; do echo "countdown $x"; x=$(expr $x - 1); done')
            con.cmd('find /etc -name "*n*" | sort')
            con.shot(s, 'console — the shell: Tab completion, pipelines, loops', 'shell.png')
        if 'edit' in scenes:
            con.cmd("echo '#include <stdio.h>' > hello.c")
            con.cmd("echo 'int main(void)' >> hello.c; echo '{' >> hello.c")
            con.cmd("echo '    printf(\"Hello from the PDP-11/70\\n\");' >> hello.c")
            con.cmd("echo '    return 0;' >> hello.c; echo '}' >> hello.c")
            con.read()
            s = len(con.log)
            con.send('edit hello.c\r')
            time.sleep(2)
            con.send('\x1b[B\x1b[B\x1b[B\x1b[B')    # down to the return
            time.sleep(1)
            con.read()
            scr = Screen(scroll=False)
            scr.feed(con.log[s:])
            draw([''.join(l).rstrip() for l in scr.lines], 'console — edit, the full-screen editor',
                 os.path.join(OUT, 'edit.png'), fullscreen=True, cursor=(scr.r, scr.c))
            con.send('\x18')
            con.expect(rb'# $')
        if 'config' in scenes:
            con.read()
            s = len(con.log)
            con.send('config\r')
            con.expect(rb'Menu', 90)	# up: keys typed while it asks the terminal's size are lost
            time.sleep(1)
            for name, keys, title in (
                    ('config-tcpip.png', ' \x1b[B ', 'TCP/IP: a card, dhcp, the services'),
                    ('config-decnet.png', '\t \x1b[B\r\x15' + '63.152\r\x1b[B\r\x15' + 'pdpos\r', 'DECnet: the node and dnetd'),
                    ('config-serial.png', '\t' + '\x1b[B' * 11 + '  ', 'serial lines: a login or the TU58')):
                time.sleep(2)
                con.send(keys)
                quiet = time.time()     # a redraw takes seconds on simh: wait until it has ended
                end = time.time() + 90
                while time.time() - quiet < 5 and time.time() < end:
                    if con.read():
                        quiet = time.time()
                    time.sleep(0.2)
                scr = Screen(scroll=False, color=True)
                scr.feed(con.log[s:])
                if os.environ.get('DBG'): print(name, repr(con.log[s:][-1500:]))
                draw([''.join(l) for l in scr.lines], 'console — config, ' + title,
                     os.path.join(OUT, name), fullscreen=True, cursor=None, cells=scr.at)
            con.send('q')
            time.sleep(1)
            con.send('\x1b[C\r')	# the unsaved changes: No
            con.expect(rb'# $')
        if 'network' in scenes:
            s = con.mark()
            con.cmd('modload /lib/xu.mod && netd && telnetd', settle=2)
            con.cmd('ifconfig')
            con.cmd('ping -c 3 10.0.2.2', 30)
            # a telnet login from this machine, as guest
            t = socket.create_connection(('127.0.0.1', tel), timeout=30)
            got = b''
            end = time.time() + 30
            while b'login: ' not in got and time.time() < end:
                got += t.recv(4096)
            t.sendall(b'guest\r')
            time.sleep(1)
            t.sendall(b'guest\r')
            time.sleep(3)
            con.cmd('who')
            con.cmd('ps -t ttyp0')
            con.shot(s, 'console — TCP/IP: lwIP in netd, telnet logins', 'network.png')
            t.close()
        if 'disks' in scenes:
            s = con.mark()
            con.cmd('mkfs /dev/rl0', 120)
            con.cmd('mount /dev/rl0 /mnt; cp /etc/motd /etc/passwd /mnt; ls -l /mnt', 60)
            con.cmd('df')
            con.cmd('umount /mnt; fsck /dev/rl0', 120)
            con.shot(s, 'console — disks: mkfs, mount, df, fsck', 'disks.png')
        if 'text' in scenes:
            con.cmd("echo 'for n in 1 2 3 4 5; do' > squares.sh")
            con.cmd("echo '    echo \"$n squared is $(expr $n \\* $n)\"' >> squares.sh; echo done >> squares.sh")
            s = con.mark()
            con.cmd('cat squares.sh')
            con.cmd('sh squares.sh')
            con.cmd('cut -d: -f1,7 /etc/passwd | sort | head -n 5')
            con.cmd('grep -n root /etc/passwd /etc/httpd')
            con.cmd('ls /bin | cut -c1 | uniq -c | sort -rn | head -n 5')
            con.shot(s, 'console — shell scripts and text tools', 'text.png')
        if 'web' in scenes:
            web_scene(con, web, tmp)
        con.send('halt\r')
        con.expect(rb'halted', 60)
    finally:
        con.close()


VGA = [(0, 0, 0), (170, 0, 0), (0, 170, 0), (170, 85, 0), (0, 0, 170), (170, 0, 170), (0, 170, 170), (170, 170, 170),
       (85, 85, 85), (255, 85, 85), (85, 255, 85), (255, 255, 85), (85, 85, 255), (255, 85, 255), (85, 255, 255), (255, 255, 255)]


class Colour(Screen):
    """An ANSI terminal with the PC's characters, as SyncTERM is: each place
    holds a character, its colour and the one behind it."""
    def __init__(self):
        self.look = [7, 0, 0, 0]        # colour, behind, bold, reverse
        super().__init__(scroll=False)
        self.lines = [self.blank() for _ in range(self.rows)]

    def blank(self):
        return [(0x20, 7, 0)] * self.cols

    def place(self):
        f, b, bold, rev = self.look
        return (b, f) if rev else (f + 8 * bold, b)

    def feed(self, data):
        for c in data:
            if self.esc is not None or c < 32 or c == 127:
                super().feed(bytes([c]))
                continue
            if self.c >= self.cols:
                self.c = 0
                self.down()
            self.lines[self.r][self.c] = (c, *self.place())
            self.c += 1

    def down(self):
        self.r += 1
        if self.r >= self.rows:
            self.lines = self.lines[1:] + [self.blank()]
            self.r = self.rows - 1

    def escape(self, e):
        if e[-1] == 'm':
            for v in [int(x or 0) for x in e[1:-1].split(';')]:
                if v == 0:
                    self.look = [7, 0, 0, 0]
                elif v == 1:
                    self.look[2] = 1
                elif v == 7:
                    self.look[3] = 1
                elif 30 <= v <= 37:
                    self.look[0] = v - 30
                elif 40 <= v <= 47:
                    self.look[1] = v - 40
        elif e[-1] == 'J':
            self.lines = [self.blank() for _ in range(self.rows)]
        elif e[-1] == 'K':
            self.lines[self.r][self.c:] = self.blank()[self.c:]
        else:
            super().escape(e)

    def save(self, name, title):
        rows = len(self.lines)
        while rows > 1 and self.lines[rows - 1] == self.blank():
            rows -= 1
        font, bold = ImageFont.truetype(FONT, 15), ImageFont.truetype(BOLD, 15)
        cw, lh, pad, bar = 9, 18, 14, 30
        w, h = self.cols * cw + 2 * pad, bar + rows * lh + 2 * pad
        im = Image.new('RGB', (w, h), VGA[0])
        d = ImageDraw.Draw(im)
        d.rectangle([0, 0, w, bar], fill=TITLE_BG)
        for i, col in enumerate(((237, 106, 94), (245, 191, 79), (98, 197, 84))):
            d.ellipse([12 + i * 20, 9, 24 + i * 20, 21], fill=col)
        d.text(((w - font.getlength(title)) / 2, 6), title, font=font, fill=TITLE_FG)
        dots = {0xb0: lambda i, j: j % 2 == 0 and (i + j) % 4 == 0, 0xb1: lambda i, j: (i + j) % 2 == 0,
                0xb2: lambda i, j: not (j % 2 == 0 and (i + j) % 4 == 0)}
        for r in range(rows):
            for c, (ch, f, b) in enumerate(self.lines[r]):
                x, y = pad + c * cw, bar + pad + r * lh
                d.rectangle([x, y, x + cw - 1, y + lh - 1], fill=VGA[b])
                if ch in (0xdb, 0xdf, 0xdc):
                    d.rectangle([x, y + (lh // 2 if ch == 0xdc else 0), x + cw - 1, y + (lh // 2 if ch == 0xdf else lh) - 1], fill=VGA[f])
                elif ch in dots:
                    d.point([(x + i, y + j) for j in range(lh) for i in range(cw) if dots[ch](x + i, y + j)], fill=VGA[f])
                elif ch != 0x20:
                    d.text((x, y), bytes([ch]).decode('cp437'), font=bold if f > 7 else font, fill=VGA[f])
        im.save(os.path.join(OUT, name), optimize=True)
        print('wrote', os.path.relpath(os.path.join(OUT, name), ROOT))


class Caller:
    """A caller of the BBS, over telnet."""
    def __init__(self, port):
        self.s = socket.create_connection(('127.0.0.1', port), timeout=30)
        self.s.setblocking(False)
        self.raw = self.buf = b''
        self.screen, self.asked = Colour(), 0

    def read(self):
        try:
            self.raw += self.s.recv(4096)
        except BlockingIOError:
            return False
        for cmd in re.findall(rb'\xff([\xfb\xfd])\0', self.raw):     # BINARY: yes, both ways
            self.s.sendall(bytes([255, 504 - cmd[0], 0]))
        d = re.sub(rb'\xff[\xfb-\xfe].', b'', self.raw, flags=re.S)
        i = d.find(b'\xff')
        self.raw, d = (d[i:], d[:i]) if i >= 0 else (b'', d)
        for _ in range(d.count(b'\x1b[6n')):    # the size, then four columns on: not UTF-8
            self.asked += 1
            self.s.sendall(b'\x1b[24;%dR' % (80 if self.asked % 2 else 4))
        self.screen.feed(d)
        self.buf += d
        return True

    def do(self, *steps):
        """Pairs: wait for this, then type that."""
        for pat, s in zip(steps[::2], steps[1::2]):
            end = time.time() + 60
            while not (m := re.search(pat.encode(), self.buf)):
                if time.time() > end:
                    raise RuntimeError(f'no {pat!r} in {self.buf[-300:]!r}')
                if not self.read():
                    time.sleep(0.02)
            self.buf = self.buf[m.end():]
            if s:
                self.s.sendall(s.encode())

    def settle(self, t=1.5):
        end = time.time() + t
        while time.time() < end:
            if not self.read():
                time.sleep(0.02)
        self.buf = b''

    def fresh(self):
        """An empty screen, as after the terminal's own clear key."""
        self.settle()
        self.screen = Colour()

    def shot(self, name, title):
        self.settle()
        self.screen.save(name, title)


def bbs_session(simh, tmp, disk):
    """The BBS, from telnet: what callers and the sysop see."""
    port = free_port()
    con = Console(simh, ini(tmp, disk, f'attach xu nat:tcp={port}:10.0.2.15:2323'))
    main, area, note = r'for the menu\): \S*$', r'\w.*\): \S*$', 'telnet — TeleHog 2'
    try:
        login(con)
        con.cmd(time.strftime('date %Y%m%d%H%M%S', time.gmtime()))
        con.send('bbsadm -i\r')
        for pat, s in ((rb'on the BBS: ', 'Operator'), (rb'characters: ', 'secret'), (rb'Again: ', 'secret')):
            con.expect(pat)
            con.send(s + '\r')
        con.expect(rb'ready(?s:.*)# $')
        con.cmd('cp /etc/motd /bbs/files/area1/motd.txt; cp /bin/snake /bin/basic /bin/life /bbs/files/area1; chown bbs /bbs/files/area1/*')
        con.cmd("echo 'Programs and texts for the PDP-11' > /bbs/files/area1/FILE_ID.DIZ; chown bbs /bbs/files/area1/*")
        con.cmd('modload /lib/xu.mod && netd && telnetd -b -u bbs -l /bin/bbs 2323', settle=3)
        def join(name, where):
            c = Caller(port)
            c.do('or NEW:', '')
            if name == 'Mabel':
                c.shot('bbs-welcome.png', note + ', to a colour terminal')
            c.do('', 'new\r', 'you want:', name + '\r', r'characters\):', 'pass\r', 'Again:', 'pass\r',
                 'calling from', where + '\r', 'Press a key', ' ', main, '')
            return c
        a = join('Mabel', 'Leeds')
        b = join('Dexter', 'Ohio')
        s = Caller(port)
        s.do('or NEW:', 'operator\r', 'Password:', 'secret\r', 'Press a key', ' ', main, '')
        a.fresh()
        a.do('', '?', main, '')
        a.shot('bbs-main.png', note + ': the main menu')
        # files: the sysop takes in what is in the directory, and describes it
        s.do('', 's')
        s.do(r'\[Nodes\]', '4', r'\[Files\](?s:.*)Q quit', 'f', 'files in General(?s:.*)Q quit', 's', '4 files added', '')
        for i in range(4):
            s.settle()
            row = re.search(r'>\s*(\S+)', next(bytes(c[0] for c in l).decode('cp437') for l in s.screen.lines if l[0][0] == 0x3e))[1]
            s.do('', '\r')
            s.settle(0.5)
            s.do('', '\x15' + {'motd.txt': 'Message of the day', 'snake': 'Eat and grow longer', 'basic': 'BASIC interpreter',
                              'life': "Conway's Life"}.get(row, row) + '\r')
            s.settle(0.5)
            s.do('', '\x1b[B')
        s.settle()
        s.do('', 'q')
        # messages
        def post(c, subject, *lines):
            c.do('', 'm', area, 'p', 'To .*:', '\r', 'Subject:', subject + '\r')
            for i, l in enumerate(lines + ('/s',)):
                c.do(r' %d\x1b.* ' % (i + 1), l + '\r')
            c.do('Posted as', '', area, 'q', main, '')
        post(a, 'Hello from Leeds', 'Is anyone else here on a real VT220?', 'The colours are lovely, but mine is green.')
        post(b, 'Best score at Snake', '412, on the second try.', 'Beat that!')
        a.do('', 'm', area, '')
        a.fresh()
        a.do('', '?', area, '')
        a.shot('bbs-messages.png', note + ': messages')
        a.fresh()
        a.do('', 'n', '412', '')
        a.shot('bbs-read.png', note + ': reading a message')
        a.do('', 'q')
        a.settle()
        if not re.search(rb'for the menu', bytes(c[0] for c in a.screen.lines[a.screen.r])):
            a.do('', 'q')
        a.settle()
        # files, as a caller sees them
        a.do('', 'f')
        a.settle()
        if b'Which area' in bytes(c[0] for c in a.screen.lines[a.screen.r]):
            a.do('', '1\r')
        a.fresh()
        a.do('', '?', area, 'l', area, '')
        a.shot('bbs-files.png', note + ': files')
        a.do('', 'q', main, '')
        # chat
        a.fresh()
        a.do('', 'c', 'Mabel has come in', '')
        b.do('', 'c', 'Dexter has come in', '')
        for c, l in ((b, 'evening all'), (a, 'hello Dexter!  is that Snake score real?'), (b, 'I have a witness'),
                     (a, 'then I know what I am doing tonight')):
            c.settle(1.2)
            c.do('', l + '\r')
        a.settle(2)
        a.shot('bbs-chat.png', note + ': the chat room')
        # the sysop's screens
        for k, name, what in (('1', 'bbs-nodes.png', 'who is on'), ('2', 'bbs-users.png', 'the users'),
                              ('5', 'bbs-doors.png', 'the doors'), ('7', 'bbs-settings.png', 'the settings')):
            s.do('', k)
            s.settle(3)
            s.shot(name, 'bbsadm: ' + what)
        a.do('', '/q\r', main, '')
        a.fresh()
        a.do('', 'g', 'Leave the BBS', 'y')
        a.shot('bbs-goodbye.png', note + ': goodbye')
        con.send('halt\r')
        con.expect(rb'halted', 60)
    finally:
        con.close()


def web_scene(con, port, tmp):
    chrome = shutil.which('chromium') or shutil.which('google-chrome')
    if not chrome:
        return print('skip web: no chromium')
    con.cmd('modload /lib/xu.mod; netd; httpd', settle=3)
    for path, name, height in (('/', 'web-welcome.png', 970), ('/status', 'web-status.png', 1650)):
        # fetched here first: a snap Chromium cannot see our files, and the
        # status page's reload would keep it waiting
        with urllib.request.urlopen(f'http://127.0.0.1:{port}{path}', timeout=90) as r:
            page = r.read()
        with urllib.request.urlopen(f'http://127.0.0.1:{port}/style.css', timeout=90) as r:
            css = r.read()
        page = re.sub(rb'<meta[^>]*refresh[^>]*>', b'', page)
        page = page.replace(b'<link rel="stylesheet" href="/style.css">', b'<style>' + css + b'</style>')
        url = 'data:text/html;base64,' + base64.b64encode(page).decode()
        out = os.path.join(OUT, name)
        subprocess.run([chrome, '--headless', '--disable-gpu', '--hide-scrollbars',
                        f'--window-size=900,{height}', f'--screenshot={out}', url],
                       check=True, capture_output=True, timeout=120)
        print('wrote', os.path.relpath(out, ROOT))


def window(title, path):
    """Photograph the window with this title."""
    for i in range(60):
        r = subprocess.run(['xwd', '-silent', '-name', title], capture_output=True)
        if not r.returncode:
            break
        time.sleep(1)
    else:
        raise RuntimeError(f'no window {title!r}')
    time.sleep(8)               # let it finish drawing
    d = subprocess.run(['xwd', '-silent', '-name', title], capture_output=True, check=True).stdout
    h = struct.unpack('>25I', d[:100])
    header, width, height, bpp, stride, ncolors = h[0], h[4], h[5], h[11], h[12], h[19]
    at = header + ncolors * 12
    Image.frombuffer('RGB', (width, height), d[at:at + stride * height], 'raw',
                     'BGRX' if bpp == 32 else 'BGR', stride, 1).save(path, optimize=True)
    print('wrote', os.path.relpath(path, ROOT))


def x_session(simh, tmp, disk):
    bin = os.environ.get('CPPDECNET', os.path.expanduser('~/Source/Decnet/cppdecnet/build/release/bin'))
    pnw = os.environ.get('PNWX11', os.path.expanduser('~/Source/PathNoWorks/build/tools/pnw-x11/pnw-x11'))
    if not (os.path.exists(f'{bin}/decnetd') and os.path.exists(pnw) and os.environ.get('DISPLAY')
            and shutil.which('xwd')):
        return print('skip x: needs decnetd, pnw-x11, xwd and $DISPLAY')
    a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    a.bind(('127.0.0.1', 0))
    b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    b.bind(('127.0.0.1', 0))
    xuport, rport = free_port(socket.SOCK_DGRAM), free_port(socket.SOCK_DGRAM)

    def relay(src, dst, to):
        while True:
            try:
                dst.sendto(src.recv(2000), to)
            except OSError:
                pass
    threading.Thread(target=relay, args=(a, b, ('127.0.0.1', rport)), daemon=True).start()
    threading.Thread(target=relay, args=(b, a, ('127.0.0.1', xuport)), daemon=True).start()
    conf, api = os.path.join(tmp, 'x.conf'), os.path.join(tmp, 'api.sock')
    open(conf, 'w').write(f'''routing 63.150 --type l1router
node 63.150 CPPNOD
node 63.152 PDPOS
circuit eth-0 Ethernet udp:{rport}:127.0.0.1:{b.getsockname()[1]} --t3 5
api {api}
''')
    env = dict(os.environ, HOME=tmp, XDG_STATE_HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_CACHE_HOME=tmp)
    quiet = dict(stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    router = subprocess.Popen([f'{bin}/decnetd', '-L', 'warning', conf], env=env, cwd=tmp, **quiet)
    time.sleep(2)
    bridge = subprocess.Popen([pnw, '--socket', api, 'serve', '--allow', 'PDPOS'], **quiet)
    con = Console(simh, ini(tmp, disk, f'attach xu udp:{xuport}:127.0.0.1:{a.getsockname()[1]}'))
    try:
        login(con)
        con.cmd('modload /lib/xu.mod && dnetd && netd')
        con.cmd("echo 'sysinfo; df; who; sleep 600' > /tmp/demo")
        time.sleep(15)              # the router's hellos
        for command, title, name in (
                ('xdesk', 'pdp11_os desktop', 'xdesk.png'),
                ('xclock', 'xclock (PDP-11)', 'xclock.png'),
                ('xterm -e /bin/sh /tmp/demo', 'xterm (PDP-11)', 'xterm.png'),
                ('xfilemanager /etc', 'files (PDP-11)', 'xfilemanager.png'),
                ('xviewer /bin/ls', 'viewer (PDP-11)', 'xviewer.png'),
                ('xedit /etc/rc', 'editor (PDP-11)', 'xedit.png'),
                ('xfract', 'xfract (PDP-11)', 'xfract.png')):
            program, _, rest = command.partition(' ')
            con.read()
            n = len(con.log)
            con.cmd(f'{program} -d cppnod::0 {rest} &')
            pid = re.findall(rb'(?m)^(\d+)\r', con.log[n:])
            window(title, os.path.join(OUT, name))
            con.cmd(f'kill {pid[-1].decode()}', settle=3)
        con.send('halt\r')
        con.expect(rb'halted', 60)
    finally:
        con.close()
        bridge.terminate()
        router.terminate()
        bridge.wait()
        router.wait()           # it removes its API socket


def decnet_session(simh, tmp, disk, scenes):
    bin = os.environ.get('CPPDECNET', os.path.expanduser('~/Source/Decnet/cppdecnet/build/release/bin'))
    if not os.path.exists(f'{bin}/decnetd') or not os.path.exists(f'{bin}/dnfal'):
        return print(f'skip decnet: no decnetd and dnfal in {bin} (set CPPDECNET)')
    # simh <-> relay <-> decnetd, over UDP on this machine
    a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    a.bind(('127.0.0.1', 0))
    b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    b.bind(('127.0.0.1', 0))
    xuport, rport = free_port(socket.SOCK_DGRAM), free_port(socket.SOCK_DGRAM)

    def relay(src, dst, to):
        while True:
            try:
                dst.sendto(src.recv(2000), to)
            except OSError:
                pass
    threading.Thread(target=relay, args=(a, b, ('127.0.0.1', rport)), daemon=True).start()
    threading.Thread(target=relay, args=(b, a, ('127.0.0.1', xuport)), daemon=True).start()
    fal = os.path.join(tmp, 'fal')
    os.makedirs(os.path.join(fal, 'games'))
    open(os.path.join(fal, 'README.TXT'), 'w').write(
        'Files on CPPNOD, a cppdecnet router, fetched over DECnet by a PDP-11/70\n'
        'running pdp11_os.  dncopy speaks DAP to the FAL, object 17.\n')
    open(os.path.join(fal, 'NODES.TXT'), 'w').write('63.150 CPPNOD\n29.152 PDPOS\n')
    open(os.path.join(fal, 'BOOT.SAV'), 'wb').write(bytes(i & 0xff for i in range(5000)))
    conf = os.path.join(tmp, 'router.conf')
    open(conf, 'w').write(f'''routing 63.150 --type l1router
node 63.150 CPPNOD
node 63.152 PDPOS
circuit eth-0 Ethernet udp:{rport}:127.0.0.1:{b.getsockname()[1]} --t3 5
object --number 17 --name FAL --file {bin}/dnfal --argument {fal} --argument rw
chost TEST --file {sys.executable} --argument {os.path.join(ROOT, 'tests', 'ctermhost.py')}
''')
    env = dict(os.environ, HOME=tmp, XDG_STATE_HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_CACHE_HOME=tmp)
    router = subprocess.Popen([f'{bin}/decnetd', '-L', 'warning', conf], stdout=subprocess.DEVNULL,
                              stderr=subprocess.DEVNULL, env=env, cwd=tmp)
    con = Console(simh, ini(tmp, disk, f'attach xu udp:{xuport}:127.0.0.1:{a.getsockname()[1]}'))
    try:
        login(con)
        con.cmd('modload /lib/xu.mod && dnetd && netd')
        time.sleep(15)              # the router's hellos
        if 'mount' in scenes:
            s = con.mark()
            con.cmd("mount 'CPPNOD::' /mnt; mount", 60)
            con.cmd('ls -l /mnt', 90)
            con.cmd('cat /mnt/readme.txt', 90)
            con.cmd('grep 29 /mnt/nodes.txt | sort -r', 90)
            con.cmd('cp /etc/motd /mnt/games; ls -l /mnt/games', 90)
            con.cmd('umount /mnt', 60)
            con.shot(s, "console — another node's files, mounted over DECnet", 'mount.png')
        if 'sethost' in scenes:
            s = con.mark()
            con.send('sethost cppnod\r')
            con.expect(rb'> ', 60)
            con.send('hello from the PDP-11\r', slow=True)
            con.expect(rb'characters.*\r*\n(?s:.*)> ', 60)
            con.send('bye\r', slow=True)
            con.expect(rb'(?s)Goodbye.*# $', 60)
            con.shot(s, 'console — sethost: a CTERM session on another node', 'sethost.png')
        if 'decnet' not in scenes:
            con.send('halt\r')
            con.expect(rb'halted', 60)
            return
        s = con.mark()
        con.cmd('ncp show executor')
        con.cmd('loop cppnod count 10 length 300', 60)
        con.cmd('dndir cppnod::', 60)
        con.cmd('dntype cppnod::README.TXT', 60)
        con.cmd('dncopy -v "cppnod::*.*" /tmp; ls -l /tmp', 90)
        con.cmd('dncopy -v /etc/motd cppnod::games/', 60)
        con.shot(s, 'console — DECnet Phase IV: ncp, loop, dndir, dncopy', 'decnet.png', maxrows=60)
        con.send('halt\r')
        con.expect(rb'halted', 60)
    finally:
        con.close()
        router.terminate()


def main():
    simh = simh_path()
    scenes = [a for a in sys.argv[1:] if os.path.sep not in a] or \
        ['boot', 'system', 'shell', 'edit', 'config', 'network', 'web', 'disks', 'text', 'bbs', 'decnet', 'mount', 'sethost', 'x']
    os.makedirs(OUT, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix='pdp11shots-')
    try:
        disk = os.path.join(tmp, 'disk.img')
        shutil.copy(os.path.join(ROOT, 'build', 'disk.img'), disk)
        dn = {'decnet', 'mount', 'sethost'}
        if set(scenes) - dn - {'x', 'bbs'}:
            nat_session(simh, tmp, disk, scenes)
        if 'bbs' in scenes:
            shutil.copy(os.path.join(ROOT, 'build', 'disk.img'), disk)
            bbs_session(simh, tmp, disk)
        if dn & set(scenes):
            shutil.copy(os.path.join(ROOT, 'build', 'disk.img'), disk)
            decnet_session(simh, tmp, disk, scenes)
        if 'x' in scenes:
            shutil.copy(os.path.join(ROOT, 'build', 'disk.img'), disk)
            x_session(simh, tmp, disk)
    finally:
        shutil.rmtree(tmp)


if __name__ == '__main__':
    main()
