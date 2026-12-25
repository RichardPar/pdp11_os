#!/usr/bin/env python3
"""A demo video: boot build/disk.img in simh (a PDP-11/70), use it, and write an mp4.

    python3 tools/video.py [out.mp4] [simh]       (default build/pdp11os-demo.mp4)

What the console prints is logged with the time it came, then replayed through the
terminal emulator of tools/screenshots.py and drawn frame by frame; ffmpeg encodes
them.  Waits are cut to at most GAP seconds, and the whole is played SPEED times
faster.  Needs Pillow, ffmpeg and the DejaVu Sans Mono font."""

import os, re, socket, shutil, subprocess, sys, tempfile, threading, time, http.server, functools
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import screenshots as S
from PIL import Image, ImageDraw, ImageFont

ROOT = S.ROOT
SPEED, GAP, FPS = 1.0, 2.5, 20
W, H = 1280, 720
CW, LH, FS = 11, 24, 18
BG, PANEL = (16, 20, 26), (28, 33, 41)

FEATURES = ['Boot and fsck', 'config: set up DECnet', 'DECnet examples', 'TCP/IP networking',
            'pkg package manager', 'Berkeley Pascal', 'The BBS', 'System tools', 'Shell and pipes',
            'C compiler (cc)', 'make', 'Full-screen editor', 'BASIC']


class Rec(S.Console):
    """A console that keeps (time, bytes) and the times scenes began; a later
    session carries on from where the earlier ones ended."""
    def __init__(self, simh, ini, ev, marks):
        self.ev, self.marks = ev, marks
        self.off = (ev[-1][0] + 2.0) if ev else 0.0
        self.t0 = time.time()
        super().__init__(simh, ini)

    def now(self):
        return self.off + time.time() - self.t0

    def read(self):
        d = super().read()
        if d:
            self.ev.append((self.now(), d))
        return d

    def scene(self, n):
        self.marks.append((self.now(), n))

    def type(self, s, delay=0.09):
        for ch in re.findall(r'\x1b\[.|.', s, re.S):     # an arrow key goes in one piece
            os.write(self.fd, ch.encode())
            time.sleep(delay)
            self.read()

    def run(self, c, timeout=60, pause=2.5):
        self.type(c)
        self.wait(0.6)
        self.send('\r')
        self.expect(re.escape(c.encode()) + rb'\r*\n', timeout)
        self.expect(rb'(?:^|\n)[#$] $', timeout)
        self.read()
        self.wait(pause)

    def wait(self, secs):
        end = time.time() + secs
        while time.time() < end:
            self.read()
            time.sleep(0.05)

    def quiet(self, secs, limit=120):
        q, end = time.time(), time.time() + limit
        while time.time() - q < secs and time.time() < end:
            if self.read():
                q = time.time()
            time.sleep(0.1)

    def login(self):
        self.expect(rb'login: ', 150)
        self.wait(1)
        self.type('root'); self.send('\r')
        self.expect(rb'Password: ')
        self.wait(0.5)
        self.type('root', 0.15); self.send('\r')
        self.expect(rb'# $')
        self.wait(2)


def router(tmp):
    """A DECnet router and file server (cppdecnet) that simh's XU talks to over UDP."""
    bin = os.environ.get('CPPDECNET', '/usr/local/bin')
    a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); a.bind(('127.0.0.1', 0))
    b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); b.bind(('127.0.0.1', 0))
    xuport, rport = S.free_port(socket.SOCK_DGRAM), S.free_port(socket.SOCK_DGRAM)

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
    open(os.path.join(fal, 'NODES.TXT'), 'w').write('63.150 CPPNOD\n63.152 PDPOS\n')
    conf = os.path.join(tmp, 'router.conf')
    open(conf, 'w').write(f'''routing 63.150 --type l1router
node 63.150 CPPNOD
node 63.152 PDPOS
circuit eth-0 Ethernet udp:{rport}:127.0.0.1:{b.getsockname()[1]} --t3 5
object --number 17 --name FAL --file {bin}/dnfal --argument {fal} --argument rw
chost TEST --file {sys.executable} --argument {os.path.join(ROOT, 'tests', 'ctermhost.py')}
''')
    env = dict(os.environ, HOME=tmp, XDG_STATE_HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_CACHE_HOME=tmp)
    p = subprocess.Popen([f'{bin}/decnetd', '-L', 'warning', conf], stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, env=env, cwd=tmp)
    return p, f'attach xu udp:{xuport}:127.0.0.1:{a.getsockname()[1]}'


def bbs_scene(con):
    """The bulletin board, on the console: the name bbs logs in without a password."""
    main, area = rb'for the menu\): \S*$', rb'\w.*\): \S*$'
    con.run('bbsadm -i', 0.1) if False else None
    con.send('bbsadm -i\r')
    for pat, t in ((rb'on the BBS: ', 'Operator'), (rb'characters: ', 'secret'), (rb'Again: ', 'secret')):
        con.expect(pat)
        con.wait(0.8)
        con.type(t, 0.1)
        con.send('\r')
    con.expect(rb'ready(?s:.*)# $')
    con.wait(3)
    con.run('login bbs', 30, 0.5)  if False else None
    con.send('login bbs\r')
    con.expect(rb'or NEW:', 60)
    con.wait(3)
    for pat, t in ((None, 'new'), (rb'you want:', 'Mabel'), (rb'characters\):', 'pass'), (rb'Again:', 'pass'),
                   (rb'calling from', 'Leeds')):
        if pat:
            con.expect(pat, 60)
            con.wait(0.8)
        con.type(t, 0.1)
        con.send('\r')
    con.expect(rb'Press a key', 60)
    con.wait(2)
    con.send(' ')
    con.expect(main, 60)
    con.wait(2.5)
    con.type('?', 0.2)
    con.quiet(2, 20)
    con.wait(3)
    con.type('m', 0.2)
    con.quiet(2, 30)
    con.wait(3)
    con.type('p', 0.3)
    con.quiet(2, 20)
    con.type('', 0)
    con.send('\r')                                  # to: all
    con.quiet(2, 20)
    con.type('Hello from a PDP-11/70', 0.1)
    con.send('\r')
    con.quiet(2, 20)
    for line in ('Posted from the console of a 1970s machine,', 'running a bulletin board in 2026.', '/s'):
        con.type(line, 0.08)
        con.send('\r')
        con.quiet(1.5, 20)
    con.wait(2)
    con.type('l', 0.3)
    con.quiet(2, 20)
    con.send('\r')                                  # from the last 20
    con.quiet(2, 20)
    con.wait(3)
    con.type('q', 0.2)
    con.quiet(2, 20)
    con.type('g', 0.5)
    con.quiet(2, 20)
    con.wait(1)
    con.type('y', 0.5)
    con.expect(rb'# $', 60)
    con.wait(2)


def decnet_part(simh, tmp, disk, ev, marks):
    rt, xu = router(tmp)
    con = Rec(simh, S.ini(tmp, disk, xu), ev, marks)
    try:
        con.scene(0)
        con.login()

        con.scene(1)
        con.read()
        con.send('config\r')
        con.expect(rb'Menu', 120)
        con.wait(3)
        con.type(' ', 0.5)                          # the Ethernet driver: xu
        con.quiet(3)
        con.wait(3)
        con.type('\t', 0.5)                        # the DECnet page
        con.quiet(3)
        con.wait(3)
        con.type(' ', 0.5)                          # dnetd on
        con.quiet(3)
        con.wait(2)
        for keys in ('\x1b[B', '\r', '\x15', '63.152', '\r', '\x1b[B', '\r', '\x15', 'pdpos', '\r'):
            con.type(keys, 0.15)
            con.quiet(2.5)
            con.wait(1)
        con.wait(2)
        con.type('s', 0.5)                          # save
        con.quiet(4)
        con.wait(3)
        con.send('\r')                             # OK
        con.quiet(3)
        con.type('q', 0.5)
        con.expect(rb'# $', 90)
        con.wait(2)
        con.run('cat /etc/decnet')
        con.run('grep -n dnetd /etc/rc')

        con.scene(2)
        con.run('modload /lib/xu.mod && dnetd && netd', 60, 2)
        con.wait(16)                                # the router's hellos
        con.run('ncp show executor', 30)
        con.run('loop cppnod count 5 length 300', 60)
        con.run('dndir cppnod::', 60)
        con.run('dntype cppnod::README.TXT', 60)
        con.run("mount 'CPPNOD::' /mnt; ls -l /mnt", 90)
        con.run('grep 152 /mnt/nodes.txt', 90)
        con.run('cp /etc/motd /mnt/games; ls -l /mnt/games; umount /mnt', 90)
        con.send('sethost cppnod\r')
        con.expect(rb'> ', 60)
        con.wait(1.5)
        con.type('hello from the PDP-11'); con.send('\r')
        con.expect(rb'characters.*\r*\n(?s:.*)> ', 60)
        con.wait(2)
        con.type('bye'); con.send('\r')
        con.expect(rb'(?s)Goodbye.*# $', 60)
        con.wait(2.5)
        con.send('halt\r')
        con.expect(rb'halted', 60)
        con.wait(1)
    finally:
        con.close()
        rt.terminate()


def main_part(simh, tmp, disk, port, ev, marks):
    con = Rec(simh, S.ini(tmp, disk, 'attach xu nat:'), ev, marks)
    try:
        con.scene(3)
        con.login()
        con.run('grep -n modload /etc/rc', 20)      # config wrote it: the driver is loaded at boot
        con.run('netd', 60, 3)
        con.run('ifconfig', 30)
        con.run('ping -c 3 10.0.2.2', 40)

        con.scene(4)
        con.run(f'echo "http://10.0.2.2:{port}/ host" > /etc/pkg/sources.list.d/laptop.list', 20)
        con.run('pkg update', 120)
        con.run('pkg install pascal', 300)
        con.run('pkg list', 30)

        con.scene(5)
        con.run('cat /usr/examples/pascal/primes.p | head -n 14', 20)
        con.run('pix /usr/examples/pascal/records.p', 240, 3)
        con.run('pix /usr/examples/pascal/primes.p | tail -n 6', 240, 3)

        con.scene(6)
        bbs_scene(con)

        con.scene(7)
        con.run('sysinfo')
        con.run('mem')
        con.run('df')
        con.run('ps')

        con.scene(8)
        con.run('ls /bin | wc')
        con.run('grep root /etc/passwd | cut -d: -f1,6')
        con.run('for n in 1 2 3; do echo "$n squared is $(expr $n \\* $n)"; done')
        con.run('ls /bin | cut -c1 | uniq -c | sort -rn | head -n 5')

        con.scene(9)
        con.run("echo '#include <stdio.h>' > hello.c")
        con.run("echo 'main() { printf(\"Hello from a PDP-11/70\\n\"); return 0; }' >> hello.c")
        con.run('cat hello.c')
        con.run('cc hello.c -o hello', 120)
        con.run('./hello')

        con.scene(10)
        con.run('mkdir mk; cp /usr/examples/make/* mk; cd mk; ls', 30)
        con.run('make', 180, 3)
        con.run('make', 60)
        con.run('cd ..')

        con.scene(11)
        con.send('edit hello.c\r')
        con.wait(4)
        con.type('\x1b[B\x1b[C\x1b[C', 0.5)
        con.wait(3)
        con.send('\x18')
        con.expect(rb'# $')
        con.wait(1.5)

        con.scene(12)
        con.read()
        con.send('basic\r')
        con.expect(rb'Ready', 60)
        con.wait(1.5)
        for line in ('10 FOR I% = 1% TO 5%', '20 PRINT I%, I%*I%', '30 NEXT I%', 'RUN'):
            con.type(line); con.send('\r'); con.wait(1.5)
        con.quiet(2, 60)
        con.wait(3)
        con.type('BYE'); con.send('\r')
        con.expect(rb'# $', 30)
        con.wait(1.5)

        con.send('halt\r')
        con.expect(rb'halted', 60)
        con.wait(1)
        con.scene(-1)
    finally:
        con.close()


def compress(ev, marks):
    """Map real times to video times: no wait longer than GAP, then SPEED times faster."""
    pts = sorted({0.0, *[t for t, _ in ev], *[t for t, _ in marks]})
    out, tt, prev = {}, 0.0, 0.0
    for t in pts:
        tt += min(t - prev, GAP)
        prev = t
        out[t] = tt / SPEED
    return out


class Frames:
    def __init__(self):
        self.font = ImageFont.truetype(S.FONT, FS)
        self.bold = ImageFont.truetype(S.BOLD, FS)
        self.big = ImageFont.truetype(S.BOLD, 22)
        self.small = ImageFont.truetype(S.FONT, 15)
        self.tx, self.ty = 24, 74
        self.static = self.base()

    def base(self):
        im = Image.new('RGB', (W, H), BG)
        d = ImageDraw.Draw(im)
        d.text((24, 18), 'pdp11_os', font=self.big, fill=S.CMD)
        d.text((150, 22), 'a Unix-like OS for the PDP-11, running on simh (11/70)', font=self.small, fill=S.TITLE_FG)
        return im

    def draw(self, scr, scene):
        im = self.static.copy()
        d = ImageDraw.Draw(im)
        tw, th = 80 * CW + 32, 24 * LH + 32 + 30
        d.rectangle([self.tx, self.ty, self.tx + tw, self.ty + th], fill=S.BG)
        d.rectangle([self.tx, self.ty, self.tx + tw, self.ty + 30], fill=S.TITLE_BG)
        for i, col in enumerate(((237, 106, 94), (245, 191, 79), (98, 197, 84))):
            d.ellipse([self.tx + 12 + i * 20, self.ty + 9, self.tx + 24 + i * 20, self.ty + 21], fill=col)
        title = 'console'
        d.text((self.tx + (tw - self.small.getlength(title)) / 2, self.ty + 7), title, font=self.small, fill=S.TITLE_FG)
        ox, oy = self.tx + 16, self.ty + 30 + 16
        for i in range(24):
            row = ''.join(scr.lines[i])
            for j, ch in enumerate(row):
                a = scr.at[i][j]
                fg, bg, b = a or (7, 0, 0)
                x, y = ox + j * CW, oy + i * LH
                if bg:
                    d.rectangle([x, y, x + CW - 1, y + LH - 1], fill=S.ANSI[bg])
                if ch != ' ':
                    d.text((x, y), ch, font=self.bold if b else self.font, fill=(S.BRIGHT if b else S.ANSI)[fg])
        if scr.r < 24:
            x, y = ox + min(scr.c, 79) * CW, oy + scr.r * LH
            d.rectangle([x, y + 2, x + CW - 1, y + LH - 3], fill=S.FG)
            ch = scr.lines[scr.r][min(scr.c, 79)]
            if ch != ' ':
                d.text((x, y), ch, font=self.font, fill=S.BG)
        px = self.tx + tw + 24
        d.text((px, self.ty), 'Features', font=self.big, fill=S.TITLE_FG)
        for i, f in enumerate(FEATURES):
            y = self.ty + 42 + i * 36
            on = i == scene
            if on:
                d.rounded_rectangle([px - 8, y - 6, W - 20, y + 26], 6, fill=PANEL, outline=S.CMD)
            d.text((px + 4, y), ('> ' if on else '  ') + f, font=self.bold if on else self.font,
                   fill=S.CMD if on else (130, 138, 150))
        return im


def render(ev0, marks0, out):
    t = compress(ev0, marks0)
    ev = [(t[a], d) for a, d in ev0]
    marks = [(t[a], n) for a, n in marks0]
    end = ev[-1][0] + 1.5
    fr = Frames()
    scr = S.Screen(scroll=False, color=True)
    ff = subprocess.Popen(['ffmpeg', '-y', '-loglevel', 'error', '-f', 'rawvideo', '-pix_fmt', 'rgb24',
                           '-s', f'{W}x{H}', '-r', str(FPS), '-i', '-', '-c:v', 'libx264',
                           '-pix_fmt', 'yuv420p', '-crf', '20', '-movflags', '+faststart', out],
                          stdin=subprocess.PIPE)
    i = m = 0
    scene, last, raw = 0, None, b''
    n = int(end * FPS)
    for k in range(n):
        now = k / FPS
        dirty = False
        while i < len(ev) and ev[i][0] <= now:
            scr.feed(ev[i][1])
            i += 1
            dirty = True
        while m < len(marks) and marks[m][0] <= now:
            scene = marks[m][1]
            m += 1
            dirty = True
        if dirty or last is None:
            raw = fr.draw(scr, scene if scene >= 0 else -1).tobytes()
            last = 1
        ff.stdin.write(raw)
    ff.stdin.close()
    ff.wait()
    print(f'wrote {out}: {n / FPS:.0f} s')


def main():
    args = [a for a in sys.argv[1:]]
    simh = next((a for a in args if a.endswith('pdp11')), None) or S.simh_path()
    out = next((a for a in args if a.endswith('.mp4')), os.path.join(ROOT, 'build', 'pdp11os-demo.mp4'))
    tmp = tempfile.mkdtemp(prefix='pdp11video-')
    srv = None
    try:
        disk = os.path.join(tmp, 'disk.img')
        subprocess.check_call(['cp', '--sparse=always', os.path.join(ROOT, 'build', 'disk.img'), disk])
        port = S.free_port()
        h = functools.partial(http.server.SimpleHTTPRequestHandler, directory=os.path.join(ROOT, 'build', 'pkg'))
        h.log_message = lambda *a: None
        srv = http.server.ThreadingHTTPServer(('0.0.0.0', port), h)
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        ev, marks = [], []
        decnet_part(simh, tmp, disk, ev, marks)
        main_part(simh, tmp, disk, port, ev, marks)
        import pickle
        pickle.dump((ev, marks), open(out + '.log', 'wb'))
        render(ev, marks, out)
    finally:
        if srv:
            srv.shutdown()
        shutil.rmtree(tmp)


if __name__ == '__main__':
    main()
