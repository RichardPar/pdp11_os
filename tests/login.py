#!/usr/bin/env python3
"""Boot a copy of build/disk.img in simh; log in on the console and several
DZ11 lines at once; exercise the system; halt; check the filesystem."""
import os, pty, re, select, shutil, socket, struct, subprocess, sys, tempfile, time

simh = os.path.abspath(sys.argv[1])
verbose = '-v' in sys.argv
tmp = tempfile.mkdtemp(prefix='pdp11os-')

def crc32c(crc, data):
    """As ext4 and jbd2 use it: not inverted at the end."""
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = crc >> 1 ^ 0x82F63B78 if crc & 1 else crc >> 1
    return crc
disk = f'{tmp}/disk.img'
rl01 = '--rl01root' in sys.argv
raroot = '--raroot' in sys.argv
rlroot = rl01 or raroot or '--rlroot' in sys.argv or '--rlboot3' in sys.argv
built = 'build/big.img' if '--big' in sys.argv else 'build/raroot.img' if raroot else 'build/rl01root.img' if rl01 else 'build/rlroot.img' if rlroot else 'build/disk.img'
subprocess.run(['cp', '--sparse=always', built, disk], check=True)
with socket.socket() as s:
    s.bind(('127.0.0.1', 0))
    port = s.getsockname()[1]
with socket.socket() as s:
    s.bind(('127.0.0.1', 0))
    klport = s.getsockname()[1]
kl, both = '--kl' in sys.argv, '--both' in sys.argv
ini = open('sim/pdp2011.ini' if kl else 'sim/raboot.ini' if raroot else 'sim/rl01boot.ini' if rl01 else 'sim/rlboot.ini' if rlroot else 'sim/boot.ini').read().replace('run/disk.img', disk).replace('run/rlroot.img', disk).replace('run/raroot.img', disk).replace('run/rl01root.img', disk).replace(':2311', f':{port}')
if both:                # add the KL11s to the DZ11 configuration
    kls = open('sim/pdp2011.ini').read().split('set dz disabled\n')[1].split('boot')[0]
    ini = ini.replace('boot rp0', kls + 'boot rp0')
ini = ini.replace(':2312', f':{klport}')
if '--nofpu' in sys.argv:     # not every machine has an FP11
    ini = ini.replace('set cpu idle', 'set cpu idle\nset cpu nofpp')
if '--rlboot3' in sys.argv:   # drive 3, with a blank RL01 in drive 0
    with open(f'{tmp}/rl0.img', 'wb') as f:
        f.truncate(5242880)
    ini = re.sub(r'\brl0\b', 'rl3', ini).replace('boot rl3', f'set rl0 rl01\nattach rl0 {tmp}/rl0.img\nboot rl3')
if '--rl' in sys.argv:
    for n, size in ((0, 10485760), (1, 5242880), (2, 10485760), (9, 10485760)):
        with open(f'{tmp}/rl{n}.img', 'wb') as f:
            f.truncate(size)
    ini = ini.replace('boot rp0', f'''set rl enabled
set rl0 rl02
set rl1 rl01
set rl2 rl02
attach rl0 {tmp}/rl0.img
attach rl1 {tmp}/rl1.img
attach rl2 {tmp}/rl2.img
set rl2 locked
boot rp0''')
if '--net' in sys.argv:       # a DELUA, joined to a UDP socket here if simh has Ethernet
    open(f'{tmp}/v.ini', 'w').write('show version\nquit\n')
    v = subprocess.run([simh, f'{tmp}/v.ini'], capture_output=True, text=True, stdin=subprocess.DEVNULL).stdout
    wire = 'no Ethernet' not in v
    xu = 'set xu enabled\nset xu mac=08:00:2B:01:02:03\n'
    if wire:
        net = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        net.bind(('127.0.0.1', 0))
        net.settimeout(20)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
            u.bind(('127.0.0.1', 0))
            xuport = u.getsockname()[1]
        xu += f'attach xu udp:{xuport}:127.0.0.1:{net.getsockname()[1]}\n'
    nonet = ini
    if '--nat' in sys.argv:
        with socket.socket() as u:
            u.bind(('127.0.0.1', 0))
            telport = u.getsockname()[1]
        ports = []
        for i in range(2):
            with socket.socket() as u:
                u.bind(('127.0.0.1', 0))
                ports.append(u.getsockname()[1])
        webport, web2port = ports
        xu = re.sub(r'attach xu .*', f'attach xu nat:tcp={telport}:10.0.2.15:23,tcp={webport}:10.0.2.15:80,tcp={web2port}:10.0.2.15:8080', xu)
        if '--ftp' in sys.argv:     # ftpd's passive ports have the same numbers outside
            for ftpd0 in range(20000 + os.getpid() % 10000, 60000, 4):
                try:
                    for i in range(4):
                        with socket.socket() as u:
                            u.bind(('127.0.0.1', ftpd0 + i))
                    break
                except OSError:
                    pass
            xu = xu.replace(':10.0.2.15:8080', ':10.0.2.15:21' + ''.join(f',tcp={ftpd0 + i}:10.0.2.15:{ftpd0 + i}' for i in range(4)))
    ini = re.sub(r'(?m)^boot ', xu + 'boot ', ini)
    if '--q22' in sys.argv:   # the Q-bus card, which simh fits unless told not to
        ini = ini.replace(' xu ', ' xq ')
        nonet = re.sub(r'(?m)^boot ', 'set xq disabled\nboot ', nonet)
if rlroot and not rl01 and '--rlboot3' not in sys.argv and '--upgrade' not in sys.argv:    # an RP06 as unit 0 beside the RL root
    ini = ini.replace('set rp disabled', f'set rp enabled\nset rp0 rp06\nattach -n rp0 {tmp}/rp0.dsk')
if '--rp' in sys.argv:        # more RP06 drives on the RH70: two packs, an empty drive
    ini = ini.replace('boot rp0', f'set rp1 rp06\nattach -n rp1 {tmp}/rp1.dsk\nset rp2 rp06\nattach -n rp2 {tmp}/rp2.dsk\nset rp3 rp04\nboot rp0')
if '--ra' in sys.argv:        # MSCP drives: an RA81, an RA92 (bigger than a Sabre 850), a locked RD54, an empty unit
    ini = ini.replace('boot rp0', f'set rq enabled\nset rq {"rqdx3" if "--q22" in sys.argv else "uda50"}\nset rq0 ra81\nattach -n rq0 {tmp}/ra0.dsk\nset rq1 ra92\nattach -n rq1 {tmp}/ra1.dsk\nset rq2 rd54\nattach -n rq2 {tmp}/ra2.dsk\nset rq2 locked\nset rq3 ra81\nboot rp0')
if '--tcp' in sys.argv:       # it times retransmission; simh's idling stalls the clock
    ini = ini.replace('set cpu idle', 'set cpu noidle')
if '--clk50' in sys.argv:     # with --decnet: 50 Hz mains, which dnetd is to find
    ini = ini.replace('set cpu idle', 'set cpu idle\nset clk 50hz')
if '--grow' in sys.argv:      # the RA81-sized image on an RA92: init's resizefs grows it
    ini = ini.replace('set rq0 ra81', 'set rq0 ra92')
if '--q22' in sys.argv:       # a Q-bus machine: no Unibus map, no size register, an RQDX3
    ini = ini.replace('set cpu 11/70', 'set cpu 11/73')
    ini = ini.replace('set rq uda50', 'set rq rqdx3')
if '--part' in sys.argv:      # the root disk divided: 10 MB for the system, ext3 after; ext4 RL02s
    import random
    tree = f'{tmp}/tree'
    os.makedirs(f'{tree}/sub')
    open(f'{tree}/hello.txt', 'w').write('hello from ext3\n')
    open(f'{tree}/a very long file name.txt', 'w').write('long one\n')
    open(f'{tree}/a very long file name.c', 'w').write('long two\n')
    open(f'{tree}/{"n" * 196}.txt', 'w').write('two hundred\n')     # the longest a line here takes
    open(f'{tree}/sub/nested.txt', 'w').write('nested\n')
    open(f'{tree}/journal.txt', 'w').write('before\n')          # the journal's, below
    open(f'{tree}/revoked.txt', 'w').write('kept\n')
    open(f'{tree}/orphan.bin', 'wb').write(bytes(5000))
    rnd = random.Random(7)
    bigdata = bytes(rnd.getrandbits(8) for _ in range(300000))   # double indirect, 1 KB blocks
    open(f'{tree}/big.bin', 'wb').write(bigdata)
    os.symlink('hello.txt', f'{tree}/link')
    os.mkfifo(f'{tree}/fifo')
    subprocess.run([sys.executable, 'tools/part.py', disk, '10', '--ext4' if '--p2ext4' in sys.argv else '--ext3', tree],
                   check=True, capture_output=True)    # --p2ext4: for --speed, ext4 there too
    e4 = f'{tmp}/e4'                      # ext4 as mke2fs makes it: extents, 64-bit, checksums
    os.makedirs(e4)
    open(f'{e4}/hello.txt', 'w').write('hello from ext4\n')
    open(f'{e4}/big.bin', 'wb').write(bigdata)                  # one extent, in the inode
    fragdata = bytearray(199 * 4096 + 1024)                       # 200 extents: an index node
    with open(f'{e4}/frag.bin', 'wb') as f:
        for i in range(200):
            piece = bytes(rnd.getrandbits(8) for _ in range(1024))
            fragdata[i * 4096:i * 4096 + 1024] = piece
            f.seek(i * 4096)
            f.write(piece)
    fragdata = bytes(fragdata)
    os.makedirs(f'{e4}/many')
    for i in range(120):                                          # a directory of 4 blocks, indexed below
        open(f'{e4}/many/name{i}', 'w').write(f'file {i}\n')
    # The RA82: ext4 of 1 KB blocks, 75 groups of 16 inodes each, so that
    # what is made here goes in groups mke2fs left with no bitmaps yet.
    with open(f'{tmp}/ra0.img', 'wb') as f:
        f.truncate(1216665 * 512)
    subprocess.run(['/usr/sbin/mke2fs', '-q', '-F', '-t', 'ext4', '-b', '1024', '-N', '1200', '-d', e4, f'{tmp}/ra0.img'], check=True)
    subprocess.run(['/usr/sbin/e2fsck', '-fyD', f'{tmp}/ra0.img'], capture_output=True)    # many/ gets an htree
    def uninit(img):
        """The groups whose bitmaps mke2fs left to be made, and which."""
        out = subprocess.run(['/usr/sbin/dumpe2fs', img], capture_output=True, text=True).stdout
        return {int(g): f for g, f in re.findall(r'^Group (\d+):.*\[([^]]*)\]', out, re.M)}
    uninit_before = uninit(f'{tmp}/ra0.img')
    e4small = f'{tmp}/e4s'
    os.makedirs(e4small)
    open(f'{e4small}/hello.txt', 'w').write('hello from 4 KB blocks\n')
    for n, opts in ((0, ['-b', '4096', '-d', e4small]), (1, ['-b', '1024', '-O', 'inline_data'])):
        with open(f'{tmp}/rl{n}.img', 'wb') as f:
            f.truncate(10485760)
        subprocess.run(['/usr/sbin/mke2fs', '-q', '-F', '-t', 'ext4', *opts, f'{tmp}/rl{n}.img', '10000' if n else '2500'], check=True)
    # Left as by a system that stopped: transactions in the journal, one of
    # them revoked and one not committed, and a file on the orphan list.
    def debugfs(img, *cmds):
        return subprocess.run(['/usr/sbin/debugfs', '-w', '-f', '-', img], input='\n'.join(cmds) + '\n',
                              capture_output=True, text=True, check=True).stdout
    def block(name, text):
        open(f'{tmp}/{name}.blk', 'wb').write(text.ljust(1024, b'\0'))
        return f'{tmp}/{name}.blk'
    def bmap(img, f):
        return int(subprocess.run(['/usr/sbin/debugfs', '-R', f'bmap {f} 0', img], capture_output=True, text=True).stdout)
    p2img = f'{disk}?offset={20480 * 512}'
    jb, rb = bmap(p2img, 'journal.txt'), bmap(p2img, 'revoked.txt')
    oino = int(re.search(r'Inode: (\d+)', subprocess.run(['/usr/sbin/debugfs', '-R', 'stat orphan.bin', p2img],
                                                         capture_output=True, text=True).stdout).group(1))
    debugfs(p2img, 'jo', f'jw -b {jb} {block("after", b"after!\n")}', f'jw -b {rb} {block("gone", b"GONE\n")}',
            f'jw -r {rb}', f'jw -c -b {jb} {block("never", b"never!\n")}', 'jc',
            'unlink orphan.bin', f'sif <{oino}> links_count 0', f'ssv last_orphan {oino}')
    def journal_v3(img):              # as Linux keeps an ext4 one: crc32c on its blocks
        o = int(subprocess.run(['/usr/sbin/debugfs', '-R', 'bmap <8> 0', img], capture_output=True, text=True).stdout) * 1024
        with open(img, 'r+b') as f:
            f.seek(o)
            j = bytearray(f.read(1024))
            j[40:44] = struct.pack('>I', struct.unpack('>I', j[40:44])[0] | 0x10)
            j[0x50] = 4
            j[0xfc:0x100] = struct.pack('>I', crc32c(0xffffffff, bytes(j[:0xfc]) + bytes(4) + bytes(j[0x100:])))
            f.seek(o)
            f.write(j)
    ra0 = f'{tmp}/ra0.img'
    journal_v3(ra0)
    debugfs(ra0, 'jo', f'jw -b {bmap(ra0, "hello.txt")} {block("h4", b"HELLO FROM EXT4\n")}', 'jc',
            'write /dev/null pre', 'fallocate pre 0 39')          # 40 blocks, unwritten
    ini = ini.replace('boot rp0', f'set rl enabled\nset rl0 rl02\nset rl1 rl02\nattach rl0 {tmp}/rl0.img\n'
                                  f'attach rl1 {tmp}/rl1.img\nset rq enabled\nset rq uda50\nset rq0 ra82\n'
                                  f'attach rq0 {ra0}\nboot rp0')
if '--rplog' in sys.argv:     # every RP06 transfer, for --writes
    ini = ini.replace('boot rp0', f'set debug {tmp}/../rp.log\nset rp debug=REQ\nboot rp0')
# Disks in simh's own format, as sim/*.ini attach them: a plain image too, but
# RAW (the default for one) opens it O_DSYNC, a host disk write per block,
# 5 s a MB.  --raw for that, to measure.
if '--raw' in sys.argv:
    ini = re.sub(r'(?m)^attach (-n )?-f (r[plqk]\d) SIMH ', r'attach \1\2 ', ini)
else:
    ini = re.sub(r'(?m)^attach (-n )?(r[plqk]\d) ', lambda m: f'attach {m.group(1) or ""}-f {m.group(2)} SIMH ', ini)
if '--noidle' in sys.argv:    # simh not sleeping while the machine waits: for timing
    ini = ini.replace('set cpu idle\n', 'set cpu noidle\n')
if '--rh11' in sys.argv:      # an 11/84: Unibus, its RP06 behind an RH11
    ini = ini.replace('set cpu 11/70', 'set cpu 11/84')
ini = 'set on\non sigterm exit\n' + ini     # see Simh
open(f'{tmp}/boot.ini', 'w').write(ini)
sim = None
passed = 0

def card(s):
    """On the Q-bus the Ethernet card, and so its driver, are others."""
    if s is None or '--q22' not in sys.argv:
        return s
    for a, b in (('xu.mod', 'xq.mod'), ('xu:', 'xq:'), ('driver xu', 'driver xq'), ('DELUA', 'DELQA'), ('PDP-11/70', 'PDP-11/73')):
        s = s.replace(a, b)
    return s

class Screen:
    """What a terminal shows after the bytes a program wrote with cursor addressing, as a
    full-screen program such as bbsadm draws, redrawing only what changed."""
    def __init__(self, w=80, h=25):
        self.w, self.h = w, h
        self.clear()
    def clear(self):
        self.g = [[' '] * self.w for _ in range(self.h)]
        self.r = self.c = 0
        self.pend = ''
    def feed(self, t):
        t, self.pend, i = self.pend + t, '', 0
        while i < len(t):
            ch = t[i]
            if ch == '\x1b':
                m = re.match(r'\x1b\[([0-9;?]*)([A-Za-z])', t[i:])
                if m:
                    a = [int(x) if x.isdigit() else 0 for x in m.group(1).replace('?', '').split(';')] or [0]
                    f, n = m.group(2), (a[0] or 1)
                    i += m.end()
                    if f in 'Hf':
                        self.r = min(self.h - 1, (a[0] or 1) - 1)
                        self.c = min(self.w - 1, ((a[1] if len(a) > 1 else 0) or 1) - 1)
                    elif f == 'A': self.r = max(0, self.r - n)
                    elif f == 'B': self.r = min(self.h - 1, self.r + n)
                    elif f == 'C': self.c = min(self.w - 1, self.c + n)
                    elif f == 'D': self.c = max(0, self.c - n)
                    elif f == 'G': self.c = min(self.w - 1, n - 1)
                    elif f == 'K':
                        for x in range(self.c if a[0] == 0 else 0, self.w if a[0] != 1 else self.c + 1):
                            self.g[self.r][x] = ' '
                    elif f == 'X':
                        for x in range(self.c, min(self.w, self.c + n)):
                            self.g[self.r][x] = ' '
                    elif f == 'J' and a[0] == 2:
                        self.clear()
                    continue
                if len(t) - i < 24 and not re.match(r'\x1b[()][0-9A-B]', t[i:]) and re.fullmatch(r'\x1b(\[[0-9;?]*)?', t[i:]):
                    self.pend = t[i:]       # cut off by the end of what was read: the rest is to come
                    return
                m = re.match(r'\x1b[()][0-9A-B]', t[i:])
                i += m.end() if m else 2
                continue
            i += 1
            if ch == '\r': self.c = 0
            elif ch == '\n': self.r = min(self.h - 1, self.r + 1)
            elif ch >= ' ' and self.c < self.w:
                self.g[self.r][self.c] = ch
                self.c += 1
    def text(self):
        return '\n'.join(''.join(r).rstrip() for r in self.g).rstrip()

class Line:
    def __init__(self, name):
        self.name, self.buf, self.log = name, b'', b''
        self.scr = Screen()
    def expect(self, pat, timeout=30):
        end = time.time() + timeout
        while True:
            m = re.search(pat, self.buf)
            if m:
                self.buf = self.buf[m.end():]
                return m
            if time.time() > end:
                raise AssertionError(f'{self.name}: no {pat!r}; got ...{self.buf[-600:]!r}')
            d = self.recv()
            if verbose and d:
                print(self.name, d)
            self.buf += d
            self.scr.feed(d.decode('latin1'))
            time.sleep(0.01)
    def sexpect(self, pat, timeout=30):
        """Wait until the screen, as a terminal shows it, has pat (a regex, . taking a newline too)."""
        end = time.time() + timeout
        while True:
            t = self.scr.text()
            m = re.search(pat, t, re.S)
            if m:
                return m
            if time.time() > end:
                raise AssertionError(f'{self.name}: no {pat!r} on the screen:\n{t}')
            d = self.recv()
            self.buf += d
            self.scr.feed(d.decode('latin1'))
            time.sleep(0.01)
    def cmd(self, c, pat=None, timeout=60):
        """Run a command; return its output up to the next prompt."""
        c, pat = card(c), card(pat)
        self.send(c + '\r')
        self.expect(re.escape(c.encode()) + rb'\r*\n')
        out = self.expect(rb'(?s)(.*?)(?:^|(?<=\n))[$#] $', timeout).group(1).decode()
        if pat is not None:
            check(f'{self.name}: {c}', re.search(pat, out), out)
        return out
    def login(self, user, pw):
        self.expect(rb'login: ')
        self.send(user + '\r')
        self.expect(rb'Password: ')
        self.send(pw + '\r')

class Simh(subprocess.Popen):
    """simh, stopped by SIGTERM: a disk in SIMH format is written through a
    stdio buffer, flushed only when simh stops, and a SIGKILL loses the last
    block written (the system's halt leaves simh running).  The ini's ON
    SIGTERM makes it exit then, its files closed."""
    def kill(self):
        if self.poll() is None:
            self.terminate()
            try:
                self.wait(10)
            except subprocess.TimeoutExpired:
                super().kill()

class Console(Line):
    def __init__(self):
        super().__init__('console')
        self.fd, slave = pty.openpty()  # simh wants a terminal for console input
        self.p = Simh([simh, f'{tmp}/boot.ini'], stdin=slave, stdout=slave,
                      stderr=slave, start_new_session=True)
        os.close(slave)
        os.set_blocking(self.fd, False)
    def recv(self):
        try:
            return os.read(self.fd, 4096)
        except OSError:                 # nothing yet, or simh has gone
            return b''
    def send(self, s):
        os.write(self.fd, s.encode())

class Tel(Line):
    def __init__(self, name, port=port):
        super().__init__(name)
        self.s = socket.create_connection(('127.0.0.1', port))
        self.s.setblocking(False)
        self.raw = b''
    def recv(self):
        try:
            self.raw += self.s.recv(4096)
        except BlockingIOError:
            pass
        # strip telnet IAC WILL/WONT/DO/DONT x
        d = re.sub(rb'\xff[\xfb-\xfe].', b'', self.raw, flags=re.S)
        i = d.find(b'\xff')
        self.raw = d[i:] if i >= 0 else b''
        return (d[:i] if i >= 0 else d).replace(b'\0', b'')
    def send(self, s):
        self.s.sendall(s.encode())
    def close(self):
        self.s.close()

def check(what, ok, detail=''):
    global passed
    if not ok:
        raise AssertionError(f'{what}: {detail!r}')
    passed += 1
    print('ok  ', what)

def editing(l, end=True):
    """The shell's line editing and history, as keys typed on line l."""
    def t(keys, pat):
        l.buf = b''
        l.send(keys)
        l.expect(pat.encode(), 15)
    t('echo hellx\x7fo\r', r'\nhello\r*\n[$#] $')
    t('echo ac\x1b[Db\r', r'\nabc\r*\n[$#] $')
    t('echo xqyz\x1b[D\x1b[D\x1b[D\x1b[3~\r', r'\nxyz\r*\n[$#] $')
    t('echo one\r', r'\none\r*\n[$#] $')
    t('echo two\r', r'\ntwo\r*\n[$#] $')
    t('\x1b[A\x1b[A\r', r'\none\r*\n[$#] $')
    t('\x1b[A\x1b[A\x1b[B\x1b[B\x1b[Becho down\r', r'\ndown\r*\n[$#] $')
    t('junk\x15echo ok\r', r'\nok\r*\n[$#] $')
    t('junk\x03', r'junk\^C\r\n[$#] $')
    if end:                         # on simh's console, ^E stops simh
        t('cho xz\x01e\x05\x1b[Dy\r', r'\nxyz\r*\n[$#] $')
    t('ec\thi\r', r'echo hi\r*\nhi\r*\n[$#] $')                      # Tab completes
    t('ls /et\tpas\t\r', r'ls /etc/passwd \r*\n/etc/passwd\r*\n[$#] $')
    t('ex\t\x15', r'exec +exit +export +expr *\r*\n[$#] ex')            # or lists
    t('\x15zzq\t\x15', r'zzq\x07')
    t('cat\r', r'cat\r*\n')
    t('typed to cat\x7f\x7fat\r\x04', r'\ntyped to cat\r*\n[$#] $')
    check(f'{l.name}: line editing and history', True)

def fractals(con):
    """xfract's two arithmetics, and the FP11 shared between processes."""
    def sums(out):
        return dict(re.findall(r'(\w+ \w+) sum (\d+)', out))
    fixed = sums(con.cmd('xfract -c -i; xfract -c -i -j', timeout=120))
    check('xfract in fixed point', len(fixed) == 2, fixed)
    if '--nofpu' in sys.argv:
        con.cmd('xfract -c -f', 'no FP11')
        con.cmd('xfract -c', r'mandelbrot fixed sum')
        check('without an FP11 xfract keeps to fixed point', True)
        return
    alone = sums(con.cmd('xfract -c -f; xfract -c -f -j', timeout=120))
    close = len(alone) == 2 and all(abs(int(alone[k.replace('fixed', 'fp11')]) - int(v)) <= int(v) / 100
                                    for k, v in fixed.items())
    check('xfract agrees in both arithmetics', close, (fixed, alone))
    both = sums(con.cmd('xfract -c -f 30 > /tmp/m & xfract -c -f -j 30; wait; cat /tmp/m; rm /tmp/m', timeout=300))
    check('two processes use the FP11 at once', both == alone, (alone, both))


def scripts(con):
    """#! in the kernel's exec."""
    con.cmd("cd /tmp; echo '#!/bin/sh' > u; echo 'echo n=$# 0=$0 2=$2' >> u; chmod 755 u", '^$')
    con.cmd("./u one 'two three'", r'^n=2 0=./u 2=two three')
    con.cmd("echo '#!  /bin/echo   an arg  ' > e; chmod 755 e; ./e x y", r'^an arg ./e x y')
    con.cmd("echo '#!/no/such' > v; chmod 755 v; ./v", 'no such')
    con.cmd("echo '#!/bin/basic' > b; echo '10 PRINT 6*7' >> b; chmod 755 b; ./b", r'^ 42 ')
    con.cmd('rm u e v b; cd', '^$')


def basic(con):
    """The BASIC interpreter, with the FP11 and with the software routines."""
    con.cmd('basic /lib/basic/check.bas', '^all checks passed', 120)
    con.cmd('basic -s /lib/basic/check.bas', '^all checks passed', 120)
    con.cmd('basic /lib/basic/plus.bas', '^all checks passed', 120)      # the BASIC-PLUS words and forms
    con.cmd('basic -s /lib/basic/plus.bas', '^all checks passed', 120)
    a = con.cmd('basic /lib/basic/values.bas', None, 120)
    b = con.cmd('basic -s /lib/basic/values.bas', None, 120)
    check('basic gives the same values in both arithmetics', len(a.split()) == 360 and a == b, (a[-300:], b[-300:]))
    def t(keys, pat):
        con.buf = b''
        con.send(keys)
        con.expect(pat.encode(), 30)
    ready = r'Ready\r*\n\r*\n'
    t('basic\r', ready)
    t('10 N=N+1 : GOTO 10\rRUN\r', r'RUN\r*\n')
    time.sleep(1)
    t('\x03', r'Stop at line 10(?s:.*)' + ready)
    t('PRINT N>0\r', r'\n-1 (?s:.*)' + ready)
    t('SAVE /tmp/t\r', ready)
    t('NEW\r', ready)
    t('OLD /tmp/t\r', ready)
    t('LIST\r', r'\n10 N=N\+1 : GOTO 10\r(?s:.*)' + ready)
    t('BYE\r', r'# $')
    con.cmd('rm /tmp/t.bas /tmp/check.dat /tmp/check.rec', '^$')
    for g, banner in (('hamurabi', 'Hamurabi: you rule'), ('lander', 'Lunar lander'), ('bagels', 'three digit number'),
                      ('nim', 'Three piles'), ('trek', 'Sector 8 x 8')):
        con.cmd(f'echo | basic /lib/basic/{g}.bas', banner)
    check('basic stops at ^C, saves and loads', True)


def cc(con):
    """The native C compiler: a self-checking program, plain and optimised."""
    for flags in ('', '-O '):
        con.cmd(f'cc {flags}-o /tmp/cck /usr/examples/check.c && /tmp/cck',
                '^96 checks, 0 wrong', 300)
    con.cmd('rm /tmp/cck', '^$')
    # ndbm in libc and the old dbm calls in -ldbm, called from this compiler
    con.cmd('cc -o /tmp/dbm /usr/examples/dbm.c -ldbm && /tmp/dbm && ls /tmp/dbmx.*',
            r'^\d+ checks, 0 wrong\r*\n/tmp/dbmx\.dir\r*\n/tmp/dbmx\.pag', 300)
    con.cmd('rm /tmp/dbm /tmp/dbmx.dir /tmp/dbmx.pag', '^$')
    # overlays from this compiler: calls both ways between two of them
    con.cmd('cd /tmp && cp /usr/examples/ov*.c . && cc -o ov ovmain.c -Z ova.c -Z ovb.c -Y && ./ov; cd',
            r'^a1\(3\) 14, b1\(4\) 43, via a pointer 7, al\(7\) 700518\r*\n', 300)
    # magic 0431, an overlaid program: bytes 031, 001
    con.cmd("dd if=/tmp/ov bs=2 count=1 | tr '\\031\\001' 'OV'; echo; "
            'cd /tmp; rm ov ovmain.c ova.c ovb.c ovmain.o ova.o ovb.o; cd', r'(?m)^OV\r*$')
    overlays(con)
    make(con)

def make(con):
    """2.11BSD's make: a program built from the example, rebuilt when a header is newer, not when nothing is."""
    con.cmd('mkdir /tmp/mk && cp /usr/examples/make/* /tmp/mk && cd /tmp/mk && make && ./prog',
            r'(?s)cc -O -c main\.c.*cc -O -c twice\.c.*cc -o prog main\.o twice\.o.*built by make: 42', 300)
    con.cmd('make prog', r"`prog' is up to date")
    con.cmd('sleep 2; echo >> msg.h; make -n prog', r'^cc -O -c main\.c\r*\ncc -o prog main\.o twice\.o\r*\n$')
    con.cmd('make MAKE=x -s clean; ls', r'^Makefile\r*\nmain\.c\r*\nmsg\.h\r*\ntwice\.c')
    con.cmd('make nosuch', r"Don't know how to make nosuch")
    con.cmd('cd; rm -r /tmp/mk', '^$')

def overlays(con):
    """ovtest: 113 KB of code in three overlays (tests/ov); the same code built
    for this machine must print the same."""
    exe = os.path.join(tmp, 'ovtest.host')
    objs = []
    for n in (1, 2, 3):
        o = os.path.join(tmp, f'ovp{n}.o')
        subprocess.run(['cc', '-O1', '-DHOST', f'-DN={n}', '-w', '-c', '-o', o, 'tests/ov/part.c'], check=True)
        objs.append(o)
    subprocess.run(['cc', '-O1', '-DHOST', '-w', '-o', exe, 'tests/ov/main.c'] + objs, check=True)
    want = subprocess.run([exe], capture_output=True, text=True).stdout
    con.cmd('ovtest; echo status $?', '^' + re.escape(want).replace('\\\n', r'\r*\n') + r'status 0\r*\n', 300)

def pettest():
    """--pets: pet, from a serial line and the console: an egg that hatches,
    words, food, a note carried to root's terminal by pet tick."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('date 202701011200; ls -l /bin/pet; ls -ld /lib/pets',
            r'-rwsr-xr-x +1 +7 .*/bin/pet(?s:.*)drwxr-xr-x +\d+ +7 .*/lib/pets')
    g = Tel('line0')
    g.login('guest', 'guest')
    g.expect(rb'\$ $')
    g.cmd('pet', r'No pets yet')
    g.cmd('pet adopt pip blorb', r'An egg appears, speckled like a blorb')
    g.cmd('pet adopt pop', r'you have a pet already')
    g.cmd('pet feed pip', r'Eggs do not eat')
    g.cmd('ls -l /lib/pets; echo x > /lib/pets/pets.dir', r'pets\.pag(?s:.*)(denied|permission)')
    con.cmd('date 202701011210', '')
    g.cmd('pet', r'^Pip +\(o\.o\) +blorb +baby +content')
    g.cmd('pet teach pip hello', r'Pip \(.\..\) tilts its head\.\.\. "hello!"')
    g.cmd('pet teach pip "<esc>"', r'a word is letters')
    g.cmd('pet feed pip cake', r'Pip \(.\..\) wolfs down the cake')
    g.cmd('pet play pip', r'Pip \(.\..\) ')
    g.cmd('pet note pip -to root lunch at noon', r'takes the note in its mouth, for root')
    g.cmd('pet look pip', r'(?s)\( (.)\.\1 \)(?s:.*)Pip the blorb, baby(?s:.*)It knows: hello'
          r'(?s:.*)carrying a note from guest for root(?s:.*)learned "hello" from guest')
    con.cmd('pet welcome', r'may visit your terminal')
    con.cmd('for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30; '
            'do pet tick; done; echo ticked',
            r'(?s)\*\*\* Pip the blorb \(.\..\) wobbles onto your terminal\.  Pip says: "he-hello!"'
            r'.*Pip drops a note from guest: "lunch at noon".*ticked')
    g.cmd('pet look pip', r'(?s)It is with root, on console\.(?s:.*)It has been fed once(?s:.*)took guest\'s note to root')
    g.cmd('pet tick', r'pet tick is for cron')
    con.cmd('pet shoo; pet release pip', r'will leave your terminal alone(?s:.*)Pip .* off into the wild')
    con.cmd('pet; cron -t', r'No pets yet')
    check('pets', True)

def cconly():
    """--cc: the native C compiler alone."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    cc(con)
    check('cc, ndbm and dbm', True)

def games(con):
    """Each game starts, shows its screen and quits on a key; wump reads plain lines."""
    con.cmd('echo q | wump; echo', r'HUNT THE WUMPUS(?s:.*)You are in cave \d+')
    con.cmd('echo | snake', 'needs a terminal')
    for game, banner, quit in (('snake', r'score 0', 'q'), ('life', r'generation', 'q'),
                               ('g2048', r'score 0', 'q'), ('hangman', r'HANGMAN', '\x1b'),
                               ('blackjack', r'bet: 1 = \$5', 'q')):
        con.buf = b''
        con.send(game + '\r')
        con.expect(banner.encode(), 30)
        time.sleep(0.5)
        con.send(quit)
        con.expect(rb'# $', 30)
        check(f'{game} starts and quits', True)

def main():
    global sim
    con = sim = Console()
    con.expect(rb'mem 4088 KB')
    con.login('root', 'root')
    con.expect(rb'Welcome')
    con.expect(rb'# $')
    check('console root login', True)

    ls = [Tel(f'line{i}') for i in range(4)]
    for i, l in enumerate(ls):
        l.expect(rb'4 MB +line tty%d\r*\n\r*\nlogin: ' % i)
        l.buf = b'login: '
    check('/etc/issue shown with the line name', True)
    for l in ls:                        # interleaved on purpose
        l.login('guest', 'guest')
    for l in ls:
        l.expect(rb'\$ $')
    check('four simultaneous serial logins', True)
    a, b, c, d = ls
    out = con.cmd('who')
    check('who shows five sessions', out.count('guest') == 4 and 'root' in out, out)

    fractals(con)
    scripts(con)
    basic(con)
    cc(con)
    games(con)
    a.cmd('id', r'uid=10\(guest\) gid=10 euid=10')
    a.cmd('whoami', r'^guest\r*\n$')
    con.cmd('whoami', r'^root\r*\n$')
    editing(con, end=False)
    out = a.cmd('mem').replace('\r', '')
    n = {k: int(v) for k, v in re.findall(r'(?m)^(\w+) +(\d+) KB', out)}
    check('mem adds up', n['total'] == 4088 and n['kernel'] + n['cache'] + n['processes'] +
          n['free'] == 4088 and re.search(r'processes +\d+ of 64', out), out)
    a.cmd('ps -u root', r'(?s)^(?!.*guest).* 1 +0 root .*init')
    a.cmd('ps -t tty0', r'(?s)^(?!.*init).*guest +tty0 .* sh.*guest +tty0 .* ps')
    a.cmd('ps -l', r'PGRP.*TEXT.*DATA.*STACK')
    pids = [int(x) for x in re.findall(r'(?m)^ *(\d+) ', a.cmd('ps').replace('\r', ''))]
    check('ps sorts by pid', pids == sorted(pids) and len(pids) > 10, pids)
    a.cmd('ps -u nosuch', 'no such user')
    a.cmd('pwd', r'^/home/guest')
    a.cmd('cat /etc/shadow', 'permission denied')
    a.cmd('echo hi > /etc/x', 'permission denied')
    a.cmd('halt', 'not permitted')
    a.cmd('kill 1', 'not permitted')
    a.cmd('echo one two > f; cat < f | wc', r'1 +2 +8')
    a.cmd('echo three >> f; cat f | grep three', 'three')
    a.cmd("echo 'a  b' \"*\" /etc/pass*", r'a  b \* /etc/passwd')
    a.cmd('false || echo no && echo yes', r'no\r*\nyes')
    a.cmd('ls -l /bin/passwd', r'-rwsr-xr-x')
    a.cmd('echo echo script $$ > s; sh s', r'script \d+')
    a.cmd('mkdir d; cp f d; mv d/f d/g; ls d; rm d/g; rmdir d; ls', r'(?s)^g\r*\nf\r*\ns')
    b.cmd('echo mine > /tmp/b', r'^$')
    con.cmd('echo r > /tmp/r', r'^$')
    b.cmd('rm /tmp/r', 'not permitted')
    b.cmd('date', r'20\d\d')

    out = b.cmd('cctest').replace('\r', '')
    want = subprocess.run(['build/cctest.host'], capture_output=True, text=True).stdout
    check('compiler self-test matches the host (%d operations)' % want.count('\n'), out == want, out)

    ls3 = [a, b, c]
    for l in ls3:                       # concurrent kernel stress
        l.send('stress\r')
    for l in ls3:
        l.expect(rb'stress: all passed', 180)
        l.expect(rb'\$ $')
    check('three concurrent stress runs', True)

    d.send('sleep 100\r')
    time.sleep(0.5)
    d.send('\x03')
    d.expect(rb'\^C\r*\n\$ $', 10)
    check('^C interrupts the foreground job', True)
    d.send('echo xx\x7f\x7fok\r')
    d.expect(rb'\nok\r*\n\$ $', 10)
    check('line editing', True)

    d.cmd('sleep 500 &')
    d.close()                           # drop the line
    time.sleep(3)
    out = con.cmd('who')
    check('hangup ends the session', out.count('guest') == 3, out)
    out = con.cmd('ps')
    check('hangup kills its jobs', 'sleep' not in out.replace('sleep 100', ''), out)
    d = Tel('line3b')
    d.login('guest', 'wrong')
    d.expect(rb'Login incorrect')
    d.login('nobody', 'guest')
    d.expect(rb'Login incorrect')
    check('bad logins rejected', True)

    c.send('passwd\r')
    for p, r in ((rb'Old password: ', 'guest'), (rb'New password: ', 'sekrit9'), (rb'Again: ', 'sekrit9')):
        c.expect(p)
        c.send(r + '\r')
    c.expect(rb'password changed')
    c.expect(rb'\$ $')
    c.send('exit\r')
    c.login('guest', 'guest')
    c.expect(rb'Login incorrect')
    c.login('guest', 'sekrit9')
    c.expect(rb'\$ $')
    check('passwd changes the password', True)
    c.send('su\r')
    c.expect(rb'Password: ')
    c.send('root\r')
    c.expect(rb'# $')
    c.cmd('id', r'uid=0\(root\)')
    con.cmd('ls -l /etc/shadow', r'-rw------- +1 root')

    # user manager
    a.cmd('user add eve', 'only root')
    a.cmd('user list', r'guest +10 /home/guest')
    con.cmd('user add Bad:x', 'use 1 to 8')
    con.cmd('user add guest', 'already exists')
    con.cmd('user del root', 'cannot delete')
    con.cmd('user del guest', 'is logged in')
    con.send('user add alice Alice Example\r')
    con.expect(rb'New password: ')
    con.send('wonder1\r')
    con.expect(rb'Again: ')
    con.send('wonder1\r')
    con.expect(rb'# $')
    con.cmd('user list', r'alice +100 /home/alice +ok +Alice Example')
    con.cmd('ls -l /etc', r'(?s)-rw-r--r-- +1 root +\d+ [^\n]* passwd\r*\n.*-rw------- +1 root +\d+ [^\n]* shadow\r*\n')
    e = Tel('alice')
    e.login('alice', 'wonder1')
    e.expect(rb'\$ $')
    e.cmd('id; pwd', r'(?s)uid=100\(alice\).*/home/alice')

    # editor, as alice
    def edit(line, f, keys):
        line.send(f'edit {f}\r')
        line.expect(rb'\^O save')
        for k in keys:
            line.send(k)
            time.sleep(0.05)
        line.expect(rb'\r\n\$ $', 20)
    edit(e, 'note', ['hello\r', 'wrld\r', 'third\r', '\x1b[A', '\x1b[A', '\x1b[C', 'o',
                     '\x0f', '\x18'])
    e.cmd('cat note', r'^hello\r*\nworld\r*\nthird\r*\n$')
    edit(e, 'note', ['\x0b', '\x1b[B', '\x15', '\x17third\r', 'X', '\x7f', '3', '\x18', 'y\r'])
    e.cmd('cat note', r'^world\r*\nhello\r*\n3third\r*\n$')
    edit(e, 'note', ['junk', '\x18', 'n\r'])
    e.cmd('cat note', r'^world\r*\nhello')
    for _ in range(3):
        e.cmd('cat /bin/ls >> big')
    e.cmd('wc big; cp /etc/motd m; cat m m m m m m m m m m m m > m2', r'big')
    edit(e, 'm2', ['\x16', '\x16', 'END\r', '\x0f', '\x18'])
    e.cmd('cat m2', r'\nEND\r*\n$')
    e.send('edit /etc/passwd\r')
    e.expect(rb'\^O save')
    e.send('x\x0f')
    e.expect(rb'NOT SAVED: permission denied')
    pid = re.search(r'(\d+) +\d+ alice +tty\d +S[^\n]* edit', con.cmd('ps')).group(1)
    con.cmd(f'kill {pid}')
    e.expect(rb'\$ $')
    e.cmd('echo sane', r'^sane')
    check('terminal is restored after a killed editor', True)

    e.cmd('mkdir d; mkdir d/e; echo x > d/e/f')
    e.send('exit\r')
    e.expect(rb'login: ')
    e.buf = b'login: '
    con.cmd('user lock alice', 'alice locked')
    con.cmd('user list', r'alice +100 /home/alice +locked')
    e.login('alice', 'wonder1')
    e.expect(rb'Login incorrect')
    con.cmd('user unlock alice', 'unlocked')
    e.login('alice', 'wonder1')
    e.expect(rb'\$ $')
    check('lock and unlock', True)
    e.send('exit\r')
    e.expect(rb'login: ')
    con.cmd('user del -r alice', 'deleted alice and /home/alice')
    con.cmd('ls /dev/null /dev/console', r'^/dev/null\r*\n/dev/console\r*\n$')   # files get no heading
    con.cmd('ls /etc /home', r'(?s)^/etc:\r*\n.*\n/home:\r*\n')   # directories do
    con.cmd('dd if=/dev/zero of=/tmp/z bs=512 count=4; ls -l /tmp/z', r'4\+0 records out(?s:.*)2048 bytes copied(?s:.*) 2048 ')
    con.cmd('cat /tmp/z | tr -d "\\000" | wc', r'^ *0 +0 +0')                        # all zeros
    con.cmd('cp -v /tmp/z /tmp/z2; dd if=/tmp/z of=/tmp/z3 bs=512 skip=1 count=2; ls -l /tmp/z3', r'/tmp/z -> /tmp/z2(?s:.*)1024 bytes copied(?s:.*) 1024 ')
    con.cmd('dd if=/dev/urandom bs=2k count=1 | tr -d "\\000" | wc', r'\d+ +\d+ +(19\d\d|20[0-4]\d) *\r*\n')   # random bytes
    con.cmd('dd if=/dev/urandom of=/tmp/r1 bs=64 count=1; dd if=/dev/urandom of=/tmp/r2 bs=64 count=1; cat /tmp/r1 /tmp/r2 | sort | uniq -d | wc', r'\n *0 +0 +0 ')   # two reads differ
    con.cmd('seed -t', r'(?s)RFC 8439 2.3.2: ok.*two reads differ: ok.*chi-square.*bytes spread evenly: ok', timeout=300)
    con.cmd('cry', r'no crypto accelerator')   # only kek has one; simh must say so and carry on
    con.cmd('seed; ls -l /etc/random-seed', r'-rw------- +1 root +32 ')
    con.cmd('echo stir > /dev/urandom; echo stir > /dev/random; dd if=/dev/random bs=16 count=1 | wc', r'16')
    con.cmd('dd if=/dev/zero of=/tmp/z4 bs=100 count=3 seek=2; ls -l /tmp/z4', r'3\+0 records out(?s:.*) 500 ')
    # config (drawn with the tui library): dhcp, DECnet name, the TU58 on ttyS3 and no login on tty7.
    # Space steps a choice; Enter on a text setting opens a field, which Backspace empties; a box that says
    # "Saved" waits for Enter.  The screen is read as a terminal shows it: the title is drawn in pieces.
    con.send('config\r')
    con.sexpect(r'config - TCP/IP', 90)
    def keys(*ks):
        for k in ks:
            con.send(k)
            time.sleep(0.15)
    DN, UP, TAB, ENT = '\x1b[B', '\x1b[A', '\t', '\r'
    keys(' ')                                          # the Ethernet driver: none -> xu
    keys(DN, ' ')                                      # address mode: static -> dhcp
    keys(DN, DN, DN, DN, DN, ' ', DN, ' ')             # netd on, telnetd on
    keys(TAB)
    con.sexpect(r'config - DECnet \(changed\)', 60)
    keys(' ', DN, ENT)                                 # dnetd on; edit the address
    keys('\x7f' * 12, '63.152', ENT)
    keys(DN, ENT, '\x7f' * 12, 'pdpos', ENT)          # and the name
    keys(TAB)                                          # serial lines
    con.sexpect(r'config - Serial lines', 60)
    keys(*([DN] * 8), ' ')                             # tty7: getty -> off
    keys(DN, DN, DN, ' ', ' ')                         # ttyS3 is 3 rows on: getty -> off -> tu58
    keys('s')
    con.sexpect(r'The changes take effect at the next boot', 60)
    keys(ENT)
    keys('q')
    con.expect(rb'# $', 60)
    con.cmd('cat /etc/net', r'^# (?s:.*)dhcp\r*\n$')
    con.cmd('cat /etc/decnet', r'63\.152 PDPOS\r*\n$')
    con.cmd('cat /etc/ttys', r'(?s)^(?:#[^\n]*\n)*console\r*\ntty0\r*\n(?s:.*)#tty7\r*\n(?s:.*)#ttyS3\r*\n$')
    con.cmd('cat /etc/rc', r'(?s)^# Run by init(?:.*)--- config.*modload /lib/xu\.mod && netd && telnetd && dnetd\r*\ntu58d -l /dev/ttyS3 -b 38400\r*\n# --- end config')
    con.send('config\r')                               # reads its own files back
    con.sexpect(r'config - TCP/IP', 90)
    keys(TAB, DN, ENT, '\x7f' * 12, 'auto', ENT)       # the address from a MOP load server
    keys(DN, ENT, '\x7f' * 12, ENT, 's')               # and no name of our own
    con.sexpect(r'The changes take effect at the next boot', 60)
    keys(ENT)
    keys('q')
    con.expect(rb'# $', 60)
    con.cmd('cat /etc/decnet', r'\nAUTO\r*\n$')
    con.cmd('ls /home; grep alice /etc/passwd /etc/shadow; ls /etc', r'^guest\r*\n(?![^$]*alice)(?![^$]*\.(new|old))')
    if rlroot and not rl01 and '--rlboot3' not in sys.argv:    # the RP06 in unit 0 is a pack like any other
        con.cmd('mkfs /dev/rp0', r'rp0: 340414 blocks', 120)
        con.cmd('mkdir /a; mount /dev/rp0 /a; mount', r'/dev/rp0 on /a, 340414 blocks')
        con.cmd('echo unit zero > /a/f; df', r'rp0 +170207 .*/a')
        con.cmd('umount /dev/rp0; mount /dev/rp0 /a; cat /a/f; umount /a', r'^unit zero')
        con.cmd('fsck /dev/rp0', r'rp0: 2 files.*no problems', 300)
    elif not rlroot:
        con.cmd('mkdir /a; mount /dev/rp0 /a; mkfs /dev/rp0; rmdir /a', r'(?s)mount: [^\n]*busy.*rp0[^\n]*busy')
    if '--grow' in sys.argv:
        con.cmd('df | head -3', r'1470347')
        con.cmd('resizefs /dev/root', r'busy')

    con.cmd('echo kept > /etc/rebooted', r'^$')
    con.send('reboot\r')                              # loads itself again from the disk
    out = con.expect(rb'(?s)rebooting.*?pdp11_os.*?(?=login: )', 120).group(0)
    check('reboot comes back to login with the disks clean', b'fsck' not in out and b'stray' not in out,
          out.decode(errors='replace'))
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('cat /etc/rebooted; rm /etc/rebooted', r'^kept')

    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    r = subprocess.run([sys.executable, 'tools/fsck.py', disk], capture_output=True, text=True)
    check('fsck after halt: ' + r.stdout.strip().split('\n')[-1], r.returncode == 0, r.stdout + r.stderr)

def serial():
    """Extra KL11s, with or without a DZ11."""
    global sim
    con = sim = Console()
    boot = con.expect(rb'(?s)mem 4088 KB.*?free').group(0).decode()
    check('kl1-kl3 found at vectors 300, 310, 320',
          all(f'kl{i}: ttyS{i}, vector {290 + 10 * i}' in boot for i in (1, 2, 3)), boot)
    check('DZ11 ' + ('found, vector 330' if both else 'absent'),
          ('dz: tty0-tty7, vector 330' in boot) if both else ('dz' not in boot), boot)
    con.login('root', 'root')
    con.expect(rb'# $')
    ls = [Tel(f'S{i}', klport) for i in (1, 2, 3)]
    for i, l in enumerate(ls):          # the first prompt went out unheard
        l.send('\r')
        l.expect(rb'line ttyS%d\r*\n\r*\nlogin: ' % (i + 1))
        l.buf = b'login: '
    if both:
        dz = [Tel(f'dz{i}') for i in range(2)]
        for i, l in enumerate(dz):
            l.expect(rb'line tty%d\r*\n\r*\nlogin: ' % i)
            l.buf = b'login: '
        ls += dz
    for l in ls:
        l.login('guest', 'guest')
    for l in ls:
        l.expect(rb'\$ $')
    check(f'{len(ls)} simultaneous serial logins', True)
    out = con.cmd('who')
    check('who names the lines', all(f'ttyS{i}' in out for i in (1, 2, 3)) and
          out.count('guest') == len(ls), out)
    out = con.cmd('ps')
    check('ps names the lines; no process for absent ones',
          all(f'ttyS{i}' in out for i in (1, 2, 3)) and out.count(' init') == (8 if both else 2), out)
    for l in ls:
        l.cmd('ls -l /bin > f$$; cat f$$ | wc; rm f$$', r'\d+ +\d+ +\d+')
    for l in ls[-3:]:
        l.send('stress\r')
    for l in ls[-3:]:
        l.expect(rb'stress: all passed', 180)
        l.expect(rb'\$ $')
    check('three concurrent stress runs', True)
    ls[0].send('sleep 100\r')
    time.sleep(0.5)
    ls[0].send('\x03')
    ls[0].expect(rb'\^C\r*\n\$ $', 10)
    ls[1].send('exit\r')
    ls[1].login('guest', 'guest')
    ls[1].expect(rb'\$ $')
    check('^C, logout and login again', True)
    ls[0].send('serseq recv /dev/ttyS1 600 15\r')      # far more than the 254-byte
    ls[0].expect(rb'ready\r*\n')                         # queue, while it is not reading
    ls[0].s.sendall(bytes((i + 1) & 255 for i in range(600)).replace(b'\xff', b'\xff\xff'))
    got = ls[0].expect(rb'received (\d+) of 600.*', 90).group(0).decode()
    check('nothing lost while a raw line is not being read', 'received 600 of 600, 0 missing, 0 breaks' in got, got)
    ls[0].expect(rb'\$ $')
    if kl:
        con.cmd('echo x > /dev/tty0', 'no such device')
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    r = subprocess.run([sys.executable, 'tools/fsck.py', disk], capture_output=True, text=True)
    check('fsck after halt', r.returncode == 0, r.stdout + r.stderr)

def upgrade():
    """Change a system, upgrade it, and check that nothing was lost."""
    global sim
    up = [sys.executable, 'tools/upgrade.py', '--force', disk, built]   # still refused: it finds this simh by its .ini
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.send('user add alice Alice Example\r')
    for p in (rb'New password: ', rb'Again: '):
        con.expect(p)
        con.send('wonder1\r')
    con.expect(rb'# $')
    for c in ('echo private > /home/alice/note', 'chown alice /home/alice/note',
              'chmod 600 /home/alice/note', 'ln /home/alice/note /home/alice/same',
              'cp /bin/ls /tmp/a', 'cat /tmp/a /tmp/a /tmp/a /tmp/a /tmp/a /tmp/a > /tmp/b',
              'cat /tmp/b /tmp/b /tmp/b > /root/big', 'echo MOTD2 > /etc/motd',
              'echo broken > /bin/who', 'cp /bin/echo /bin/mine', 'chmod 4755 /bin/mine',
              'echo console > /etc/ttys; echo "#tty0" >> /etc/ttys; rm /dev/ttyS1'):
        con.cmd(c, r'^$')
    size = con.cmd('wc /root/big')
    check('test file needs a double indirect block', int(size.split()[2]) > 70144, size)
    r = subprocess.run(up, capture_output=True, text=True)
    check('refused while the system is running', r.returncode and 'in use' in r.stderr, r.stderr)
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    with open(disk, 'rb') as f:
        before = f.read()
    r = subprocess.run(up, capture_output=True, text=True)
    check('upgrade runs', r.returncode == 0, r.stdout + r.stderr)
    bak = [f for f in os.listdir(tmp) if f.startswith('disk-')]
    with open(f'{tmp}/{bak[0]}', 'rb') as f:
        check('the previous image is kept intact', len(bak) == 1 and f.read() == before)
    con = sim = Console()
    con.login('alice', 'wonder1')
    con.expect(rb'MOTD2\r*\n\$ $')
    check('account, password and motd survive', True)
    con.cmd('cat note same', r'private\r*\nprivate')
    con.cmd('ls -l', r'-rw------- +2 alice .* note\r*\n-rw------- +2 alice .* same')
    con.send('exit\r')
    con.login('root', 'root')
    con.expect(rb'# $')
    check('large file survives', con.cmd('wc /root/big') == size)
    con.cmd('cat /tmp/b /tmp/b /tmp/b | wc', re.escape(' '.join(size.split()[:1])))
    con.cmd('who', r'root +console')
    con.cmd('ls -l /bin/mine', r'-rwsr-xr-x')
    con.cmd('ls /dev', r'ttyS1')
    con.cmd('cat /etc/ttys', r'^console\r*\n#tty0\r*\ntty1')
    con.cmd('stress', 'all passed')
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    r = subprocess.run([sys.executable, 'tools/fsck.py', disk], capture_output=True, text=True)
    check('fsck after halt', r.returncode == 0, r.stdout + r.stderr)

def rl():
    """RL01 and RL02 packs."""
    global sim
    con = sim = Console()
    boot = con.expect(rb'(?s)mem 4088 KB.*?free').group(0).decode()
    check('drives found', 'rl0: RL02' in boot and 'rl1: RL01' in boot and 'rl3' not in boot, boot)
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('mount /dev/rl0 /mnt', 'no filesystem')
    con.cmd('mkfs /dev/rl0', r'20204 blocks')
    con.cmd('mkfs /dev/rl0', r'already has')
    con.cmd('mkfs /dev/rl1', r'9964 blocks')
    con.cmd('mkfs /dev/rl2', r'write protected')
    con.cmd('mkfs /dev/rl3', r'drive not ready')
    con.cmd('mkdir /mnt1', '^$')
    con.cmd('mount /dev/rl0 /mnt', '^$')
    con.cmd('mount /dev/rl1 /mnt1', '^$')
    con.cmd('mount /dev/rl0 /mnt1', 'busy')
    con.cmd('mount', r'rl0 on /mnt, 20204.*\r*\n.*rl1 on /mnt1, 9964')
    con.cmd('mkfs -f /dev/rl0', 'busy')
    con.cmd('rmdir /mnt', 'busy')
    con.cmd('mkdir /mnt/a; mkdir /mnt/a/b; cd /mnt/a/b; pwd', r'^/mnt/a/b')
    con.cmd('cd ../../..; pwd', r'^/\r*\n')
    con.cmd('cd /mnt; pwd; cd ..; pwd', r'^/mnt\r*\n/\r*\n')
    con.cmd('ln /bin/ls /mnt/ls', 'different disk')
    con.cmd('cp /bin/ls /mnt/ls; /mnt/ls /mnt', r'a\b')
    con.cmd('echo moved > /root/f; chown guest /root/f; chmod 640 /root/f; mv /root/f /mnt/f', '^$')
    con.cmd('ls -l /mnt/f; cat /mnt/f', r'-rw-r----- .*guest(?s:.*)moved')
    con.cmd('ls /root/f', 'no such')
    con.cmd('cd /mnt; umount /mnt; cd /', 'busy')
    # part of /bin: two copies must fit an RL01, and be written in good time
    con.cmd('cat /bin/c* /bin/d* /bin/f* > /mnt/big', '^$', 180)
    con.cmd('cp /mnt/big /mnt1/big', '^$')
    con.cmd('mkdir /mnt1/w; cd /mnt1/w; stress; cd /', 'all passed', 180)
    # both packs and the RP06 at once, from three processes
    con.cmd('cp /mnt/big /mnt1/c & cp /mnt1/big /mnt/c & cat /mnt/big > /tmp/y; sleep 20', None, 120)
    sums = [con.cmd(f'wc {f}', None, 240).split()[:3] for f in ('/tmp/y', '/mnt/big', '/mnt1/big', '/mnt/c', '/mnt1/c')]
    check('copies agree', all(s == sums[0] for s in sums) and int(sums[0][2]) > 200000, sums)
    con.cmd('cat /mnt/big > /tmp/z; rm /mnt1/c', '^$')
    con.cmd('umount /mnt; umount /dev/rl1; mount; ls /mnt', '^$')
    con.cmd('mount /dev/rl0 /mnt; wc /mnt/big; cat /mnt/f', rf'{sums[0][2]}(?s:.*)moved')
    con.cmd('umount /mnt', '^$')
    img = open(f'{tmp}/rl0.img', 'rb').read()
    check('file contents on the pack', b'moved' in img and img[20460 * 512:] == bytes(20 * 512))
    for n in (0, 1):
        r = subprocess.run([sys.executable, 'tools/fsck.py', f'{tmp}/rl{n}.img'], capture_output=True, text=True)
        check(f'fsck rl{n}', r.returncode == 0, r.stdout + r.stderr)
    # fill the small pack
    con.cmd('mount /dev/rl1 /mnt1; cd /mnt1', '^$')
    out = con.cmd('cat big big big big big big big big > full; cat big big big big big big big big > full2; '
                  'cat big big big big big big big big > full3', None, 180)
    check('a full pack says so', 'disk full' in out, out[-300:])
    con.cmd('rm full full2 full3; cd /; umount /mnt1', '^$')
    r = subprocess.run([sys.executable, 'tools/fsck.py', f'{tmp}/rl1.img'], capture_output=True, text=True)
    check('fsck rl1 after filling it', r.returncode == 0, r.stdout + r.stderr)
    # swap the pack under a mounted filesystem: the new one must not be written
    con.cmd('sync; mount /dev/rl0 /mnt; cat /mnt/f; echo dirty > /mnt/d', 'moved')
    os.kill(sim.p.pid, 2)               # to the simh prompt
    con.expect(rb'sim> $')
    con.send(f'detach rl0\rattach rl0 {tmp}/rl9.img\rcontinue\r')
    time.sleep(2)
    con.buf = b''
    con.send('\r')
    con.expect(rb'# $')
    out = con.cmd('umount /mnt')
    check('changed pack reported', 'I/O error' in out and 'hard error' in out, out[-400:])
    with open(f'{tmp}/rl9.img', 'rb') as f:
        check('changed pack not written', not any(f.read()))
    con.cmd('mkfs /dev/rl0; mount /dev/rl0 /mnt; echo ok > /mnt/n; cat /mnt/n', r'20204(?s:.*)ok')
    con.send('halt\r')             # with the pack still mounted
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    for f in ('disk.img', 'rl9.img', 'rl0.img'):
        r = subprocess.run([sys.executable, 'tools/fsck.py', f'{tmp}/{f}'], capture_output=True, text=True)
        check(f'fsck {f} after halt', r.returncode == 0, r.stdout + r.stderr)

def badboot():
    """The loader must refuse a damaged or missing kernel."""
    global sim
    for what, off, msg in (('damaged kernel', 100 * 512 + 7, rb'bad kernel checksum'),
                           ('missing kernel', 15 * 512, rb'no kernel')):
        with open(disk, 'r+b') as f:
            f.seek(off)
            c = f.read(1)
            f.seek(off)
            f.write(bytes([c[0] ^ 1]))
        sim = Console()
        sim.expect(rb'boot[.]*: ' + msg)
        check(f'{what} refused', b'pdp11_os' not in sim.buf)
        sim.p.kill()
        sim.p.wait()

def rlboot3():
    """Root on drive 3; another pack mounted on it; no RP06."""
    global sim
    con = sim = Console()
    boot = con.expect(rb'(?s)mem 4088 KB.*?root: .*?blocks').group(0).decode()
    check('booted from drive 3', 'rl3: RL02' in boot and 'rl0: RL01' in boot and 'root: 20204' in boot, boot)
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('mkfs -f /dev/rl3', 'busy')
    con.cmd('mount /dev/rl3 /mnt', 'busy')
    con.cmd('mkfs /dev/rl0; mount /dev/rl0 /mnt; cd /mnt; mkdir d; cd d; pwd', r'9964(?s:.*)/mnt/d')
    con.cmd('cd ../..; pwd', r'^/\r*\n')
    con.cmd('cat /bin/* > /mnt/x; cp /mnt/x /tmp/x; umount /mnt', '^$')
    con.cmd('stress', 'all passed')
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    for f in (disk, f'{tmp}/rl0.img'):
        r = subprocess.run([sys.executable, 'tools/fsck.py', f], capture_output=True, text=True)
        check(f'fsck {os.path.basename(f)}', r.returncode == 0, r.stdout + r.stderr)

def tools():
    """Environment, shell variables, df, rm -r, more."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('env', r'HOME=/root\r*\nUSER=root\r*\nSHELL=/bin/sh\r*\nPATH=/bin\r*\nTERM=vt100')
    con.cmd('A=1; echo x$A ${A}2 "$A b" \'$A\' $NONE.', r'^x1 12 1 b \$A \.\r*\n$')
    con.cmd('grep zz /etc/motd; echo $?; echo a && echo b || echo c', r'^1\r*\na\r*\nb\r*\n$')
    con.cmd('echo [ $NONE ] "" end', r'^\[ \]  end')
    con.cmd('env | grep A=', r'^PATH|^$')
    con.cmd('export A; B=3 env', r'\nA=1\r*\nB=3\r*\n$')
    con.cmd('echo x$B', r'^x\r*\n$')
    con.cmd('export C=c; sh -c "echo in $C"; unset C; echo out$C', r'^in c\r*\nout\r*\n$')
    con.cmd('A="p q"; A=$A.; echo $A > /tmp/v; cat /tmp/v', r'^p q\.\r*\n')
    con.cmd('A=', r'^$')
    con.cmd('echo echo scripted > /tmp/hi; chmod 755 /tmp/hi; hi', r'hi: not found')
    con.cmd('PATH=/nowhere:/bin:/tmp; hi; PATH=/tmp; ls; PATH=/bin', r'^scripted\r*\nls: not found')
    con.cmd('cd /tmp; cd; pwd; HOME=/etc; cd; pwd; HOME=/root; cd', r'^/root\r*\n/etc\r*\n')
    con.cmd('echo export D=prof > /home/guest/.profile; echo D=dot > /tmp/d; . /tmp/d; echo $D', r'^dot')
    con.cmd('echo ; ; echo no', 'syntax error')
    # su must not take the caller's PATH
    con.cmd('echo echo EVIL > /tmp/id; chmod 755 /tmp/id', '^$')
    g = Tel('guest')
    g.login('guest', 'guest')
    g.expect(rb'\$ $')
    g.cmd('echo $D $HOME', r'^prof /home/guest')
    g.cmd('export PATH=/tmp:/bin; id', r'^EVIL')
    g.send('su\r')
    g.expect(rb'Password: ')
    g.send('root\r')
    g.expect(rb'# $')
    g.cmd('id', r'^uid=0\(root\)')
    g.cmd('env', r'HOME=/root(?s:.*)PATH=/bin\r*\nTERM=vt100')
    # df and rm -r
    con.cmd('mkfs /dev/rl0; mount /dev/rl0 /mnt', '20204')
    out = con.cmd('df')
    r = {l.split()[0]: l.split() for l in out.replace('\r', '').splitlines()[1:]}
    check('df lists both disks', set(r) == {'rp0', 'rl0'} and r['rl0'][-1] == '/mnt' and
          all(abs(int(x[1]) - int(x[2]) - int(x[3])) <= 1 for x in r.values()), out)
    free = int(r['rl0'][3])
    con.cmd('cat /bin/* > /mnt/big; mkdir /mnt/a; mkdir /mnt/a/b; cp /bin/ls /mnt/a/b/ls', '^$')
    used = free - int(con.cmd('df').split('rl0')[1].split()[2])
    size = int(con.cmd('cat /bin/* | wc').split()[2]) // 1024     # KB in /bin, as written to big
    check('df sees files', size < used < size + 100, (used, size))
    con.cmd('rm /mnt/a', 'is a directory')
    con.cmd('rm -r /mnt/a /mnt/big; ls /mnt', '^$')
    check('rm gives the space back', int(con.cmd('df').split('rl0')[1].split()[2]) == free)
    # 25 levels: more than the open file limit
    con.cmd('mkdir /tmp/t; cd /tmp/t', '^$')
    for i in range(5):
        con.cmd('mkdir a; cd a; mkdir a; cd a; mkdir a; cd a; mkdir a; cd a; echo x > f; mkdir a; cd a', '^$')
    con.cmd('cd; rm -r /tmp/t; ls /tmp/t', 'no such')
    con.cmd('echo keep > /mnt/k; mkdir /root/t; mkdir /root/t/m; umount /mnt; mount /dev/rl0 /root/t/m; rm -r /root/t',
            'another disk(?s:.*)not empty')
    con.cmd('cat /root/t/m/k; umount /root/t/m; rm -r /root/t; ls /root/t', '^keep(?s:.*)no such')
    con.cmd('rm -r / ; rm -r . ; rm -r /tmp/.. ; rm -f /nofile; echo $?', r'(?s)^(.*refusing.*){3}0\r*\n$')
    con.cmd('rm /nofile; echo $?', r'no such(?s:.*)1\r*\n')
    g.cmd('exit', r'')
    g.cmd('rm -rf /etc /bin/ls; ls /etc/passwd /bin/ls', r'(?s)denied.*/etc/passwd.*/bin/ls')
    # cron: the clock is set to just before the minute it is to act on, a Wednesday
    con.cmd('cron -t', r'^0 commands')
    con.cmd('ps', r' cron\r*\n')                                   # /etc/rc started it
    con.cmd("echo '61 * * * * root date' > /tmp/ct; echo '* * * * * nobody date' >> /tmp/ct; "
            "echo '*/5 8-18/2 1,15 jan-mar mon-fri root date' >> /tmp/ct; cron -t /tmp/ct; echo $?",
            r'line 1: bad time\r*\n.*line 2: no such user\r*\n1 command\r*\n1\r*\n')
    con.cmd('cp /etc/crontab /tmp/ct; chown guest /tmp/ct; cron -t /tmp/ct', "must be root's")
    con.cmd('i=xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx; rm /tmp/ct; echo "* * * * * root echo $i$i$i$i$i$i$i$i$i" > /tmp/ct; cron -t /tmp/ct',
            r'line 1: too long\r*\n0 commands')
    g.cmd('cron', 'not permitted')
    con.cmd('date 20270106115930', 'Jan')
    con.cmd("echo '0 12 * * wed guest id > /tmp/c1; pwd >> /tmp/c1; echo $USER $PATH >> /tmp/c1' > /etc/crontab; "
            "echo '1 12 6 1 sun root echo either > /tmp/c2' >> /etc/crontab; "
            "echo '0-5 12 * * thu root echo wrong > /tmp/c3' >> /etc/crontab; "
            "echo '0 12 * * * root echo from cron' >> /etc/crontab", '^$')
    con.cmd('cron', 'already running')
    con.expect(rb'from cron', 60)
    con.send('\r')
    con.expect(rb'# $')
    con.cmd('sleep 3; cat /tmp/c1', r'^uid=10\(guest\) gid=10.*\n/home/guest\r*\nguest /bin\r*\n$')
    con.cmd("echo '30 18 * * * root echo again >> /tmp/c4' >> /etc/crontab; sleep 70; cat /tmp/c2; ls /tmp/c3 /tmp/c4",
            r'^either\r*\n(?s:.*)c3(?s:.*)c4', 120)
    con.cmd('date 20270106182955; sleep 20; cat /tmp/c4', r'\nagain\r*\n$')      # the clock jumps; once only
    con.cmd('ps', r'(?s)^(?!.*cron.*cron).*cron')                  # and nothing is left unreaped
    # more
    con.cmd('i=0123456789; echo $i$i$i$i$i$i$i$i > /tmp/l; cat /tmp/l /tmp/l /tmp/l /tmp/l /tmp/l > /tmp/5', '^$')
    con.send('cat /tmp/5 /tmp/5 /tmp/5 /tmp/5 /tmp/5 /tmp/5 | more\r')
    n = con.expect(rb'(?s)more\r*\n(.*)--More--$').group(1).count(b'0123456789' * 8)
    check('more stops after a screen', n == 23, n)
    con.send('\r')
    n = con.expect(rb'(?s)(.*)--More--$').group(1).count(b'0123456789' * 8)
    check('Return shows one line', n == 1, n)
    con.send(' ')
    n = con.expect(rb'(?s)(.*)\n# $').group(1).count(b'0123456789' * 8)
    check('Space shows the rest', n == 6, n)
    con.send('more /tmp/5 /tmp/5 /tmp/5 /tmp/5 /tmp/5\r')
    con.expect(rb'--More--$')
    con.send('q')
    con.expect(rb'\r# $')
    con.cmd('more /tmp/hi | cat', '^echo scripted')
    con.cmd('stress', 'all passed')
    out = con.cmd('stress files', 'files and', 180)
    n = [int(x) for x in re.findall(r'(\d+) (?:files|inodes)', out)]
    check('over 140 files open at once', len(n) == 2 and min(n) >= 140, out)
    con.cmd('stress inodes', 'inode table full, ', 180)
    con.cmd('ls /tmp', r'^(?!(?s:.*)\bo\d)')
    con.cmd('mem', r'open files +\d+ of 200(?s:.*)inodes +\d+ of 180')
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    for f in (disk, f'{tmp}/rl0.img'):
        r = subprocess.run([sys.executable, 'tools/fsck.py', f], capture_output=True, text=True)
        check(f'fsck {os.path.basename(f)}', r.returncode == 0, r.stdout + r.stderr)

def script():
    """Shell control flow, test, script arguments, /etc/rc."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    def sh(c, out):
        got = con.cmd(c).replace('\r', '')
        check(f'console: {c}', got == out, got)
    def put(name, *lines):
        con.cmd(f'rm -f {name}')
        for l in lines:
            con.cmd(f"echo '{l}' >> {name}", '^$')
        con.cmd(f'chmod 755 {name}', '^$')
    sh('if true; then echo y; fi; if false; then echo y; else echo n; fi', 'y\nn\n')
    sh('if false; then echo 1; elif true; then echo 2; elif true; then echo 3; else echo 4; fi', '2\n')
    sh('if false; then echo 1; fi; echo $?', '0\n')
    sh('if true; then false; fi; echo $?', '1\n')
    sh('for i in a b "c d"; do echo [$i]; done', '[a]\n[b]\n[c d]\n')
    sh('for i in 1 2; do for j in x y; do echo $i$j; done; done', '1x\n1y\n2x\n2y\n')
    sh('for i in 1 2 3 4; do if [ $i = 2 ]; then continue; fi; if [ $i = 4 ]; then break; fi; echo $i; done', '1\n3\n')
    sh('for i in 1 2; do for j in 1 2; do echo $i$j; break 2; done; done; echo end', '11\nend\n')
    sh('for i in 1 2; do for j in 1 2; do echo $i$j; continue 2; done; done; echo end', '11\n21\nend\n')
    sh('x=; while [ "$x" != aaa ]; do x=${x}a; echo $x; done', 'a\naa\naaa\n')
    sh('x=; until [ "$x" = aa ]; do x=${x}a; done; echo $x', 'aa\n')
    sh('for i in; do echo no; done; echo ok', 'ok\n')
    sh('for f in /etc/pass*; do echo $f; done', '/etc/passwd\n')
    sh('true && if true; then echo a; fi && echo b || echo c', 'a\nb\n')
    sh('false && if true; then echo a; fi; echo if then fi do done', 'if then fi do done\n')
    sh('echo a b c > /tmp/r; echo d e >> /tmp/r; while read x y; do echo $y,$x; done < /tmp/r', 'b c,a\ne,d\n')
    sh('for i in 1 2; do echo $i; done > /tmp/o; cat /tmp/o', '1\n2\n')
    sh('echo "q;fi" \'done\' # if then', 'q;fi done\n')
    for c in ('if true; fi', 'fi', 'for 1 in a; do echo; done', 'echo x; done', 'while true; do echo; fi'):
        out = con.cmd(c)
        check(f'syntax error and nothing run: {c}', 'syntax error' in out and 'x' not in out.replace('syntax', ''), out)
    # several lines at the prompt
    con.send('for i in 1 2\r')
    con.expect(rb'> $')
    con.send('do echo n$i\r')
    con.expect(rb'> $')
    con.send('done\r')
    con.expect(rb'n1\r*\nn2\r*\n# $')
    check('a loop typed over several lines', True)
    con.send('while true; do true; done\r')
    time.sleep(1)
    con.send('\x03')
    con.expect(rb'\^C\r*\n# $', 10)
    con.send('while true; do sleep 1; done\r')
    time.sleep(1)
    con.send('\x03')
    con.expect(rb'\^C\r*\n# $', 10)
    con.send('echo abc\x03')
    con.expect(rb'\^C\r*\n# $', 10)
    con.send('if true\r')
    con.expect(rb'> $')
    con.send('\x03')
    con.expect(rb'\^C\r*\n# $', 10)
    sh('echo alive', 'alive\n')
    # command substitution and word splitting
    sh('echo `echo a b` $(echo c)d "$(echo "x  y")" $(echo "x  y")', 'a b cd x  y x y\n')
    sh('x=$(echo p q; echo r); echo "$x"; for i in $x; do echo [$i]; done', 'p q\nr\n[p]\n[q]\n[r]\n')
    sh('echo $(echo $(echo deep; echo `echo er`)) "$(echo ";)")"', 'deep er ;)\n')
    sh('x=$(false); echo $?; x=$(true); echo $?; echo a$(true)b', '1\n0\nab\n')
    sh('x="a b"; y=$x; echo "$y"; [ -z $(true) ]; echo $?', 'a b\n0\n')
    sh("echo '$(echo no)' \\`no\\`", '$(echo no) `no`\n')
    sh('i=0; while [ $i -lt 5 ]; do i=$(expr $i + 1); done; echo $i', '5\n')
    sh('if [ $(whoami) = root ]; then echo yes; fi', 'yes\n')
    sh('x=$(for i in 1 2; do echo $i; done); echo $x', '1 2\n')
    out = con.cmd('echo $(echo unclosed')
    check('unclosed substitution', 'unmatched' in out, out)
    # expr
    for e, r in (('7 + 3 "*" 2', 13), ('"(" 7 + 3 ")" "*" 2', 20), ('100000 "*" 3', 300000), ('-7 / 2', -3),
                 ('17 % 5', 2), ('3 "<" 10', 1), ('abc = abc', 1), ('b ">" a', 1), ('0 "|" x', 'x'), ('5 - 5', 0)):
        sh(f'expr {e}; echo $?', f'{r}\n{int(r == 0)}\n')
    con.cmd('expr 1 / 0; expr 1 +; expr a + 1; echo $?', r'division(?s:.*)argument(?s:.*)number(?s:.*)2')
    # case
    put('/tmp/c', 'case $1 in', 'a|b) echo ab;;', '*.c) echo C source', 'echo two ;;', '"*") echo star;;',
        '"") echo empty;;', '(x?) if true; then echo x2; fi;;', '*) echo other', 'esac')
    sh('for i in a b f.c "*" "" xy zz; do sh /tmp/c "$i"; done', 'ab\nab\nC source\ntwo\nstar\nempty\nx2\nother\n')
    sh('p="a*"; case abc in $p) echo m;; esac; case abc in "$p") echo m;; *) echo n;; esac', 'm\nn\n')
    sh('case x in y) echo no;; esac; echo $?; case x in x) false;; esac; echo $?', '0\n1\n')
    sh('for i in 1 2 3; do case $i in 2) break;; esac; echo $i; done', '1\n')
    for c in ('case x in x) echo q', ';; echo x', 'case x y) esac', 'true | fi', 'echo x | ; true', 'done | cat',
              'if true; then echo x; fi echo x'):
        con.send(c + '\r')
        con.expect(re.escape(c.encode()) + rb'\r*\n')
        out = con.expect(rb'(?s)(.*?)(?:[#>] )$').group(1).decode()
        con.send('\x03')
        con.expect(rb'\^C\r*\n# $')
        check(f'nothing run: {c}', 'x\r' not in out and 'q\r' not in out, out)
    # pipes and & on compound commands
    sh('for i in c a b; do echo $i; done | while read x; do echo [$x]; done | cat', '[c]\n[a]\n[b]\n')
    sh('cat /etc/passwd | while read l; do n=$(expr 0$n + 1); echo $n; done | wc', con.cmd(
        "cat /etc/passwd | while read l; do echo x; done | wc").replace('\r', ''))
    sh('echo hi | if read x; then echo got $x; fi > /tmp/g; cat /tmp/g', 'got hi\n')
    sh('true | if false; then :; else false; fi; echo $?', '1\n')
    con.cmd('for i in 1 2; do sleep 1; echo $i; done > /tmp/bg & wait; cat /tmp/bg', r'^\d+\r*\n1\r*\n2\r*\n$')
    con.send('while true; do echo y; done | cat > /dev/null\r')
    time.sleep(2)
    con.send('\x03')
    con.expect(rb'\^C\r*\n# $', 10)
    sh('echo still here', 'still here\n')
    # test
    for c, r in (('-f /etc/passwd', 0), ('-d /etc', 0), ('-f /etc', 1), ('-e /none', 1), ('-s /dev/null', 1),
                 ('-z ""', 0), ('-n ""', 1), ('abc', 0), ('""', 1), ('', 1), ('a = a', 0), ('a != a', 1),
                 ('10 -gt 9', 0), ('-5 -lt 3', 0), ('70000 -eq 70000', 0), ('3 -le 2', 1), ('! a = b', 0),
                 ('a = b -o c = c', 0), ('a = a -a c = d', 1), ('! ( a = b -o a = a )', 1), ('x -eq 1', 2),
                 ('-n = -n', 0), ('a b', 2)):
        out = con.cmd(f'[ {c} ]; echo =$?')
        check(f'[ {c} ] gives {r}', f'={r}\r' in out or f'={r}\n' in out, out)
    # scripts
    put('/tmp/s', 'echo $0 $# $1 $2 $9.', 'for a in "$@"; do echo [$a]; done', 'shift; echo $1 "$*"',
        'if [ $# -gt 1 ]', 'then', '  # a comment; fi', '  exit 7', 'fi', 'echo few')
    sh('/tmp/s a "b c" d; echo $?', '/tmp/s 3 a b c .\n[a]\n[b c]\n[d]\nb c b c d\n7\n')
    sh('/tmp/s a; echo $?', '/tmp/s 1 a .\n[a]\n\nfew\n0\n')
    sh('sh -c "echo \\$1 \\$#" x p q', 'p 2\n')
    put('/tmp/u', 'if true; then', 'echo no')
    con.cmd('sh /tmp/u', r'^sh: unexpected end\r*\n$')
    put('/tmp/n', 'for i in 1 2 3; do', 'if [ -f /tmp/lib ]; then . /tmp/lib; fi', 'done', 'echo $i $L')
    put('/tmp/lib', 'for k in x y; do L=$L$i$k; done')
    sh('sh /tmp/n', '3 1x1y2x2y3x3y\n')
    con.cmd('for i in 1 2 3 4 5 6 7 8 9 10; do for j in 1 2 3 4 5; do echo $i$j > /tmp/w; done; done; cat /tmp/w', r'^105\r*\n$')
    # /etc/rc, including one that hangs
    con.cmd('echo "echo rc ran as; id; echo up > /tmp/up; sleep 1000" > /etc/rc', '^$')
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    con = sim = Console()
    con.expect(rb'rc ran as\r*\nuid=0\(root\)')
    time.sleep(1)
    check('logins wait for /etc/rc', b'login:' not in con.buf + con.recv())
    con.send('\x03')
    con.login('root', 'root')
    con.expect(rb'# $')
    sh('cat /tmp/up', 'up\n')
    con.send('sleep 50\r')
    time.sleep(0.5)
    con.send('\x03')
    con.expect(rb'\^C\r*\n# $', 10)
    check('^C still works on the console after /etc/rc', True)
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    r = subprocess.run([sys.executable, 'tools/fsck.py', disk], capture_output=True, text=True)
    check('fsck', r.returncode == 0, r.stdout + r.stderr)

def texttools():
    """head tail sort uniq find tr cut grep."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    def sh(c, out, t=40):
        con.send(c + '\r')
        con.expect(re.escape(c.encode()) + rb'\r*\n', t)
        got = con.expect(rb'(?s)(.*?)# $', t).group(1).decode().replace('\r', '')
        check(f'console: {c}', got == out, got[-400:])
    sh('cd /tmp; for i in 1 2 3 4 5 6 7 8 9 10 11 12; do echo l$i; done > f', '')
    sh('head -2 f; head f | wc; tail -n 2 f; tail -n1 < f', 'l1\nl2\n     10      10      31 \nl11\nl12\nl12\n')
    sh('cat f | tail -3; tail -99 f | wc; head -0 f; tail -0 f', 'l10\nl11\nl12\n     12      12      39 \n')
    sh('echo a > g; head -1 f g', '==> f <==\nl1\n==> g <==\na\n')
    sh('head -1 /bin/ls > x; chmod 755 x; ./x; echo $?', './x: cannot execute binary file\n126\n')
    sh('head /none; echo $?', '/none: no such file or directory\n1\n')
    sh('sort -r f | head -2; sort -n /dev/null', 'l9\nl8\n')
    sh('for i in 10 9 -3 70000 9; do echo $i; done > n; sort -n n | tr "\\n" " "; sort -nru n | tr "\\n" " "; sort n | head -1; echo', '-3 9 9 10 70000 70000 10 9 -3 -3\n\n')
    sh('echo b 2 > k; echo a 10 >> k; echo c 1 >> k; sort -n -k2 k; sort k', 'c 1\nb 2\na 10\na 10\nb 2\nc 1\n')
    sh('sort n | uniq -c | tr -s " " | cut -d " " -f 2,3 | grep " 9"; sort n | uniq -d; sort n | uniq -u | wc', '2 9\n9\n      3       3      12 \n')
    sh('echo a:b:c:d | cut -d: -f2-3; echo abcdef | cut -c 1,3-4,6-; echo nodelim | cut -d: -f2', 'b:c\nacdf\nnodelim\n')
    sh('echo Hello | tr a-z A-Z; echo hello | tr -d l; echo aabbb | tr -s ab; echo a b | tr " " "\\n"', 'HELLO\nheo\nab\na\nb\n')
    sh('mkdir d; mkdir d/e; echo > d/e/x.c; echo > d/y.c; find d -name "*.c" | sort; find d -type d', 'd/e/x.c\nd/y.c\nd\nd/e\n')
    sh('find / -name passwd; find /none; echo $?', '/bin/passwd\n/etc/passwd\n/none: no such file or directory\n1\n')
    for pat, out in (('^l1$', 'l1'), ('l[2-3]', 'l2 l3'), ('^.1*2$', 'l2 l12'), ('[^l1-9]', 'l10'), ('1*0$', 'l10'), ('L12', '')):
        sh(f"grep '{pat}' f | tr '\\n' ' '; echo", ''.join(x + ' ' for x in out.split()) + '\n')
    sh("grep -i L12 f; grep -n l12 f; grep -c l1 f; grep -vc l1 f; grep -l l1 f g; grep -q zz f; echo $?", 'l12\n12:l12\n4\n8\nf\n1\n')
    sh("echo 'a.b*c' | grep 'a\\.b\\*c'; echo axb | grep 'a\\.b'; echo $?; grep '[a' f; echo $?", 'a.b*c\n1\ngrep: missing ]\n2\n')
    # more than memory: sorted runs in /tmp, then a merge
    sh('i=0; while [ $i -lt 40 ]; do cat /etc/passwd f n k; i=$(expr $i + 1); done > p; cat p p p p p p > big; sort big > s; cat big | wc | cut -c 1-24 > w1; cat s | wc | cut -c 1-24 > w2; cat w1 w2 | uniq | wc | cut -c 1-7', '      1\n', 300)
    sh('sort -u big > u1; cat /etc/passwd f n k | sort -u > u2; sort u1 u2 | uniq -u | wc | cut -c 1-7; ls /tmp | grep "^so"', '      0\n', 200)
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    r = subprocess.run([sys.executable, 'tools/fsck.py', disk], capture_output=True, text=True)
    check('fsck', r.returncode == 0, r.stdout + r.stderr)

class Disk:
    """An image opened on the host, to damage it."""
    def __init__(self, path):
        self.path = path
        self.f = open(path, 'r+b')
        self.sb = self.longs(self.rd(0)[:32])
        self.itab, self.data = self.sb[4], self.sb[5]
    def rd(self, b):
        self.f.seek((256 + b) * 512)
        return bytearray(self.f.read(512).ljust(512, b'\0'))
    def wr(self, b, d):
        self.f.seek((256 + b) * 512)
        self.f.write(d)
        self.f.flush()
    @staticmethod
    def longs(d):
        w = struct.unpack(f'<{len(d) // 2}H', d)
        return [w[i] << 16 | w[i + 1] for i in range(0, len(w), 2)]
    def put(self, b, off, fmt, v):      # H: word, L: long
        d = self.rd(b)
        d[off:off + (2 if fmt == 'H' else 4)] = struct.pack('<H', v) if fmt == 'H' else struct.pack('<HH', v >> 16, v & 0xffff)
        self.wr(b, d)
    def ino(self, n):
        return self.rd(self.itab + n // 8)[n % 8 * 64:][:64]
    def addr(self, n):
        return self.longs(self.ino(n)[16:64])
    def iput(self, n, off, fmt, v):
        self.put(self.itab + n // 8, n % 8 * 64 + off, fmt, v)
    def lookup(self, path):
        """inode, and the block and offset of its directory entry"""
        n, at = 1, None
        for c in path.strip('/').split('/'):
            for b in [x for x in self.addr(n)[:9] if x]:
                d = self.rd(b)
                for o in range(0, 512, 16):
                    i, name = struct.unpack_from('<H14s', d, o)
                    if i and name.rstrip(b'\0').decode('latin1') == c:
                        m, at = i, (b, o)
            n = m
        return n, at
    def bit(self, blk, v):
        d = self.rd(1 + blk // 4096)
        i = blk % 4096
        d[i // 8] = d[i // 8] & ~(1 << i % 8) | v << i % 8
        self.wr(1 + blk // 4096, d)
    def state(self):
        return self.longs(self.rd(0)[:32])[7]

def hostfsck(path):
    r = subprocess.run([sys.executable, 'tools/fsck.py', path], capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr

def damage(d, p):
    """Break what files() made below p in a dozen ways."""
    ino = lambda n: d.lookup(p + n)[0]
    at = lambda n: d.lookup(p + n)[1]
    big, a, b, c = ino('big'), ino('a'), ino('b'), ino('c')
    used = d.addr(a)[0]
    d.bit(used, 0)                              # in use but marked free
    d.bit(d.sb[1] - 50, 1)                      # free but marked in use
    d.iput(b, 16, 'L', used)                    # a block in two files
    d.iput(c, 16, 'L', 0x7fffffff)              # an impossible block
    d.iput(ino('links'), 2, 'H', 9)             # wrong link count
    d.iput(ino('type'), 0, 'H', 0o070644)       # unknown type
    d.put(d.addr(ino('sub'))[0], 16, 'H', 2)    # wrong ..
    blk, o = at('orphan')
    d.put(blk, o, 'H', 0)                       # a file without a name
    blk, o = at('tree')
    d.put(blk, o, 'H', 0)                       # a directory without a name
    blk, o = at('gone')
    d.put(blk, o, 'H', d.sb[2] - 1)             # a name without a file
    blk, o = at('dir2')
    d.put(blk, o, 'H', ino('sub'))              # two names for a directory
    d.wr(d.addr(big)[9], bytes([0o377]) * 512)  # garbage for a block list

FILES = ('a b c links type orphan gone', 'sub tree tree/in dir2')

def files(con, p):
    con.cmd(f'for i in {FILES[1]}; do mkdir {p}$i; done; for i in {FILES[0]}; do echo text $i > {p}$i; done', '^$')
    con.cmd(f'echo deep > {p}tree/in/f; cat /bin/fsck > {p}big; cat /bin/sh > {p}keep; sync', '^$')

def fscktest():
    """The clean mark, and repair of damaged disks."""
    global sim
    rl0 = f'{tmp}/rl0.img'
    def up():
        global sim
        con = sim = Console()
        con.boot = con.expect(rb'(?s)root: .*?login: ', 120).group(0).decode()
        con.buf = b'login: '
        con.login('root', 'root')
        con.expect(rb'# $')
        return con
    def halt(con):
        con.send('halt\r')
        con.expect(rb'system halted')
        kill(con)
    def kill(con):
        time.sleep(0.5)
        con.p.kill()
        con.p.wait()
    con = up()
    check('first boot is clean', 'checking' not in con.boot, con.boot)
    con.cmd('fsck /dev/root', r'no problems')
    con.cmd('fsck -y /dev/root; echo $?', r'in use(?s:.*)2')
    con.cmd('echo x > /dev/root', 'busy')
    con.cmd('fsck /dev/null', 'not a disk')
    con.cmd('mkdir /x; mkfs /dev/rl0; mount /dev/rl0 /mnt', '20204')
    files(con, '/x/')
    files(con, '/mnt/')
    con.cmd('fsck -y /dev/rl0', 'in use')
    check('disks marked in use', (Disk(disk).state(), Disk(rl0).state()) == (1, 1))
    t = Tel('busy line')
    t.login('guest', 'guest')
    t.expect(rb'\$ $')
    t.send('i=0; while true; do echo $i > f$i; i=$(expr $i + 1); done\r')
    time.sleep(2)
    halt(con)
    for d in (disk, rl0):
        rc, out = hostfsck(d)
        check('clean halt while files were being written', rc == 0 and Disk(d).state() == 0, out)
    con = up()
    check('boot after halt is clean', 'checking' not in con.boot, con.boot)
    con.cmd('mount /dev/rl0 /mnt; ls /mnt', 'orphan')
    # stopped without halt
    con.send('for i in 1 2 3 4 5 6 7 8 9; do cp /bin/sh /x/t$i; done\r')
    time.sleep(1.2)
    kill(con)
    con = up()
    check('checked at boot after a crash', 'not shut down cleanly' in con.boot and re.search('repaired|no problems', con.boot), con.boot)
    con.cmd('mount /dev/rl0 /mnt', 'not unmounted cleanly')
    con.cmd('fsck -p /dev/rl0 && mount /dev/rl0 /mnt; umount /mnt; fsck -p /dev/rl0; fsck /dev/rl0', r'no problems(?s:.*)no problems')
    halt(con)
    rc, out = hostfsck(disk)
    check('host check after crash repair', rc == 0 and Disk(disk).state() == 0, out)
    # damage
    for path, p in ((disk, '/x/'), (rl0, '/')):
        d = Disk(path)
        damage(d, p)
        d.put(0, 28, 'L', 1)
    con = up()
    check('boot repairs the root disk', re.search(r'\d+ problems repaired', con.boot), con.boot)
    con.cmd('fsck /dev/root', 'no problems')
    con.cmd('fsck /dev/rl0; echo =$?', r'problems; nothing changed(?s:.*)=1')
    con.cmd('mount /dev/rl0 /mnt', 'not unmounted cleanly')
    con.cmd('fsck -y /dev/rl0; echo =$?', r'problems repaired(?s:.*)=0')
    con.cmd('fsck -y /dev/rl0', r'no problems')
    con.cmd('mount /dev/rl0 /mnt', '^$')
    for p, l in (('/x/', '/lost+found'), ('/mnt/', '/mnt/lost+found')):
        con.cmd(f'cat {p}a {p}links', r'^text a\r*\ntext links')
        con.cmd(f'ls {p}', r'^(?!(?s:.*)gone)(?!(?s:.*)type)(?!(?s:.*)orphan)')
        con.cmd(f'wc < {p}keep > /tmp/1; wc < /bin/sh > /tmp/2; cat /tmp/1 /tmp/2 | uniq | wc', r'^ +1 ')
        con.cmd(f'cd {p}sub; pwd; cd /; find {l} -type f | while read f; do cat $f; done', rf'^{p}sub\r*\n(?=(?s:.*)deep)(?=(?s:.*)text orphan)')
        con.cmd(f'echo new > {p}new; rm -r {p}sub; cat {p}new', '^new')
    halt(con)
    for d in (disk, rl0):
        rc, out = hostfsck(d)
        check('host check after repair', rc == 0 and Disk(d).state() == 0, out)
    # a disk that cannot be repaired is left alone
    d = Disk(rl0)
    d.put(0, 16, 'L', 99)
    before = open(rl0, 'rb').read()
    con = up()
    con.cmd('fsck -y /dev/rl0; echo =$?', r'cannot repair(?s:.*)=2')
    halt(con)
    check('unrepairable pack unchanged', open(rl0, 'rb').read() == before)

def nettest():
    """Loadable modules and the Ethernet driver."""
    global sim
    def up():
        global sim
        con = sim = Console()
        con.login('root', 'root')
        con.expect(rb'# $')
        return con
    def halt(con):
        con.send('halt\r')
        con.expect(rb'system halted')
        time.sleep(0.5)
        con.p.kill()
        con.p.wait()
    con = up()
    if '--big' in sys.argv:         # /lib/xu.mod belongs to the other kernel
        con.cmd('modload /lib/xu.mod; lsmod', r'^modload: /lib/xu.mod: not a module for this kernel\r*\n$')
        return halt(con)
    con.cmd('lsmod; ether; echo x > /dev/eth0', r'^ether: no driver loaded(?s:.*)no such device')
    con.cmd('modunload', 'no module loaded')
    con.cmd('modload /none; modload /etc/passwd; modload /bin/ls; modload /etc',
            r'no such file(?s:.*)passwd: not a module(?s:.*)ls: not a module(?s:.*)etc: not a module')
    con.cmd('mem > /tmp/m1; for i in 1 2 3 4 5; do modload /lib/xu.mod; modunload; done; mem > /tmp/m2; lsmod', '^$')
    con.cmd('grep -i free /tmp/m1 > /tmp/f1; grep -i free /tmp/m2 > /tmp/f2; cat /tmp/f1 /tmp/f2 | sort -u | wc', r'^ +1 ')
    con.cmd('modload /lib/xu.mod; modload /lib/xu.mod; lsmod', r'^modload: /lib/xu.mod: a module is already loaded\r*\nxu: text \d+, data \d+, 0 open\r*\n$')
    con.cmd('ether', r'^xu: 08:00:2b:01:02:03, 0 received, 0 sent, 0 errors')
    g = Tel('guest')
    g.login('guest', 'guest')
    g.expect(rb'\$ $')
    g.cmd('modunload; ether listen', r'not permitted(?s:.*)permission denied')
    con.send('ether listen\r')
    time.sleep(1)
    r = Tel('root2')
    r.login('root', 'root')
    r.expect(rb'# $')
    out = r.cmd('for i in 1 2 3; do ether listen > /dev/null & done; sleep 1; lsmod; modunload; ether listen 1', r'4 open(?s:.*)modunload: busy(?s:.*)/dev/eth0: busy')
    r.cmd('kill ' + ' '.join(re.findall(r'(?m)^(\d+)\r*$', out)) + '; sleep 1; lsmod', r'1 open')
    con.send('\x03')
    con.expect(rb'# $')
    r.cmd('modunload; modload /lib/xu.mod; lsmod', r'^xu: text \d+, data \d+, 0 open\r*\n$')
    me, peer = bytes.fromhex('08002b010203'), bytes.fromhex('020000000001')
    if not wire:
        print('skip  frames on the wire: this simh has no Ethernet support')
    else:
        net.setblocking(False)
        try:
            while True:
                net.recv(2000)
        except BlockingIOError:
            pass
        net.settimeout(20)
        def recv():
            while True:             # simh sends station announcements too
                f = net.recv(2000)
                if f[12:14] == b'\x88\xb5':
                    return f
        for n in (1, 2, 3, 4, 5):
            con.cmd(f'ether send 02:00:00:00:00:01 hello{n}', '^$')
            f = recv()
            check(f'frame {n} sent', f[:60] == (peer + me + b'\x88\xb5' + b'hello%d' % n).ljust(60, b'\0'), f)
        def send(dst, text, size=60):
            net.sendto((dst + peer + b'\x88\xb5' + text).ljust(size, b'\0'), ('127.0.0.1', xuport))
        r.cmd('ether listen 43 > /tmp/copy &', r'^\d+')
        con.send('ether listen 43\r')
        time.sleep(1)
        send(bytes.fromhex('020000000099'), b'not for us')
        send(b'\xff' * 6, b'broadcast')
        send(me, b'largest', 1514)
        for i in range(41):         # five times round the ring
            send(me, b'number %d.' % i)
            time.sleep(0.02)
        out = con.expect(rb'(?s)(.*?)\n# $').group(1).decode()
        check('wanted frames only, in order', 'not for us' not in out and 'broadcast' in out and
              'len 1514: largest' in out and re.findall(r'number (\d+)\.', out) == [str(i) for i in range(41)], out)
        r.cmd('wait; grep -c "number" /tmp/copy; grep -c largest /tmp/copy', r'^41\r*\n1\r*\n')
        check('a second opener gets the same frames', True)
        con.send('ether listen 30 | sort -u | wc\r')
        time.sleep(1)
        for i in range(30):         # a burst, more than the ring holds
            send(me, b'burst %02d' % i, 1000)
        con.expect(rb'\n +30 ')
        con.expect(rb'# $')
        con.cmd('ether', r'73 received, 5 sent, 0 errors')
    # halting with the device open must stop it
    r.send('ether listen\r')
    time.sleep(1)
    halt(con)
    rc, out = hostfsck(disk)
    check('fsck', rc == 0, out)
    open(f'{tmp}/boot.ini', 'w').write('set on\non sigterm exit\n' + nonet)
    con = up()
    con.cmd('modload /lib/xu.mod; lsmod; echo ok', r'^modload: /lib/xu.mod: its hardware is not fitted\r*\nok')
    halt(con)

def ipsum(d):
    s = sum(struct.unpack(f'>{(len(d) + 1) // 2}H', d + bytes(len(d) % 2)))
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return ~s & 0xffff

def iptest():
    """ARP, IP and ICMP echo, against a peer played here or simh's NAT."""
    global sim
    if not wire:
        return print('skip  IP: this simh has no Ethernet support')
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('ping 10.0.2.2', r'^ping: network is down')
    con.cmd('ping; ping -c 0 10.0.2.2; ping 10.0.2.2 3', r'usage(?s:.*)usage(?s:.*)usage')
    con.cmd('modload /lib/xu.mod && netd', '^$')
    if '--nat' in sys.argv:
        con.cmd('ping -c 3 10.0.2.2', r'64 bytes from 10.0.2.2: seq 1 (?s:.*)3 sent, 3 received', timeout=20)
    else:
        me, mymac = bytes([10, 0, 2, 15]), bytes.fromhex('08002b010203')
        ip, mac = bytes([10, 0, 2, 2]), bytes.fromhex('020000000001')
        def tx(f):
            net.sendto(f.ljust(60, b'\0'), ('127.0.0.1', xuport))
        def packet(src, dst, proto, data, **k):
            h = bytearray(struct.pack('>BBHHHBBH4s4s', 0x45, 0, 20 + len(data), 7, k.get('frag', 0), 64, proto, 0, src, dst))
            h[10:12] = struct.pack('>H', ipsum(bytes(h)) ^ k.get('bad', 0))
            return mymac + mac + b'\x08\0' + bytes(h) + data
        def echo(kind, seq, data=b'abcdefgh' * 7, bad=0):
            d = bytearray(struct.pack('>BBHHH', kind, 0, 0, 99, seq) + data)
            d[2:4] = struct.pack('>H', ipsum(bytes(d)) ^ bad)
            return bytes(d)
        log = []
        def serve(secs, until=None, answer=True):
            """Answer ARP for anything but 10.0.2.77, and pings if told to."""
            end = time.time() + secs
            while time.time() < end:
                net.settimeout(0.1)
                try:
                    f = net.recv(2000)
                except socket.timeout:
                    if until and re.search(until, con.buf + b''):
                        return
                    con.buf += con.recv()
                    continue
                con.buf += con.recv()
                if f[12:14] == b'\x08\x06' and f[21] == 1 and f[38:42] != bytes([10, 0, 2, 77]) and f[38:42] != me:
                    log.append(('arp', f[38:42]))
                    tx(f[6:12] + mac + f[12:21] + b'\x02' + mac + f[38:42] + f[22:32])
                elif f[12:14] == b'\x08\0' and f[23] == 1:
                    p = f[14:14 + struct.unpack('>H', f[16:18])[0]]
                    check('checksums are right', ipsum(p[:20]) == 0 and ipsum(p[20:]) == 0, f) if f[34] == 8 and len(log) < 3 else None
                    log.append((p[20], p[16:20], f[:6], p[20:]))
                    if p[20] == 8 and answer:
                        tx(packet(p[16:20], me, 1, (lambda d: d[:2] + struct.pack('>H', ipsum(d[:2] + b'\0\0' + d[4:])) + d[4:])(b'\0' + p[21:])))
        def run(c, secs=15, **k):
            con.buf = b''
            con.send(c + '\r')
            serve(secs, rb'\n# $', **k)
            out, con.buf = con.buf.decode(), b''
            return out
        out = run('ping -c 3 10.0.2.2')
        check('ping a neighbour', '3 sent, 3 received' in out and 'seq 3 ttl 64' in out, out)
        check('one ARP request is enough', [x for x in log if x[0] == 'arp'] == [('arp', ip)], log)
        log.clear()
        out = run('ping -c 1 192.168.7.9')
        check('a far address goes by the gateway', '1 sent, 1 received' in out and      # its MAC address, already known
              any(x[0] == 8 and x[1] == bytes([192, 168, 7, 9]) and x[2] == mac for x in log), (out, log))
        out = run('ping -c 1 10.0.2.77')
        check('no answer to ARP', '1 sent, 0 received' in out, out)
        out = run('ping -c 2 10.0.2.2', answer=False)
        check('no answer to ping', '2 sent, 0 received' in out, out)
        # answering: netd does
        log.clear()
        tx(b'\xff' * 6 + mac + bytes.fromhex('08060001080006040001') + mac + ip + bytes(6) + me)
        net.settimeout(5)
        while (f := net.recv(2000))[12:14] != b'\x08\x06':
            pass
        check('answers ARP', f[:12] == mac + mymac and f[20:22] == b'\0\x02' and f[22:32] == mymac + me, f)
        tx(packet(ip, me, 1, echo(8, 1, bad=1)))                 # these must be ignored
        tx(packet(ip, me, 1, echo(8, 2), bad=1))
        tx(packet(ip, me, 1, echo(8, 3), frag=0x2000))
        tx(packet(ip, bytes([10, 0, 2, 16]), 1, echo(8, 4)))
        tx(packet(ip, me, 1, echo(8, 5)[:5]))
        for i, size in ((6, 56), (7, 1), (8, 1472)):
            tx(packet(ip, me, 1, echo(8, i, b'z' * size)))
        serve(3)
        r = [x for x in log if x[0] == 0]
        check('answers good pings only, up to a full frame', [struct.unpack('>H', x[3][6:8])[0] for x in r] == [6, 7, 8] and
              [len(x[3]) for x in r] == [64, 9, 1480] and all(ipsum(x[3]) == 0 for x in r), [(x[0], len(x[3]), x[3][:10]) for x in r])
    con.send('halt\r')
    con.expect(rb'system halted')

def webtest():
    """httpd, through simh's NAT: the pages, the status page, errors, a second root."""
    global sim
    import http.client
    if not wire:
        return print('skip  web: this simh has no Ethernet support')
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('modload /lib/xu.mod && netd && httpd', '^$')
    def get(path, method='GET', port=None):
        for i in range(20):
            try:
                c = http.client.HTTPConnection('127.0.0.1', port or webport, timeout=60)
                c.request(method, path)
                r = c.getresponse()
                body = r.read()
                c.close()
                return r.status, dict(r.getheaders()), body.decode('latin-1')
            except (ConnectionError, http.client.RemoteDisconnected, OSError):
                time.sleep(1)
        return 0, {}, ''
    st, h, body = get('/')
    check('httpd: the welcome page', st == 200 and h.get('Content-Type') == 'text/html' and 'Welcome' in body
          and int(h.get('Content-Length', -1)) == len(body), (st, h, body[:200]))
    st, h, body = get('/style.css')
    check('httpd: the style sheet', st == 200 and h.get('Content-Type') == 'text/css' and 'body' in body, (st, h))
    st, h, body = get('/status')
    check('httpd: the status page', st == 200 and card('PDP-11/70') in body and 'httpd' in body and 'rp0' in body
          and re.search(r'<th>Memory</th><td>\d+ KB', body) and 'refresh' in body, body[:1500])
    st, h, body = get('/nosuch.html')
    check('httpd: 404', st == 404 and 'Not Found' in body, (st, body[:200]))
    st, h, body = get('/../etc/passwd')
    st2, h2, body2 = get('/%2e%2e/etc/shadow')
    check('httpd: nothing outside the root', st == 403 and st2 == 403 and 'root:' not in body + body2, (st, st2))
    st, h, body = get('/', 'HEAD')
    check('httpd: HEAD', st == 200 and body == '' and int(h.get('Content-Length', 0)) > 0, (st, h))
    st, h, body = get('/', 'POST')
    check('httpd: POST is not served', st == 501, st)
    con.cmd('mkdir /www/files; echo hello web > /www/files/hello.txt; mkdir /tmp/site; echo other root > /tmp/site/index.html', '^$')
    st, h, body = get('/files')
    st2, h2, body2 = get('/files/')
    check('httpd: a directory is listed', st == 301 and h.get('Location') == '/files/' and st2 == 200
          and 'href="/files/hello.txt"' in body2, (st, h, st2, body2[:400]))
    st, h, body = get('/files/hello.txt')
    check('httpd: a text file', st == 200 and h.get('Content-Type') == 'text/plain' and body == 'hello web\n', (st, h, body))
    con.cmd('httpd -p 8080 -r /tmp/site', '^$')
    st, h, body = get('/', port=web2port)
    check('httpd: another root and port', st == 200 and body == 'other root\n', (st, body))
    con.cmd('ps', r'(?s)guest .*httpd')        # it serves as guest
    con.cmd('chmod 600 /www/files/hello.txt', '^$')
    st, h, body = get('/files/hello.txt')
    check('httpd: what guest cannot read is not served', st == 403, st)
    con.send('halt\r')
    con.expect(rb'system halted')

class Relay:
    """A TCP relay to this machine's NFS server, for nfstest: it can cut its
    connections, refuse new ones, and lose the reply to a call it names."""
    def __init__(self, to=2049):
        import threading
        self.threading = threading
        self.l = socket.socket()
        self.l.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.l.bind(('127.0.0.1', 0))
        self.l.listen(8)
        self.port, self.to = self.l.getsockname()[1], to
        self.conns, self.down, self.lose, self.lost = [], False, set(), 0
        threading.Thread(target=self.accept, daemon=True).start()
    def accept(self):
        while True:
            c, _ = self.l.accept()
            if self.down:
                c.close()
                continue
            s = socket.create_connection(('127.0.0.1', self.to))
            self.conns.append((c, s))
            self.threading.Thread(target=self.pump, args=(c, s), daemon=True).start()
    def pump(self, c, s):
        buf, drop = b'', False
        try:
            while True:
                r, _, _ = select.select([c, s], [], [])
                if c in r:
                    d = c.recv(65536)
                    if not d:
                        break
                    s.sendall(d)
                    buf += d
                    while len(buf) >= 4:        # whole calls: which procedure
                        n = int.from_bytes(buf[:4], 'big') & 0x7fffffff
                        if len(buf) < 4 + n:
                            break
                        call, buf = buf[4:4 + n], buf[4 + n:]
                        proc = int.from_bytes(call[20:24], 'big')
                        if int.from_bytes(call[12:16], 'big') == 100003 and proc in self.lose:
                            self.lose.discard(proc)
                            drop = True
                if s in r:
                    d = s.recv(65536)
                    if not d or drop:           # done there; the answer goes nowhere
                        self.lost += drop
                        break
                    c.sendall(d)
        except OSError:
            pass
        c.close()
        s.close()
    def cut(self):
        for c, s in self.conns:
            for x in (c, s):
                try:
                    x.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
        self.conns = []

def nfstest():
    """nfsmount: a directory this machine exports by NFS, through simh's NAT.
    The export (NFSDIR, /srv/nfstest by default) must let 127.0.0.1 in with
    insecure, as simh's NAT is not on a port below 1024."""
    global sim
    if not wire:
        return print('skip  NFS: this simh has no Ethernet support')
    share = os.environ.get('NFSDIR', '/srv/nfstest')
    def up(port):
        try:
            socket.create_connection(('127.0.0.1', port), timeout=2).close()
            return True
        except OSError:
            return False
    if not (up(2049) and up(111) and os.access(share, os.W_OK)):
        return print(f'skip  NFS: no NFS server here exporting {share} to us')
    run = tempfile.mkdtemp(dir=share, prefix='t')
    name = os.path.basename(run)
    os.chmod(run, 0o755)				# the BBS (user bbs) reads it
    try:
        open(f'{run}/hello.txt', 'w').write('Hello from the host\n')
        open(f'{run}/a_rather_long_name.text', 'w').write('long\n')
        open(f'{run}/FILES.BBS', 'w').write('a_rather_long_name.text  Said at length\n')
        open(f'{run}/{"n" * 196}.txt', 'w').write('two hundred\n')
        os.mkdir(f'{run}/sub')
        open(f'{run}/sub/inner', 'w').write('inner\n')
        con = sim = Console()
        con.login('root', 'root')
        con.expect(rb'# $')
        con.cmd('modload /lib/xu.mod && netd', '^$')
        con.cmd(f'mkdir /mnt/nfs; mount -o uid={os.getuid()},gid={os.getgid()} 10.0.2.2:{share} /mnt/nfs', '^$', timeout=120)
        con.cmd('mount', rf'10\.0\.2\.2:{share} on /mnt/nfs')
        d = f'/mnt/nfs/{name}'
        out = con.cmd(f'ls {d}')
        check('nfsmount: the host\'s files listed, long names whole',
              {'a_rather_long_name.text', 'n' * 196 + '.txt', 'hello.txt', 'sub'} <= {l.strip() for l in out.splitlines()}, out)
        con.cmd(f'cat {d}/hello.txt {d}/a_rather_long_name.text {d}/n*.txt {d}/sub/inner',
                r'Hello from the host\r*\nlong\r*\ntwo hundred\r*\ninner')
        long = 'a file of a rather longer name than fourteen'
        con.cmd(f'echo made > "{d}/{long}.txt"; mkdir "{d}/a directory named at length"; '
                f'mv "{d}/{long}.txt" "{d}/a directory named at length/{long}, moved.txt"; '
                f'ls "{d}/a directory named at length"; cd "{d}/a directory named at length"; pwd; cd /',
                rf'^{long}, moved\.txt\r*\n{d}/a directory named at length\r*\n$')
        check('nfsmount: a long-named file and directory made, mv, as the host sees them',
              open(f'{run}/a directory named at length/{long}, moved.txt').read() == 'made\n', os.listdir(run))
        con.cmd(f'rm -r "{d}/a directory named at length" {d}/n*.txt; ls {d}', r'(?s)^(?!.*(nnnn|length))')
        # names past what the pool holds at once: those of what has gone make room
        for k in (1, 2):
            os.mkdir(f'{run}/big{k}')
            for j in range(60):
                open(f'{run}/big{k}/{j:03d}' + 'x' * 147, 'w').close()
            time.sleep(4)
            out = con.cmd(f'ls {d}/big{k} | wc; ls {d}/big{k} | tail -1')
            check(f'nfsmount: 60 names of 150 characters, the {"first" if k == 1 else "second"} time',
                  re.search(r'^ *60 ', out) and '059' + 'x' * 147 in out, out)
            subprocess.run(['rm', '-r', f'{run}/big{k}'], check=True)
        t = time.time()
        con.cmd(f'cp /bin/basic {d}/basic; echo more >> {d}/hello.txt', '^$', timeout=300)
        t = time.time() - t
        basic = open('build/cmd/basic', 'rb').read()
        got = open(f'{run}/basic', 'rb').read()
        check(f'nfsmount: a program written there arrives whole, {len(basic) / t / 1000:.1f} KB/s',
              got == basic, (len(got), len(basic)))
        check('nfsmount: >> appends', open(f'{run}/hello.txt').read() == 'Hello from the host\nmore\n')
        t = time.time()
        con.cmd(f'cp {d}/basic {d}/back', '^$', timeout=300)
        t = time.time() - t
        check(f'nfsmount: read and written again, the same, {len(basic) / t / 1000:.1f} KB/s',
              open(f'{run}/back', 'rb').read() == basic)
        con.cmd(f'rm {d}/back', '^$')
        con.cmd(f'ls -l {d}/hello.txt', r' 25 ')
        con.cmd(f'mkdir {d}/newdir; mv {d}/basic {d}/newdir/basic2; ls {d}/newdir', r'^basic2\r*\n$')
        check('nfsmount: mkdir, and mv into it', os.path.isfile(f'{run}/newdir/basic2') and not os.path.exists(f'{run}/basic'))
        con.cmd(f'mv {d}/hello.txt {d}/greeting; ls {d}', r'(?s)greeting(?!.*hello)')
        check('nfsmount: mv renames', os.path.isfile(f'{run}/greeting') and not os.path.exists(f'{run}/hello.txt'))
        con.cmd(f'chmod 600 {d}/greeting; echo short > {d}/greeting; cat {d}/greeting', r'^short\r*\n$')
        check('nfsmount: chmod, and > truncates',
              os.stat(f'{run}/greeting').st_mode & 0o777 == 0o600 and open(f'{run}/greeting').read() == 'short\n',
              (oct(os.stat(f'{run}/greeting').st_mode), open(f'{run}/greeting').read()))
        con.cmd(f'rm {d}/newdir/basic2; rmdir {d}/newdir; rm {d}/sub/inner; rmdir {d}/sub; ls {d}', r'(?s)^(?!.*(newdir|sub))')
        check('nfsmount: rm and rmdir', not os.path.exists(f'{run}/newdir') and not os.path.exists(f'{run}/sub'))
        con.cmd(f'rmdir {d}/nosuch', 'no such file')
        open(f'{run}/later.txt', 'w').write('made on the host\n')
        time.sleep(3)
        con.cmd(f'cat {d}/later.txt', 'made on the host')
        check('nfsmount: a file made on the host meanwhile is found', True)
        # through a relay that loses connections and answers
        relay = Relay()
        relay.down = True
        t = time.time()
        con.cmd(f'mkdir /mnt/r; mount -o port={relay.port},uid=0 10.0.2.2:{share} /mnt/r', 'nfsmount: .*refused')
        check('nfsmount: a mount the server does not answer fails at once', time.time() - t < 10, time.time() - t)
        relay.down = False
        con.cmd(f'mount -o port={relay.port},uid={os.getuid()},gid={os.getgid()} 10.0.2.2:{share} /mnt/r', '^$', timeout=120)
        r = f'/mnt/r/{name}'
        relay.cut()
        con.cmd(f'cat {r}/greeting', r'^short')
        check('nfsmount: a lost connection is made again', True)
        relay.down = True
        relay.cut()
        relay.threading.Timer(20, lambda: setattr(relay, 'down', False)).start()
        t = time.time()
        con.cmd(f'cat {r}/later.txt', 'made on the host', timeout=180)
        t = time.time() - t
        check(f'nfsmount: a server away for 20 s is waited for ({t:.0f} s)', t > 15, t)
        con.send(f'cp /bin/basic {r}/big\r')
        for i in range(3):
            time.sleep(2)
            relay.cut()
        con.expect(rb'# $', 300)
        check('nfsmount: a copy cut three times arrives whole', open(f'{run}/big', 'rb').read() == basic)
        relay.lose = {12}               # REMOVE
        con.cmd(f'rm {r}/later.txt {r}/big; ls {r}', r'(?s)^(?!.*(later|big))')
        relay.lose = {9}                # MKDIR
        con.cmd(f'mkdir {r}/made; ls {r}', 'made')
        relay.lose = {8}                # CREATE
        con.cmd(f'echo new > {r}/new.txt; cat {r}/new.txt', r'^new')
        relay.lose = {14, 15}           # LINK, or RENAME
        con.cmd(f'mv {r}/new.txt {r}/made/moved; ls {r}/made', r'^moved')
        check('nfsmount: rm, mkdir, a new file and mv done once, their answers lost',
              relay.lost == 4 and not os.path.exists(f'{run}/later.txt') and os.path.isdir(f'{run}/made') and
              open(f'{run}/made/moved').read() == 'new\n' and not os.path.exists(f'{run}/new.txt'),
              (relay.lost, os.listdir(run)))
        con.cmd('umount /mnt/r', '^$')
        con.cmd(f'mount -o owner=guest 10.0.2.2:{share} /mnt/r; ls -ld /mnt/r/{name}/made', r'^d\S+ +\d+ guest ')
        con.send('su guest\r')
        con.expect(rb'\$ $')
        con.send(f'echo by guest > /mnt/r/{name}/made/g\r')
        con.expect(rb'\$ $')
        con.send('exit\r')
        con.expect(rb'# $')
        con.cmd(f'cat /mnt/r/{name}/made/g', r'by guest')
        check('nfsmount: owner= gives the files to another user, who may write', open(f'{run}/made/g').read() == 'by guest\n')
        con.cmd('umount /mnt/r', '^$')
        # config's Mounts page, and mount -a at boot, while the server is away
        opts = f'port={relay.port},uid={os.getuid()},gid={os.getgid()}'
        con.send('config\r')
        con.expect(rb'config - TCP/IP')
        for k in ['\r'] + ['\x1b[B'] * 6 + ['\r'] + ['\t'] * 3 + ['\r', f'10.0.2.2:{share}', '\r', '\x1b[B', '\r', '/mnt/boot', '\r',
                                  '\x1b[B', '\r', opts, '\r', 's']:
            con.send(k)
            time.sleep(0.3)
        con.expect(rb'saved; the changes take effect')
        con.send('q')
        con.expect(rb'# $')
        con.cmd('ls -l /etc/mounts; cat /etc/mounts', rf'-rw------- .*\n(?s:.*)\n10\.0\.2\.2:{share} /mnt/boot {opts}\r*\n')
        con.cmd('cat /etc/rc', r'\nmount -a &\r*\n# --- end config ---')
        check('config: a mount on the Mounts page goes in /etc/mounts, root only, and mount -a in /etc/rc', True)
        relay.down = True
        relay.cut()
        con.cmd('mount -a &', '')
        time.sleep(15)
        con.cmd('mount', r'(?s)^(?!.*/mnt/boot)')
        relay.down = False
        time.sleep(12)
        con.cmd(f'mount; cat /mnt/boot/{name}/made/moved', rf'10\.0\.2\.2:{share} on /mnt/boot(?s:.*)\nnew')
        check('mount -a: a mount the server was not there for is made once it is', True)
        con.cmd('mount -a; mount', rf'^(?s:(?!.*/mnt/boot.*/mnt/boot).)*$')
        check('mount -a: what is mounted already is left', True)
        con.cmd('umount /mnt/boot', '^$')
        con.cmd('umount /mnt/nfs; mount', r'(?s)^(?!.*nfs)')
        con.cmd('ls /mnt/nfs', '^$')
        check('nfsmount: umount', True)
        # the BBS, with names this long (up to 63 characters), by FILES.BBS or not; last, as nfsmount's name pool is nearly full before
        bbsinstall(con)
        con.cmd(f'mkdir /mnt/bbsnfs; mount -o owner=bbs,uid={os.getuid()},gid={os.getgid()} 10.0.2.2:{share} /mnt/bbsnfs',
                '^$', timeout=120)
        lp = f'/mnt/bbsnfs/{name}'
        con.cmd(f"echo 'D | Long names | | {lp} | 0 | 0' | bbsadm -a", r'added area: Long names: 1 files added, 1 described')
        con.cmd('ls -l /bbs/files', r'(?s)-rw------- +1 bbs +144 .* 01\.fl')
        check('bbsadm -a: a file name of 23 characters is listed from FILES.BBS, and only what it names', True)
        # callers: the list, a download and an upload, long names whole
        con.cmd('telnetd -b -u bbs -l /bin/bbs 8080', '^$')
        a = Caller('ann', web2port)
        bbsjoin(a, 'Ann')
        out = a.do('', 'f', 'Number to open', '2\r', r'Long names.*\): \S*$', 'l', r'Long names.*\): \S*$', None).string
        plain = re.sub(rb'\x1b\[[\d;]*m', b'', out).replace(b'\r', b'')
        check('the BBS lists a long name on a line of its own, with what FILES.BBS says under it',
              re.search(rb'  1  a_rather_long_name\.text\n +\d+ .*\n? *Said at length', plain) or
              re.search(rb'  1  a_rather_long_name\.text\n.*Said at length', plain), plain)
        a.do('', 'd', 'Download which', '1\r', 'none:', 'y', 'Start receiving now.*\n', None)
        got = yrecv(a)
        check('a long name is sent whole by YMODEM', got == [('a_rather_long_name.text', b'long\n')], got)
        a.do('Done', None, r'Long names.*\): \S*$', 'q', MAIN, None)
        up = os.urandom(3000)
        o = Caller('op', web2port)
        o.do('or NEW:', 'operator\r', 'Password:', 'secret\r', 'Press a key', ' ', MAIN, None)
        o.do('', 'f', 'Number to open', '2\r', r'Long names.*\): \S*$', 'u', 'none:', 'y', 'Start sending now.*\n', None)
        ysend(o, 'an_uploaded_file_with_a_long_name_of_forty.bin', up)
        o.do('Received', None, 'Describe it:', 'Sent at length\r', r'Long names.*\): \S*$', 'q', MAIN, None)
        time.sleep(2)
        check('an upload with a long name goes to a disk that keeps it, whole',
              open(f'{run}/an_uploaded_file_with_a_long_name_of_forty.bin', 'rb').read() == up)
        con.cmd('ls /bbs/hold/01', r'^(?!(?s:.*)\.bin)')
        a.do('', 'f', 'Number to open', '2\r', r'Long names.*\): \S*$', 'd', 'Download which', '2\r', 'none:', 'y', 'Start receiving now.*\n', None)
        got = yrecv(a)
        check('and a caller takes it back', got == [('an_uploaded_file_with_a_long_name_of_forty.bin', up)], [(n, len(x)) for n, x in got])
        a.do('Done', None, r'Long names.*\): \S*$', 'q', MAIN, None)
        a.close()
        o.close()
        # an area's list as it was kept before names could be long (96-byte records, in NN.dat and NN.txt)
        # is made over once: NN.fl and NN.ab, and a mark
        def l32(v):
            return struct.pack('<HH', v >> 16, v & 0xffff)        # the PDP-11 keeps the high word first
        def old(name, by, desc, size, date, downs, flags):
            return (name.encode().ljust(16, b'\0') + by.encode().ljust(24, b'\0') + desc.encode().ljust(44, b'\0') +
                    l32(size) + l32(date) + struct.pack('<HBB', downs, flags, 0))
        open(f'{run}/05.dat', 'wb').write(old('old1.bin', 'Sysop', 'first one', 1234, 1700000000, 3, 1) + bytes(96) +
                                          old('old3.txt', 'Ann', 'third', 77, 1700000001, 0, 3))
        open(f'{run}/05.txt', 'wb').write(b'old1.bin'.ljust(16, b'\0') + b'more about the first'.ljust(240, b'\0'))
        time.sleep(4)
        con.cmd(f'cp {lp}/05.dat {lp}/05.txt /bbs/files; chown bbs /bbs/files/05.dat /bbs/files/05.txt; rm /bbs/files/v2; bbsadm -m', '^$', timeout=120)
        con.cmd(f'ls -l /bbs/files', r'(?s)^(?!.*05\.(dat|txt))(?=.*432 .* 05\.fl)(?=.*304 .* 05\.ab)(?=.* v2)')
        con.cmd(f'cp /bbs/files/05.fl /bbs/files/05.ab {lp}', '^$')
        fl, ab = open(f'{run}/05.fl', 'rb').read(), open(f'{run}/05.ab', 'rb').read()
        def new(r):
            n, by, desc = r[:64].rstrip(b'\0'), r[64:88].rstrip(b'\0'), r[88:132].rstrip(b'\0')
            hi, lo, dhi, dlo, downs, flags = struct.unpack('<HHHHHB', r[132:143])
            return n, by, desc, hi << 16 | lo, dhi << 16 | dlo, downs, flags
        recs = [new(fl[i:i + 144]) for i in range(0, len(fl), 144)]
        check('an area\'s list is made over from the old records, whole', len(fl) == 432 and recs == [
            (b'old1.bin', b'Sysop', b'first one', 1234, 1700000000, 3, 1), (b'', b'', b'', 0, 0, 0, 0),
            (b'old3.txt', b'Ann', b'third', 77, 1700000001, 0, 3)], recs)
        check('and what FILES.BBS said at more length', len(ab) == 304 and ab[:8] == b'old1.bin' and ab[64:84] == b'more about the first', ab[:100])
        con.cmd('umount /mnt/bbsnfs', '^$')
        con.send('halt\r')
        con.expect(rb'system halted')
    finally:
        shutil.rmtree(run, ignore_errors=True)

class MiniFtp:
    """A small FTP server on 127.0.0.1 serving a directory, for ftpmount: passive
    only, MLSD (or, mlsd=False, only a Unix LIST), REST, STOR, APPE, DELE, MKD, RMD,
    RNFR, RNTO, SIZE and SITE CHMOD.  drop() cuts every control connection."""
    def __init__(self, root, mlsd=True):
        import threading
        self.root, self.mlsd, self.log, self.conns = root, mlsd, [], []
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(('127.0.0.1', 0))
        self.srv.listen(8)
        self.port = self.srv.getsockname()[1]
        self.threading = threading
        threading.Thread(target=self.accept, daemon=True).start()

    def accept(self):
        while True:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            self.conns.append(c)
            self.threading.Thread(target=self.session, args=(c,), daemon=True).start()

    def drop(self):
        for c in self.conns:
            try:
                c.shutdown(socket.SHUT_RDWR)
                c.close()
            except OSError:
                pass
        self.conns = []

    def close(self):
        self.drop()
        self.srv.close()

    def real(self, p):
        return os.path.normpath(os.path.join(self.root, p.lstrip('/')))

    def listing(self, d):
        out = []
        for n in sorted(os.listdir(d)):
            st = os.stat(os.path.join(d, n))
            isdir = os.path.isdir(os.path.join(d, n))
            t = time.gmtime(st.st_mtime)
            if self.mlsd:
                out.append(f'type={"dir" if isdir else "file"};size={st.st_size};modify={time.strftime("%Y%m%d%H%M%S", t)};'
                           f'UNIX.mode={st.st_mode & 0o777:04o}; {n}')
            else:
                perm = ''.join('rwx'[i % 3] if st.st_mode >> (8 - i) & 1 else '-' for i in range(9))
                out.append(f'{"d" if isdir else "-"}{perm}   1 ftp ftp {st.st_size:>10} {time.strftime("%b", t)} '
                           f'{t.tm_mday:2d} {time.strftime("%H:%M", t)} {n}')
        return ''.join(l + '\r\n' for l in out).encode('latin1')

    def session(self, c):
        f = c.makefile('rb')
        def send(s):
            c.sendall(s.encode('latin1') + b'\r\n')
        send('220 mini ready')
        data = None
        rest = 0
        rnfr = None
        try:
            while True:
                l = f.readline()
                if not l:
                    return
                l = l.decode('latin1').rstrip('\r\n')
                verb, _, arg = l.partition(' ')
                verb = verb.upper()
                self.log.append((verb, arg))
                if verb == 'USER':
                    send('331 password please')
                elif verb == 'PASS':
                    send('230 in')
                elif verb in ('TYPE', 'NOOP'):
                    send('200 ok')
                elif verb == 'FEAT':
                    send('211-Features:\r\n MLSD\r\n REST STREAM\r\n211 End' if self.mlsd else '211 none')
                elif verb in ('EPSV', 'PASV'):
                    if data:
                        data.close()
                    data = socket.socket()
                    data.bind(('127.0.0.1', 0))
                    data.listen(1)
                    p = data.getsockname()[1]
                    send(f'229 Entering Extended Passive Mode (|||{p}|)' if verb == 'EPSV'
                         else f'227 Entering Passive Mode (127,0,0,1,{p >> 8},{p & 255})')
                elif verb == 'REST':
                    rest = int(arg)
                    send('350 ok')
                elif verb in ('LIST', 'MLSD', 'RETR', 'STOR', 'APPE'):
                    path = self.real(arg)
                    if not data or (verb == 'MLSD' and not self.mlsd):
                        send('500 no' if not self.mlsd and verb == 'MLSD' else '425 no data connection')
                        continue
                    if verb in ('LIST', 'MLSD') and not os.path.isdir(path) or verb == 'RETR' and not os.path.isfile(path):
                        send('550 not there')
                        continue
                    if verb in ('STOR', 'APPE') and not os.path.isdir(os.path.dirname(path)):
                        send('553 no')
                        continue
                    send('150 here it comes')
                    d, _ = data.accept()
                    data.close()
                    data = None
                    try:
                        if verb in ('LIST', 'MLSD'):
                            d.sendall(self.listing(path))
                        elif verb == 'RETR':
                            with open(path, 'rb') as fh:
                                fh.seek(rest)
                                while True:
                                    b = fh.read(8192)
                                    if not b:
                                        break
                                    d.sendall(b)
                        else:
                            with open(path, 'ab' if verb == 'APPE' else 'r+b' if rest and os.path.exists(path) else 'wb') as fh:
                                if verb == 'STOR':
                                    fh.seek(rest)
                                while True:
                                    b = d.recv(8192)
                                    if not b:
                                        break
                                    fh.write(b)
                        d.close()
                        send('226 done')
                    except OSError:
                        send('426 cut short')
                    rest = 0
                elif verb == 'DELE':
                    try:
                        os.remove(self.real(arg))
                        send('250 gone')
                    except OSError:
                        send('550 no')
                elif verb == 'RMD':
                    try:
                        os.rmdir(self.real(arg))
                        send('250 gone')
                    except OSError:
                        send('550 no')
                elif verb == 'MKD':
                    try:
                        os.mkdir(self.real(arg))
                        send(f'257 "{arg}" made')
                    except OSError:
                        send('550 no')
                elif verb == 'RNFR':
                    rnfr = self.real(arg)
                    send('350 to what')
                elif verb == 'RNTO':
                    try:
                        os.rename(rnfr, self.real(arg))
                        send('250 renamed')
                    except (OSError, TypeError):
                        send('550 no')
                elif verb == 'SIZE':
                    send(f'213 {os.path.getsize(self.real(arg))}' if os.path.isfile(self.real(arg)) else '550 no')
                elif verb == 'SITE' and arg.upper().startswith('CHMOD '):
                    m, _, n = arg[6:].partition(' ')
                    os.chmod(self.real(n), int(m, 8))
                    send('200 done')
                elif verb == 'QUIT':
                    send('221 bye')
                    return
                else:
                    send('502 no such command')
        except OSError:
            pass
        finally:
            c.close()

def ftpmounttest():
    """ftpmount: a directory a small FTP server of this machine holds, through simh's NAT."""
    global sim
    if not wire:
        return print('skip  ftpmount: this simh has no Ethernet support')
    run = tempfile.mkdtemp(prefix='ftpm')
    ftp = MiniFtp(run)
    try:
        open(f'{run}/hello.txt', 'w').write('Hello from the host\n')
        open(f'{run}/{"n" * 196}.txt', 'w').write('two hundred\n')
        os.mkdir(f'{run}/sub dir')
        open(f'{run}/sub dir/inner', 'w').write('inner\n')
        con = sim = Console()
        con.login('root', 'root')
        con.expect(rb'# $')
        con.cmd('modload /lib/xu.mod && netd', '^$')
        con.cmd(f'mkdir /mnt/ftp; mount ftp://10.0.2.2:{ftp.port}/ /mnt/ftp', '^$', timeout=120)
        con.cmd('mount', rf'ftp://10\.0\.2\.2:{ftp.port}/ on /mnt/ftp')
        d = '/mnt/ftp'
        out = con.cmd(f'ls {d}')
        check('ftpmount: the server\'s files listed, long names and spaces whole',
              {'hello.txt', 'n' * 196 + '.txt', 'sub dir'} <= {l.strip() for l in out.splitlines()}, out)
        con.cmd(f'cat {d}/hello.txt {d}/n*.txt "{d}/sub dir/inner"', r'Hello from the host\r*\ntwo hundred\r*\ninner')
        con.cmd(f'ls -l {d}/hello.txt', r'^-rw-\S+ +1 root +20 ')
        basic = open('build/cmd/basic', 'rb').read()
        t = time.time()
        con.cmd(f'cp /bin/basic {d}/basic; echo more >> {d}/hello.txt', '^$', timeout=300)
        t = time.time() - t
        check(f'ftpmount: a program written there arrives whole, {len(basic) / t / 1000:.1f} KB/s',
              open(f'{run}/basic', 'rb').read() == basic)
        check('ftpmount: >> appends', open(f'{run}/hello.txt').read() == 'Hello from the host\nmore\n')
        t = time.time()
        con.cmd(f'cp {d}/basic {d}/back', '^$', timeout=300)
        check(f'ftpmount: read and written again, the same, {len(basic) / (time.time() - t) / 1000:.1f} KB/s',
              open(f'{run}/back', 'rb').read() == basic)
        con.cmd(f'rm {d}/back', '^$')
        con.cmd(f'echo short > {d}/hello.txt; cat {d}/hello.txt', r'^short\r*\n$')
        check('ftpmount: > truncates', open(f'{run}/hello.txt').read() == 'short\n')
        con.cmd(f'mkdir {d}/newdir; mv {d}/basic {d}/newdir/basic2; ls {d}/newdir', r'^basic2\r*\n$')
        check('ftpmount: mkdir, and mv into it', os.path.isfile(f'{run}/newdir/basic2') and not os.path.exists(f'{run}/basic'))
        con.cmd(f'chmod 600 {d}/hello.txt', '^$')
        check('ftpmount: chmod', os.stat(f'{run}/hello.txt').st_mode & 0o777 == 0o600)
        con.cmd(f'rm {d}/newdir/basic2; rmdir {d}/newdir; rm "{d}/sub dir/inner"; rmdir "{d}/sub dir"; ls {d}', r'(?s)^(?!.*(newdir|sub))')
        check('ftpmount: rm and rmdir', not os.path.exists(f'{run}/newdir') and not os.path.exists(f'{run}/sub dir'))
        con.cmd(f'cat {d}/nosuch', 'no such file')
        open(f'{run}/later.txt', 'w').write('made on the host\n')
        con.cmd(f'cat {d}/later.txt', 'no such file')
        con.cmd(f'ls {d}', 'later.txt')
        con.cmd(f'cat {d}/later.txt', 'made on the host')
        check('ftpmount: a file made on the host meanwhile is found when listed, and not before', True)
        ftp.drop()
        con.cmd(f'cat {d}/later.txt', 'made on the host', timeout=120)
        check('ftpmount: a connection the server dropped is made again', True)
        con.cmd(f'echo a > {d}/one; echo b > {d}/two; cat {d}/one {d}/two', r'^a\r*\nb')
        check('ftpmount: two files made one after another', open(f'{run}/one').read() == 'a\n' and open(f'{run}/two').read() == 'b\n')
        con.cmd('umount /mnt/ftp; mount', r'(?s)^(?!.*ftp)')
        check('ftpmount: umount', True)
        # a server with no MLSD: LIST in the Unix form
        ftp.mlsd = False
        con.cmd(f'mount -o user=me,pass=secret ftp://10.0.2.2:{ftp.port}/ /mnt/ftp; ls -l /mnt/ftp', r'(?s)hello\.txt.*later\.txt')
        out = con.cmd('ls /mnt/ftp')
        check('ftpmount: LIST where there is no MLSD', 'later.txt' in out and ('n' * 196 + '.txt') in out and
              ('LIST', '/') in ftp.log and ('USER', 'me') in ftp.log and ('PASS', 'secret') in ftp.log, out)
        con.cmd('umount /mnt/ftp', '^$')
        con.send('halt\r')
        con.expect(rb'system halted')
    finally:
        ftp.close()
        shutil.rmtree(run, ignore_errors=True)


def tlstest():
    """The bearssl package: pkg install it from a web server here, then tget https from a TLS server here
    (a CA and a certificate made by openssl): good, a wrong name, an untrusted CA, and -k."""
    global sim
    import http.server, ssl, threading, functools
    if not wire:
        return print('skip  tls: this simh has no Ethernet support')
    if not os.path.exists('build/pkg/bearssl-0.6.pkg'):
        return print('skip  tls: make bearssl-pkg first')
    d = f'{tmp}/tls'
    os.makedirs(d)
    def ossl(*a):
        subprocess.run(['openssl', *a], cwd=d, check=True, capture_output=True)
    open(f'{d}/ext', 'w').write('subjectAltName=DNS:tls.test\nbasicConstraints=CA:FALSE\nkeyUsage=digitalSignature\n')
    seen, names = [], []
    def sni(sock, name, c):
        names.append(name)
    def server(kind, cipher, digest='sha256', tag=None):
        """A CA and a server certificate of this kind (ec or rsa), a TLS 1.2 server here; its port."""
        tag = tag or kind
        genkey = ['ecparam', '-name', 'prime256v1', '-genkey', '-noout', '-out'] if kind == 'ec' else ['genrsa', '-out']
        tail = [] if kind == 'ec' else ['2048']
        ossl(*genkey, f'{tag}-ca.key', *tail)
        ossl('req', '-new', '-x509', '-key', f'{tag}-ca.key', '-' + digest, '-days', '30', '-subj', '/CN=Test CA', '-out', f'{tag}-ca.pem',
             '-addext', 'basicConstraints=critical,CA:TRUE', '-addext', 'keyUsage=critical,keyCertSign')
        ossl(*genkey, f'{tag}-srv.key', *tail)
        ossl('req', '-new', '-key', f'{tag}-srv.key', '-subj', '/CN=tls.test', '-out', f'{tag}-srv.csr')
        ossl('x509', '-req', '-in', f'{tag}-srv.csr', '-CA', f'{tag}-ca.pem', '-CAkey', f'{tag}-ca.key', '-CAcreateserial', '-days', '30',
             '-' + digest, '-extfile', 'ext', '-out', f'{tag}-srv.pem')
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.minimum_version = ctx.maximum_version = ssl.TLSVersion.TLSv1_2
        ctx.set_ciphers(cipher)
        ctx.load_cert_chain(f'{d}/{tag}-srv.pem', f'{d}/{tag}-srv.key')
        ctx.sni_callback = sni
        ls = socket.socket()
        ls.bind(('127.0.0.1', 0))
        ls.listen(4)
        def serve():
            while True:
                try:
                    c, _ = ls.accept()
                    c = ctx.wrap_socket(c, server_side=True)
                    req = c.recv(2000)
                    seen.append((c.cipher(), c.version(), names[-1] if names else None, req.split(b'\r\n')[0]))
                    c.sendall(b'HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nhello over tls\n' + b'x' * 3000 + b'\n')
                    c.close()
                except (ssl.SSLError, OSError):
                    continue
        threading.Thread(target=serve, daemon=True).start()
        return ls.getsockname()[1]
    tlsport = server('ec', 'ECDHE-ECDSA-CHACHA20-POLY1305')
    rsaport = server('rsa', 'ECDHE-RSA-CHACHA20-POLY1305')
    gcmport = server('ec', 'ECDHE-ECDSA-AES128-GCM-SHA256', tag='ecgcm')
    s384port = server('ec', 'ECDHE-ECDSA-CHACHA20-POLY1305', digest='sha384', tag='ec384')
    class Q(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *a):
            pass
    hs = http.server.ThreadingHTTPServer(('127.0.0.1', 0), functools.partial(Q, directory='build/pkg'))
    threading.Thread(target=hs.serve_forever, daemon=True).start()
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('modload /lib/xu.mod && netd', '^$')
    con.cmd('date ' + time.strftime('%Y%m%d%H%M%S', time.gmtime()), None)
    con.cmd(f'echo http://10.0.2.2:{hs.server_address[1]} > /etc/pkg/sources.list', '^$')
    con.cmd('pkg update && pkg install bearssl', r'(?s)bearssl', timeout=300)
    con.cmd('ls -l /bin/tget /bin/tlsd /lib/libtls.a /usr/include/tls.h /etc/ssl/ca.pem', r'(?s)tget.*tlsd.*libtls.a.*tls.h.*ca.pem')
    con.cmd('pkg owns /bin/tlsd', 'bearssl')
    con.cmd('tlskat', r'(?s)enc64le.*shift right 32: ok.*sha256: ok.*hmac-sha256: ok.*chacha20: ok.*tag: ok.*aes-128 ctr: ok.*gcm text: ok.*gcm tag: ok.*ecdh: ok.*all ok', timeout=600)
    if os.environ.get('TLSDBG'):         # a command to try by hand, then stop
        print(con.cmd(os.environ['TLSDBG'], None, timeout=300))
        return con.send('halt\r')
    con.cmd('echo > /tmp/ca.pem', '^$')
    for line in [l for n in ('ec', 'rsa', 'ecgcm', 'ec384') for l in open(f'{d}/{n}-ca.pem').read().splitlines()]:
        con.cmd(f'echo {line} >> /tmp/ca.pem', '^$')
    url = f'https://10.0.2.2:{tlsport}/hello'
    t0 = time.time()
    out = con.cmd(f'tget -c /tmp/ca.pem -s tls.test {url} | head -3; echo rc=$?', r'(?s)hello over tls', timeout=900)
    secs = time.time() - t0
    check('tget: the page, whole headers dropped', 'HTTP/1.0' not in out and 'hello over tls' in out, out)
    print(f'      first https fetch: {secs:.0f} s')
    check('the server saw TLS 1.2, ChaCha20, the name asked for, a GET',
          seen and seen[-1][1] == 'TLSv1.2' and 'CHACHA20' in seen[-1][0][0] and seen[-1][2] == 'tls.test'
          and seen[-1][3] == b'GET /hello HTTP/1.0', seen)
    out = con.cmd(f'tget -c /tmp/ca.pem -s tls.test https://10.0.2.2:{rsaport}/rsa | head -1', r'(?s)hello over tls', timeout=900)
    check('an RSA certificate and key exchange signature', seen[-1][0][0] == 'ECDHE-RSA-CHACHA20-POLY1305' and seen[-1][3] == b'GET /rsa HTTP/1.0', seen)
    out = con.cmd(f'tget -c /tmp/ca.pem -s tls.test https://10.0.2.2:{gcmport}/gcm | head -1', r'(?s)hello over tls', timeout=900)
    check('AES-128-GCM', seen[-1][0][0] == 'ECDHE-ECDSA-AES128-GCM-SHA256' and seen[-1][3] == b'GET /gcm HTTP/1.0', seen)
    out = con.cmd(f'tget -c /tmp/ca.pem -s tls.test https://10.0.2.2:{s384port}/s384 | head -1', r'(?s)hello over tls', timeout=900)
    check('a certificate signed with SHA-384', seen[-1][3] == b'GET /s384 HTTP/1.0', seen)
    out = con.cmd(f'tget -c /tmp/ca.pem -s tls.test {url} | wc', r'\d+', timeout=900)
    check('tget: all of it (3000 bytes and more, in several records)', int(out.split()[-1]) >= 3000 + 14, out)
    out = con.cmd(f'tget -c /tmp/ca.pem -s other.test {url}; echo rc=$?', r'rc=1', timeout=900)
    check('a certificate for another name is refused', 'another name' in out and 'hello' not in out, out)
    out = con.cmd(f'tget -s tls.test {url}; echo rc=$?', r'rc=1', timeout=900)
    check('an untrusted CA is refused', 'not trusted' in out and 'hello' not in out, out)
    out = con.cmd(f'tget -k {url}; echo rc=$?', r'hello over tls(?s:.*)rc=0', timeout=900)
    out = con.cmd('date 203501010000; ' + f'tget -c /tmp/ca.pem -s tls.test {url}; echo rc=$?', r'rc=1', timeout=900)
    check('an expired certificate is refused', 'expired' in out and 'hello' not in out, out)
    con.send('halt\r')
    con.expect(rb'system halted')

def ftptest():
    """ftpd from the host through simh's NAT, ftp to it and to a server of the host's."""
    global sim
    import ftplib, io, threading
    if not wire:
        return print('skip  ftp: this simh has no Ethernet support')
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd(f'modload /lib/xu.mod && netd && ftpd -P {ftpd0}-{ftpd0 + 3}', '^$')
    con.cmd('mkdir /tmp/f; chmod 777 /tmp/f', '^$')
    def call(user='guest', pw='guest'):
        for i in range(20):
            try:
                f = ftplib.FTP()
                f.connect('127.0.0.1', web2port, timeout=60)
                break
            except (OSError, EOFError):
                time.sleep(1)
        if user:
            f.login(user, pw)
        return f
    def no(code, f, *a):
        try:
            r = f(*a)
        except ftplib.Error as e:
            r = str(e)
            if r.startswith(code):
                return True
        print(r)
        return False
    check('ftpd: a wrong password, root and a command before login are refused',
          no('530', call, 'guest', 'wrong') and no('530', call, 'root', 'root') and no('530', call(None).sendcmd, 'PWD'))
    f = call()
    check('ftpd: a user starts at home', f.pwd() == '/home/guest', f.pwd())
    f.cwd('/tmp/f')
    every = bytes(range(256)) * 200 + b'\r\r\n\n\r'
    f.storbinary('STOR every.bin', io.BytesIO(every))
    got = []
    f.retrbinary('RETR every.bin', got.append)
    check('ftpd: 51 KB of every byte goes and comes back', b''.join(got) == every and f.size('every.bin') == len(every))
    got = []
    f.retrbinary('RETR every.bin', got.append, rest=50000)
    check('ftpd: REST', b''.join(got) == every[50000:])
    f.storbinary('APPE every.bin', io.BytesIO(b'more'))
    f.storbinary('STOR every.bin', io.BytesIO(b'XY'), rest=10)
    got = []
    f.retrbinary('RETR every.bin', got.append)
    check('ftpd: APPE, and STOR after REST', b''.join(got) == every[:10] + b'XY' + every[12:] + b'more')
    f.storlines('STOR text', io.BytesIO(b'one\r\ntwo\r\n'))
    lines = []
    f.retrlines('RETR text', lines.append)
    f.voidcmd('TYPE I')
    check('ftpd: text has LF here and CR LF outside', lines == ['one', 'two'] and f.size('text') == 8, lines)
    con.cmd('ls -l /tmp/f', r'guest +51\d\d\d .*every\.bin\r*\n.*guest +8 .*text')
    lines = []
    f.retrlines('LIST', lines.append)
    check('ftpd: LIST', len(lines) == 2 and re.match(r'-rw-r--r-- +1 guest +\d+ +51209 \w{3} [ \d]\d \d\d:\d\d every\.bin$', lines[0]), lines)
    check('ftpd: NLST and patterns', f.nlst() == ['every.bin', 'text'] and f.nlst('*.bin') == ['every.bin']
          and f.nlst('/tmp/f/t*') == ['/tmp/f/text'] and f.nlst('-a') == ['.', '..', 'every.bin', 'text'])
    d = dict(f.mlsd())
    check('ftpd: MLSD', d['text']['size'] == '8' and d['text']['type'] == 'file' and d['.']['type'] == 'cdir'
          and f.voidcmd('MDTM text') == '213 ' + d['text']['modify'], d)
    check('ftpd: an empty list', f.nlst('*.none') == [])
    f.mkd('sub dir')
    f.rename('text', 'sub dir/t2')
    f.cwd('sub dir')
    f.sendcmd('SITE CHMOD 600 t2')
    con.cmd('ls -l "/tmp/f/sub dir"', r'^-rw-------.* t2')
    f.delete('t2')
    f.cwd('..')
    f.rmd('sub dir')
    check('ftpd: MKD RNFR RNTO CHMOD DELE RMD CDUP', f.nlst() == ['every.bin'] and f.pwd() == '/tmp/f')
    e = io.BytesIO(b'x')
    check('ftpd: the user\'s permissions hold', no('550', f.retrbinary, 'RETR /etc/shadow', print) and no('553', f.storbinary, 'STOR /etc/passwd', e)
          and no('550', f.delete, '/etc/passwd') and no('550', f.retrbinary, 'RETR /dev/null', print) and no('550', f.cwd, 'every.bin'))
    check('ftpd: a name of more than 14 characters is refused', no('553', f.storbinary, 'STOR every.binary.old', e) and no('553', f.mkd, 'a' * 15)
          and no('553', f.rename, 'every.bin', 'b' * 15))
    check('ftpd: PORT to another machine or a service is refused', no('501', f.sendcmd, 'PORT 10,0,2,9,100,0') and no('501', f.sendcmd, 'EPRT |1|10.0.2.9|9999|')
          and no('425', f.sendcmd, 'RETR every.bin'))
    # ABOR in the middle of a file
    con.cmd('cat /bin/ftp /bin/ftp /bin/ftp /bin/ftp /bin/ftp /bin/ftp /bin/ftp /bin/ftp > /tmp/f/big', '^$')
    f.voidcmd('TYPE I')
    s = f.transfercmd('RETR big')
    s.recv(2000)
    f.sock.sendall(b'\xff\xf4\xff\xf2ABOR\r\n')
    s.settimeout(30)
    n = 0
    while True:
        k = len(s.recv(65536))
        n += k
        if not k:
            break
    s.close()
    r = f.getmultiline(), f.getmultiline()
    check('ftpd: ABOR', r[0][:3] == '426' and r[1][:3] == '226' and f.pwd() == '/tmp/f' and n < f.size('big'), (r, n))
    g = call()
    check('ftpd: two callers', g.pwd() == '/home/guest' and f.pwd() == '/tmp/f')
    g.close()
    check('ftpd: FEAT, SYST and an unknown command', 'MLST' in f.sendcmd('FEAT') and 'UNIX' in f.sendcmd('SYST') and no('502', f.sendcmd, 'WHAT'))
    f.sock.sendall(b'PWD ' + b'x' * 3000 + b'\r\n')
    f.getmultiline()
    check('ftpd: a line too long does no harm', f.pwd() == '/tmp/f')
    f.quit()
    # the client, to our own server
    con.cmd('mkdir /tmp/c; cd /tmp/c; cp /tmp/f/every.bin mine.a; echo text > t.b; echo two > u.b', '^$')
    con.send('ftp 127.0.0.1\r')
    con.expect(rb'220 .*ready(?s:.*)Name \(root\): $')
    con.send('guest\r')
    con.expect(rb'Password: $')
    con.send('guest\r')
    con.expect(rb'guest logged in\.\s+ftp> $')
    def ftp(c, pat, timeout=60):
        con.send(c + '\r')
        check('ftp: ' + c, con.expect(rb'(?s)' + re.escape(c.encode()) + rb'\r*\n(?:\r\d+ KB)*(?:\r +\r)?(' + pat + rb')ftp> $', timeout))
    ftp('cd /tmp/f', b'')
    ftp('put mine.a theirs', rb'51209 bytes in .* KB/s\s+')
    ftp('get theirs back', rb'51209 bytes in .* KB/s\s+')
    ftp('ls', rb'(?s:.*) theirs\s+')
    ftp('nlist th*', rb'theirs\s+')
    ftp('ascii', b'')
    ftp('put t.b', rb'6 bytes.*')
    ftp('get t.b -', rb'text\s+')
    ftp('binary', b'')
    ftp('size t.b', rb'213 5\s+')
    ftp('get nosuch', rb'550 nosuch: .*')
    ftp('!ls', rb'back\s+mine\.a\s+t\.b\s+u\.b\s+')
    ftp('get theirs a.very.long.name', rb'.*too long.*')
    ftp('nonsense', rb'.*no such command.*')
    ftp('prompt', rb'prompt is off\s+')
    ftp('mput *.b', rb't\.b: 5 bytes.*u\.b: 4 bytes.*')
    ftp('mdelete *.b', b'')
    ftp('nlist', rb'big\s+every\.bin\s+theirs\s+')
    ftp('rename theirs t2', b'')
    ftp('delete t2', b'')
    ftp('!dd if=mine.a of=part bs=1000 count=10', rb'.*')
    ftp('put mine.a', rb'51209 bytes.*')
    ftp('reget mine.a part', rb'41209 bytes.*')
    # ^C in a transfer leaves the connection
    con.send('get big\r')
    con.expect(rb'\d+ KB')
    con.send('\x03')
    con.expect(rb'given up(?s:.*)ftp> $')
    ftp('pwd', rb'257 "/tmp/f"\s+')
    con.send('bye\r')
    con.expect(rb'# $')
    f = call()
    f.cwd('/tmp/f')
    con.cmd('cp part back /tmp/f', '^$')
    for n in ('part', 'back'):
        got = []
        f.retrbinary('RETR ' + n, got.append)
        check(f'ftp: {n} is as it was sent', b''.join(got) == every[:10] + b'XY' + every[12:] + b'more')
    f.quit()
    # a script, with active data connections
    def script(name, *ls):
        con.cmd('rm -f ' + name)
        for l in ls:
            con.cmd(f'echo {l} >> {name}')
    script('s1', 'user guest guest', 'cd /tmp/f', 'get every.bin act', 'put act act2', 'bye')
    con.cmd("ftp -An 127.0.0.1 < s1; echo status $?",
            r'(?s)51209 bytes.*51209 bytes.*status 0')
    script('s2', 'user guest guest', 'get /nosuch', 'bye')
    con.cmd('ftp -n 127.0.0.1 < s2; echo status $?', r'550(?s:.*)status 1')
    con.cmd('ftp 127.0.0.1 9 < s2; echo status $?', r'status 1')
    # a server that gives a wrong address, names with paths, and commands for the terminal
    serv = socket.socket()
    serv.bind(('127.0.0.1', 0))
    serv.listen(2)
    def server():
        c = serv.accept()[0]
        l = c.makefile('rb')
        say = lambda s: c.sendall(s.encode('latin-1') + b'\r\n')
        say('220-Hello\r\n250 of these\r\n220 \x1b[31mready')
        d = None
        for q in l:
            q = q.decode().split()
            if q[0] == 'PASV':
                d = socket.socket()
                d.bind(('127.0.0.1', 0))
                d.listen(1)
                p = d.getsockname()[1]
                say(f'227 Here (1,2,3,4,{p >> 8},{p & 255}).')
            elif q[0] in ('NLST', 'RETR'):
                say('150 so')
                k = d.accept()[0]
                k.sendall(b'../../etc/evil\r\nok.txt\r\n..\r\nmuch.too.long.name\r\n' if q[0] == 'NLST' else b'data of ' + q[1].encode())
                k.close()
                d.close()
                say('226-all\r\n226 done')
            else:
                say({'USER': '331 go on', 'QUIT': '221 bye'}.get(q[0], '230 fine'))
            if q[0] == 'QUIT':
                break
        c.close()
    threading.Thread(target=server, daemon=True).start()
    script('s3', 'user me pw', 'mget \\*', 'bye')
    con.cmd('mkdir m; cd m', '^$')
    out = con.cmd(f'ftp -n 10.0.2.2 {serv.getsockname()[1]} < ../s3; echo status $?', r'(?s)ready.*too long.*status 1')
    check('ftp: no commands reach the terminal', '\x1b[31m' not in out and '[31mready' in out, out)
    con.cmd('ls; ls /etc/evil; cat evil ok.txt; echo', r'(?s)^evil\r*\nok\.txt\r*\n.*data of \.\./\.\./etc/evildata of ok\.txt')
    con.cmd('ps', r'ftpd')
    con.send('config\r')
    con.expect(rb'config - TCP/IP(?s:.*)ftpd +off')
    for k in ['\r'] + ['\x1b[B'] * 6 + ['\r'] + ['\x1b[B'] * 4 + ['\r', 's']:
        con.send(k)
        time.sleep(0.15)
    con.expect(rb'saved; the changes take effect')
    con.send('q')
    con.expect(rb'# $')
    con.cmd('cat /etc/rc', r'\nmodload /lib/xu\.mod && netd && ftpd\r*\n')
    con.send('halt\r')
    con.expect(rb'system halted')

def telnat():
    """Telnet logins by way of simh's NAT, whose TCP is a real one."""
    global sim
    if not wire:
        return print('skip  telnet: this simh has no Ethernet support')
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('modload /lib/xu.mod && netd && telnetd; lsmod', r'1 open')
    def tel(name):
        return Tel(name, telport)
    a = tel('telnet a')
    a.expect(rb'line ttyp\d\r*\n\r*\nlogin: ')
    a.send('root\r\n')
    a.expect(rb'Password: ')
    a.send('root\r\0')
    a.expect(rb'# $')
    check('telnet login', True)
    a.cmd('echo one two', '^one two')
    editing(a)
    a.cmd('who', r'root +ttyp')
    a.cmd('ps', r'ttyp\d')
    b = tel('telnet b')
    b.login('guest', 'guest')
    b.expect(rb'\$ $')
    b.cmd('whoami; echo x > f; cat f', r'^guest\r*\nx')
    out = a.cmd('cat /etc/passwd /etc/rc; i=0; while [ $i -lt 150 ]; do echo line $i of some longer text to fill segments; i=$(expr $i + 1); done', timeout=90)
    check('150 lines arrive in order', re.findall(r'line (\d+) of', out) == [str(i) for i in range(150)], out[-300:])
    a.send('sleep 100\r')
    time.sleep(1)
    a.send('\x03')
    a.expect(rb'\^C\r*\n# $', 10)
    a.send('cat > /tmp/paste\r' + 'pasted line 00 with some padding to make it long enough to matter\r')
    for i in range(1, 40):   # the first came with the command, while the shell's editor had raw mode
        a.send('pasted line %02d with some padding to make it long enough to matter\r' % i)
    time.sleep(1)
    a.send('\x04')
    a.expect(rb'# $')
    a.cmd('wc /tmp/paste; uniq /tmp/paste | wc', r'^ +40 (?s:.*) +40 ')
    more = [tel(f'more {i}') for i in range(6)]
    for i, m in enumerate(more):
        m.login('guest', 'guest')
        m.expect(rb'\$ $')
    check('eight at once, past the old four', True)
    more[5].cmd('who | wc', r'^ +9 ')        # and the console
    for m in more:
        m.close()
    # logging out closes the connection
    b.send('echo bye; exit\r')
    b.expect(rb'\nbye\r*\n')
    b.s.settimeout(15)
    check('logout closes the connection', b.s.recv(100) == b'')
    b.close()
    # losing the connection ends the session
    a.send('sleep 777\r')
    time.sleep(1)
    a.close()
    time.sleep(4)
    con.cmd('ps', r'^(?!(?s:.*)sleep 777)')
    con.cmd('who', r'^(?!(?s:.*)ttyp)')
    for i in range(6):              # lines are reusable
        f = tel(f'again {i}')
        f.login('guest', 'guest')
        f.expect(rb'\$ $')
        f.send('exit\r')
        f.s.settimeout(15)
        while f.s.recv(100):
            pass
        f.close()
    check('six more logins one after another', True)
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    rc, out = hostfsck(disk)
    check('fsck', rc == 0, out)

def writetest():
    """--writes: where the time of writing a file goes, by dd's block size."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    def t(c):
        t0 = time.time()
        con.cmd(c, None, 900)
        return time.time() - t0
    zero = min(t('true') for _ in range(5))
    if '--rplog' in sys.argv:           # the RP06's transfers while it writes (simh's debug, from boot)
        c = 'dd if=/dev/zero of=/tmp/x bs=16k count=64'
        con.cmd(c + '; sync', None, 300)
        con.cmd('echo mark > /dev/null; sleep 1', None)
        con.cmd(c + ' conv=notrunc; sync', None, 300)
        print(f'info  log in {tmp}/../rp.log')
        return
    if '--sample' in sys.argv:          # where the machine is while it writes: PC and PSW, sampled
        c = 'dd if=/dev/zero of=/tmp/x bs=16k count=64 conv=notrunc'
        con.cmd(c.replace(' conv=notrunc', ''), None, 300)
        con.send(c + '\r')
        con.expect(re.escape(c.encode()) + rb'\r*\n')
        samples = []
        for _ in range(120):
            time.sleep(0.02)
            os.kill(sim.p.pid, 2)
            con.expect(rb'sim> ')
            con.send('ex pc\r')
            pc = int(con.expect(rb'PC:\s+([0-7]+)').group(1), 8)
            con.expect(rb'sim> ')
            con.send('ex psw\r')
            psw = int(con.expect(rb'PSW:\s+([0-7]+)').group(1), 8)
            con.expect(rb'sim> ')
            con.send('c\r')
            samples.append((pc, psw))
        con.expect(rb'(?s).*?[$#] $', 300)
        open(f'{tmp}/../pcsamples.txt', 'w').write('\n'.join(f'{pc:o} {psw:o}' for pc, psw in samples))
        print(f'info  {len(samples)} samples in {tmp}/../pcsamples.txt')
        return
    for c in ('dd if=/dev/zero of=/dev/null bs=512 count=2048', 'dd if=/dev/zero of=/dev/null bs=16k count=64',
              'dd if=/dev/zero of=/tmp/x bs=512 count=2048', 'dd if=/dev/zero of=/tmp/x bs=4k count=256',
              'dd if=/dev/zero of=/tmp/x bs=16k count=64', 'dd if=/dev/zero of=/tmp/x bs=16k count=64 conv=notrunc',
              'sync', 'cat /tmp/x > /dev/null', 'cat /tmp/x > /dev/null', 'sleep 5', 'cat /tmp/x > /dev/null',
              'cp /tmp/x /tmp/y', 'rm /tmp/x /tmp/y', 'sync'):
        print(f'info  {t(c) - zero:6.2f} s  {c}')

def extprof():
    """--part --extprof [--dir=/e4]: where the time of copying 1 MB onto an
    ext filesystem goes.  simh is stopped at random and its PC, PSW and the
    kernel's cur (whose process runs) are read; extmount's own PCs are named
    from a copy of it linked with its symbols, the kernel's from build/unix."""
    global sim
    nm = os.path.abspath('toolchain/bin/pdp11-aout-nm')
    sym = f'{tmp}/extmount.sym'
    subprocess.run(['toolchain/bin/pdp11-aout-ld', '-z', '-Ttext', '0', '-e', '_start', '-o', sym, 'build/lib/crt/crt0.o',
                    'build/cmd/extmount.o', 'build/libc.a', subprocess.run([os.path.dirname(nm) + '/pdp11-aout-gcc',
                    '-msoft-float', '-print-libgcc-file-name'], capture_output=True, text=True).stdout.strip()], check=True)
    def table(path):
        t = []
        for l in subprocess.run([nm, '-n', path], capture_output=True, text=True).stdout.splitlines():
            w = l.split()
            if len(w) == 3 and w[1] in 'Tt':
                t.append((int(w[0], 16), w[2]))
        return t
    def name(t, pc):
        best = '?'
        for a, n in t:
            if a > pc:
                break
            best = n
        return best
    user, kern = table(sym), table('build/unix')
    curva = next(a for a, n in ((int(l.split()[0], 16), l.split()[2]) for l in subprocess.run([nm, 'build/unix'],
                 capture_output=True, text=True).stdout.splitlines() if len(l.split()) == 3) if n == '_cur')
    d = next((a.split('=', 1)[1] for a in sys.argv if a.startswith('--dir=')), '/e4')
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('mkdir /mnt /e4 /e4k; mount /dev/rootp2 /mnt; mount /dev/ra0 /e4; mount /dev/rl0 /e4k', None)
    con.cmd('dd if=/dev/zero of=/m bs=1k count=1024', r'1024\+0')
    pids = {int(m.group(1)) for m in re.finditer(r'(?m)^\s*(\d+)\s.*extmount', con.cmd('ps', None))}
    c = f'for i in 1 2 3 4 5 6 7 8 9 10; do cp /m {d}/m; done'
    con.send(c + '\r')
    con.expect(re.escape(c.encode()) + rb'\r*\n')
    def ex(what):
        con.send(f'ex {what}\r')
        v = int(con.expect(rb':\s+([0-7]+)\b').group(1), 8)
        con.expect(rb'sim> ')
        return v
    samples, n = [], int(next((a.split('=', 1)[1] for a in sys.argv if a.startswith('--samples=')), '400'))
    t0 = time.time()
    for _ in range(n):
        time.sleep(0.01)
        os.kill(sim.p.pid, 2)
        con.expect(rb'sim> ')
        pc, psw = ex('pc'), ex('psw')
        cur = ex(f'-kvt {curva:o}')
        pid = ex(f'-kvt {cur + 2:o}') if cur else 0
        con.send('c\r')
        samples.append((pc, psw, pid))
    con.expect(rb'(?s).*?[$#] $', 900)
    print(f'info  {n} samples over {time.time() - t0:.1f} s; extmount pid(s) {sorted(pids)}')
    from collections import Counter
    who = Counter()
    fn = Counter()
    for pc, psw, pid in samples:
        um = psw >> 14 == 3
        if pid in pids:
            who['extmount ' + ('user' if um else 'kernel')] += 1
            fn[('U ' + name(user, pc)) if um else ('K ' + name(kern, pc))] += 1
        else:
            k = 'user' if um else 'kernel'
            who[f'pid {pid} {k}'] += 1
            if not um:
                fn['K(other) ' + name(kern, pc)] += 1
    for k, v in who.most_common():
        print(f'info  {v:4d} {100 * v / n:5.1f}%  {k}')
    print('info  --- by function')
    for k, v in fn.most_common(40):
        print(f'info  {v:4d} {100 * v / n:5.1f}%  {k}')
    open(f'{tmp}/../extprof.txt', 'w').write('\n'.join(f'{a:o} {b:o} {c}' for a, b, c in samples))
    con.cmd('umount /mnt; umount /e4; umount /e4k', None)
    con.send('halt\r')
    con.expect(rb'system halted')

def speedtest():
    """--part --speed: the same work timed on this system's own filesystem
    and on ext3, ext4 of 1 KB blocks and ext4 of 4 KB blocks, by extmount.
    Seconds of the host's, less a command's own round trip."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('mkdir /mnt /e4 /e4k; mount /dev/rootp2 /mnt; mount /dev/ra0 /e4; mount /dev/rl0 /e4k; mount', r'rl0 on /e4k')
    con.cmd('dd if=/dev/zero of=/m bs=1k count=1024', r'1024\+0')
    def t(c, n=3):
        best = None
        for _ in range(n):
            t0 = time.time()
            con.cmd(c, None, 900)
            d = time.time() - t0
            best = d if best is None or d < best else best
        return best
    zero = t('true', 5)
    rows = []
    for name, d in (('native', '/tmp'), (('ext4' if '--p2ext4' in sys.argv else 'ext3') + ' 1K', '/mnt'),
                    ('ext4 1K RA', '/e4'), ('ext4 4K', '/e4k')):
        con.cmd(f'rm -f {d}/m; mkdir {d}/s', None)
        r = {'write 1 MB': t(f'cp /m {d}/m', 1)}
        r['rewrite 1 MB'] = t(f'cp /m {d}/m', 1)
        r['read 1 MB'] = t(f'cat {d}/m > /dev/null', 2)
        t0 = time.time()
        con.cmd(f'for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30; '
                f'do echo $i > {d}/s/f$i; done', None, 900)
        r['30 files made'] = time.time() - t0
        r['ls -l of 30'] = t(f'ls -l {d}/s > /dev/null', 2)
        t0 = time.time()
        con.cmd(f'rm -r {d}/s {d}/m', None, 900)
        r['30 removed'] = time.time() - t0
        rows.append((name, {k: v - zero for k, v in r.items()}))
    keys = list(rows[0][1])
    print(f'info  one command\'s round trip: {zero:.2f} s')
    print('info  ' + 'seconds'.ljust(14) + ''.join(n.rjust(11) for n, _ in rows))
    for k in keys:
        print('info  ' + k.ljust(14) + ''.join(f'{r[k]:11.2f}' for _, r in rows))
    con.cmd('umount /mnt; umount /e4; umount /e4k', None)
    con.send('halt\r')
    con.expect(rb'system halted')

def parttest():
    """A divided root disk: the system's filesystem stays in partition 1, and
    an ext3 one in partition 2 is mounted read-only through extmount."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('df | head -2', r'rp0 +10112 ')               # resizefs at boot kept to partition 1
    con.cmd('resizefs /dev/root', r'already fills the disk, 20224 blocks|busy')
    con.cmd('part /dev/root', r'p1 +1 +20479 +9 +7f pdp11_os\r*\np2 +20480 +320190 +156 +83 Linux')
    con.cmd('mkdir /mnt; mount /dev/rootp2 /mnt; mount', r'journal replayed, 1 block\b(?s:.*)/dev/rootp2 on /mnt')
    con.cmd('cat /mnt/journal.txt /mnt/revoked.txt; ls /mnt | grep -c orphan', r'^after!\r*\nkept\r*\n0')
    out = con.cmd('ls /mnt')
    names = [n.strip() for n in out.splitlines()]
    check('ls shows the ext3 files, long names whole, the fifo hidden',
          {'hello.txt', 'big.bin', 'sub', 'link', 'lost+found', 'a very long file name.txt',
           'a very long file name.c', 'n' * 196 + '.txt'} <= set(names) and 'fifo' not in names, out)
    con.cmd('cat /mnt/hello.txt /mnt/sub/nested.txt /mnt/link; echo', r'^hello from ext3\r*\nnested\r*\nhello\.txt\r*\n$')
    con.cmd('cat "/mnt/a very long file name.txt" "/mnt/a very long file name.c"', r'^long one\r*\nlong two')
    con.cmd('cat /mnt/nnnn*; cp /mnt/nnnn* "$(echo /mnt/nnnn*).copy"; find /mnt -name "*.copy"',
            r'^two hundred\r*\n/mnt/n{196}\.txt\.copy\r*\n$')
    con.cmd('mkdir /mnt/r /mnt/r/s; cp /mnt/nnnn*.txt /mnt/r/s; cp /mnt/a* /mnt/r; rm -r /mnt/r; ls /mnt | grep -c "^r$"', r'^0')
    con.cmd('cd /mnt/sub; mkdir "a directory of a long name"; cd a*; pwd; cd /', r'^/mnt/sub/a directory of a long name\r*\n')
    con.cmd('echo x > /tmp/abcdefghijklmnopq; ls /tmp | grep abcdef; rm /tmp/abcdefghijklmn', r'^abcdefghijklmn\r*\n$')
    con.cmd('wc -c /mnt/big.bin', r'300000')
    con.cmd('cp /mnt/big.bin /big.bin', r'^$', 120)
    con.cmd('cd /mnt/sub; pwd; cd /', r'^/mnt/sub')
    # writing: files, directories, links, truncation, removal
    con.cmd('echo more >> /mnt/hello.txt; echo new > /mnt/new.txt; cat /mnt/hello.txt /mnt/new.txt',
            r'^hello from ext3\r*\nmore\r*\nnew\r*\n$')
    con.cmd('mkdir /mnt/d; echo x > /mnt/d/f; cp /big.bin /mnt/d/big2; ls /mnt/d; wc -c /mnt/d/big2',
            r'(?s)^big2\r*\nf\r*\n.*300000', 120)
    con.cmd('rmdir /mnt/d', r'not empty|exists')
    con.cmd('rm /mnt/d/f /mnt/d/big2; rmdir /mnt/d; ls /mnt | grep -c "^d$"', r'^0')
    con.cmd('ln /mnt/new.txt /mnt/new2; echo trunc > /mnt/new2; cat /mnt/new.txt; rm /mnt/new.txt; cat /mnt/new2',
            r'^trunc\r*\ntrunc\r*\n$')
    con.cmd('chmod 600 /mnt/new2; ls -l /mnt/new2', r'-rw-------')
    con.cmd('rm /mnt/link; mkdir /mnt/keep /mnt/keep/sub; cp /big.bin /mnt/keep/sub/kept.bin', r'^$', 120)
    con.cmd('umount /mnt; mount', r'^(?!.*rootp2)')
    # ext4 on the RA82: its journal replayed, then written
    out = con.cmd('mount /dev/ra0 /mnt; mount; cat /mnt/hello.txt')
    check('ext4: the journal replayed, mounted to be written', re.search(r'journal replayed, 1 block\b(?s:.*)/dev/ra0 on /mnt'
          r'(?s:.*)HELLO FROM EXT4', out) and 'read-only' not in out, out)
    con.cmd('wc -c /mnt/frag.bin /mnt/big.bin', r'816128(?s:.*)300000')
    con.cmd('cp /mnt/frag.bin /frag.bin; cp /mnt/big.bin /big4.bin', r'^$', 180)
    con.cmd('echo new > /mnt/new.txt; cp /big.bin /mnt/big2; mkdir /mnt/w; cat /mnt/new.txt; wc -c /mnt/big2',
            r'^new\r*\n(?s:.*)300000 /mnt/big2', 180)
    con.cmd('for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do echo $i > /mnt/w/f$i; done; cat /mnt/w/f20',
            r'^20\r*\n$', 120)              # past the groups mke2fs made: theirs made here
    con.cmd('s=0; while test $s -lt 180; do echo x | dd of=/mnt/holes bs=1k seek=$s conv=notrunc; '
            's=$(expr $s + 2); done; wc /mnt/holes', r'182274 /mnt/holes', 600)    # 90 extents: the tree grows, a leaf splits
    con.cmd('cp /mnt/holes /mnt/gone; wc /mnt/gone; rm /mnt/gone; echo short > /mnt/big2; cat /mnt/big2',
            r'182274(?s:.*)\nshort\r*\n$', 180)
    con.cmd('echo added > /mnt/many/added; rm /mnt/many/name5; ls /mnt/many | wc', r'^ *120 ')
    con.cmd('echo data >> /mnt/pre; echo mid | dd of=/mnt/pre bs=1k seek=10 conv=notrunc; wc /mnt/pre',
            r'10244')                         # into what fallocate left unwritten
    con.cmd('umount /mnt; mount /dev/rl0 /mnt; cp /big.bin /mnt/b; mkdir /mnt/d; echo x > /mnt/d/x; cat /mnt/hello.txt /mnt/d/x',
            r'^hello from 4 KB blocks\r*\nx\r*\n$', 180)
    con.cmd('cp /mnt/b /mnt/c; rm /mnt/b; wc -c /mnt/c; umount /mnt', r'300000', 180)
    con.cmd('mount /dev/rl1 /mnt', r'cannot read \(inline data')
    con.cmd('mount /dev/rootp3 /mnt', r'no such partition')
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    sim.p.kill()
    sim.p.wait()
    rc, out = hostfsck(disk)
    check('fsck', rc == 0, out)
    p2 = f'{disk}?offset={20480 * 512}'
    r = subprocess.run(['/usr/sbin/e2fsck', '-fn', p2], capture_output=True, text=True)
    check('e2fsck: partition 2 clean after writing', r.returncode == 0, r.stdout + r.stderr)
    def ext(cmd):
        return subprocess.run(['/usr/sbin/debugfs', '-R', cmd, p2], capture_output=True).stdout
    check('Linux reads what was written', ext('cat /keep/sub/kept.bin') == bigdata and
          ext('cat /hello.txt') == b'hello from ext3\nmore\n' and ext('cat /new2') == b'trunc\n' and
          b'new.txt' not in ext('ls /') and b'link' not in ext('ls /') and
          ext(f'cat /{"n" * 196}.txt.copy') == b'two hundred\n' and b'a directory of a long name' in ext('ls /sub'),
          ext('ls -l /'))
    sys.path.insert(0, 'tools')
    import upgrade
    got = upgrade.Image(disk).files['/big.bin'][5]
    check('big.bin came across whole', got == bigdata, len(got))
    files = upgrade.Image(disk).files
    check('ext4: one extent and an extent tree read right',
          files['/big4.bin'][5] == bigdata and files['/frag.bin'][5] == fragdata,
          (len(files['/big4.bin'][5]), len(files['/frag.bin'][5])))
    for img in (ra0, f'{tmp}/rl0.img'):
        r = subprocess.run(['/usr/sbin/e2fsck', '-fn', img], capture_output=True, text=True)
        check(f'e2fsck: ext4 {os.path.basename(img)} clean after writing', r.returncode == 0, r.stdout + r.stderr)
    def cat(img, f):
        return subprocess.run(['/usr/sbin/debugfs', '-R', f'cat {f}', img], capture_output=True).stdout
    holes = bytearray(178 * 1024 + 2)
    for i in range(0, 180, 2):
        holes[i * 1024:i * 1024 + 2] = b'x\n'
    ex = subprocess.run(['/usr/sbin/debugfs', '-R', 'ex holes', ra0], capture_output=True, text=True).stdout
    seen = {'holes': cat(ra0, '/holes') == bytes(holes), 'big2': cat(ra0, '/big2'), 'f20': cat(ra0, '/w/f20'),
            'added': cat(ra0, '/many/added'), 'name5 gone': not re.search(r'\) name5 ', subprocess.run(['/usr/sbin/debugfs', '-R', 'ls /many', ra0],
                                                                 capture_output=True, text=True).stdout),
            'pre': cat(ra0, '/pre') == b'data\n'.ljust(10240, b'\0') + b'mid\n', 'pre is': cat(ra0, '/pre')[:8],
            'gone': cat(ra0, '/gone'), 'c': cat(f'{tmp}/rl0.img', '/c') == bigdata}
    check('Linux reads the ext4 written', seen['holes'] and seen['big2'] == b'short\n' and seen['f20'] == b'20\n' and
          seen['added'] == b'added\n' and seen['name5 gone'] and seen['pre'] and seen['gone'] == b'' and seen['c'], seen)
    after = uninit(ra0)
    made = [g for g in after if 'INODE_UNINIT' in uninit_before[g] and 'INODE_UNINIT' not in after[g] and
            'BLOCK_UNINIT' in uninit_before[g] and 'BLOCK_UNINIT' not in after[g]]
    check('groups mke2fs left unmade, made here', made, (uninit_before.get(9), after.get(9)))
    check('the 90 extents: a tree two levels deep, two leaves', len(re.findall(r'^ *1/ *1 ', ex, re.M)) == 90 and
          len(re.findall(r'^ *0/ *1 ', ex, re.M)) >= 2, ex)
    # The journal: written, then the system stopped (halt kills extmount)
    # with transactions in it.  e2fsck replays it as Linux would, checking
    # its checksums; then extmount's own replay, mounted again.
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    dirs = ('/mnt', '/e4', '/e4k')
    out = con.cmd('mkdir /mnt /e4 /e4k; mount /dev/rootp2 /mnt; mount /dev/ra0 /e4; mount /dev/rl0 /e4k; mount')
    check('mounted to be written, journals and all', 'rl0 on /e4k' in out and 'read-only' not in out and
          'journal is not written' not in out, out)
    for d in dirs:
        con.cmd(f'mkdir {d}/j; echo kept > {d}/j/kept; cp /big.bin {d}/j/big; rm {d}/j/big; cp /big.bin {d}/j/big2; '
                f'mkdir {d}/j/sub; echo x > {d}/j/sub/x', r'^$', 180)
    con.cmd('sleep 3', None)                # a second with nothing asked: committed
    con.send('halt\r')
    con.expect(rb'system halted')
    sim.p.kill()
    sim.p.wait()
    rc, out = hostfsck(disk)
    check('fsck after the halt with ext mounted', rc == 0, out)
    for name, img, off in (('ext3 p2', disk, 20480 * 512), ('ext4 ra0', ra0, 0), ('ext4 rl0', f'{tmp}/rl0.img', 0)):
        cp = f'{tmp}/crash.img'
        subprocess.run(['cp', '--sparse=always', img, cp], check=True)
        at = f'{cp}?offset={off}' if off else cp
        sb = subprocess.run(['/usr/sbin/dumpe2fs', '-h', at], capture_output=True, text=True).stdout
        # what the journal holds, gone from where it belongs: only the replay can put it back
        dump = subprocess.run(['/usr/sbin/debugfs', '-R', 'logdump -a', at], capture_output=True, text=True).stdout
        bsz = int(re.search(r'Block size: +(\d+)', sb).group(1))
        full = subprocess.run(['/usr/sbin/dumpe2fs', at], capture_output=True, text=True).stdout
        low = int(re.search(r'Block bitmap at (\d+)', full).group(1))     # not the superblock, nor the descriptors:
        logged = {int(b) for b in re.findall(r'FS block (\d+) logged', dump)}  # e2fsck checks them before it replays
        isz = int(re.search(r'Inode size:\s+(\d+)', sb).group(1))
        jblk = int(re.search(r'Inode table at (\d+)', full).group(1)) + 7 * isz // bsz   # the journal's inode, 8
        logged = {b for b in logged if b >= low and b != jblk}
        check(f'{name}: the journal not empty at the halt, its blocks put out of place',
              re.search(r'Journal start: +[1-9]', sb) and len(logged) >= 3, (re.findall(r'Journal (?:start|sequence).*', sb), dump[-600:]))
        with open(cp, 'r+b') as f:
            for b in logged:
                f.seek(off + b * bsz)
                f.write(bytes(bsz))
        r = subprocess.run(['/usr/sbin/e2fsck', '-fy', at], capture_output=True, text=True)
        r2 = subprocess.run(['/usr/sbin/e2fsck', '-fn', at], capture_output=True, text=True)
        log = subprocess.run(['/usr/sbin/debugfs', '-R', 'cat /j/kept', at], capture_output=True).stdout
        check(f'{name}: needs_recovery while mounted, the journal replayed by e2fsck, nothing else to fix',
              'needs_recovery' in sb and 'recovering journal' in r.stdout and
              not re.search(r'Fix\?|corrupt|checksum|abort', r.stdout + r.stderr, re.I) and r2.returncode == 0 and log == b'kept\n',
              (re.findall(r'Filesystem features:.*', sb), r.stdout + r.stderr, r2.stdout, log))
        os.unlink(cp)
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    out = con.cmd('mount /dev/rootp2 /mnt; mount /dev/ra0 /e4; mount /dev/rl0 /e4k; mount')
    check('mounted again: the journals replayed, still to be written', out.count('journal replayed') == 3 and
          'read-only' not in out and 'rl0 on /e4k' in out, out)
    for d in dirs:
        con.cmd(f'cat {d}/j/kept {d}/j/sub/x; wc {d}/j/big2; ls {d}/j', r'^kept\r*\nx\r*\n *\d+ +\d+ +300000 [^\n]*\n'
                r'big2\r*\nkept\r*\nsub\r*\n$', 120)
        con.cmd(f'rm -r {d}/j', r'^$', 120)
    con.cmd('umount /mnt; umount /e4; umount /e4k', r'^$', 60)
    con.send('halt\r')
    con.expect(rb'system halted')
    sim.p.kill()
    sim.p.wait()
    for name, at in (('ext3 p2', f'{disk}?offset={20480 * 512}'), ('ext4 ra0', ra0), ('ext4 rl0', f'{tmp}/rl0.img')):
        r = subprocess.run(['/usr/sbin/e2fsck', '-fn', at], capture_output=True, text=True)
        check(f'e2fsck: {name} clean after the replay and umount', r.returncode == 0, r.stdout + r.stderr)

def rptest():
    """RH70 units 1-7: big packs to mount, used at once."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('mkfs /dev/rp1; mkfs /dev/rp2', r'rp1: 340414 blocks(?s:.*)rp2: 340414 blocks', 120)
    con.cmd('mkfs /dev/rp3; mkfs /dev/rp4', r'rp3: drive not ready(?s:.*)rp4: no such device')
    con.cmd('mkdir /a /b; mount /dev/rp1 /a; mount /dev/rp2 /b; mount', r'/dev/rp1 on /a, 340414 blocks\r*\n/dev/rp2 on /b, 340414')
    con.cmd('cat /bin/* > /tmp/x; cat /tmp/x /tmp/x /tmp/x > /a/big', '^$', 300)
    con.cmd('cp /a/big /b/big & cp /a/big /b/c & cat /a/big > /a/d; wait', None, 300)
    sums = [con.cmd(f'wc {f}', None, 240).split()[:3] for f in ('/a/big', '/b/big', '/b/c', '/a/d')]
    check('copies agree', all(x == sums[0] for x in sums) and int(sums[0][2]) > 4000000, sums)
    con.cmd('df', r'rp1 +170207 .*/a\r*\nrp2 +170207 .*/b')
    # files over 8 MB, through the triple indirect block
    con.cmd('stress big /a', 'big file passed', 300)
    con.cmd('cat /a/big /a/big /a/big /a/big > /a/huge; cp /a/huge /b/huge', '^$', 900)
    n = int(sums[0][2]) * 4
    for f in ('/a/huge', '/b/huge'):
        out = con.cmd(f'wc {f}', None, 600).split()
        check(f'{f}: {n} bytes', n > 8459264 and int(out[0]) == 4 * int(sums[0][0]) and int(out[2]) == n, out)
    free = con.cmd('df')
    con.cmd('cp /b/huge /b/again; rm /b/again', '^$', 600)
    check('deleting one gives all its space back', con.cmd('df') == free, free)
    con.cmd('umount /a; umount /dev/rp2; fsck /dev/rp1; fsck /dev/rp2', r'rp1: 4 files.*no problems\r*\n.*rp2: 4 files.*no problems', 300)
    con.cmd('mount /dev/rp1 /a; wc /a/big; umount /a', r'^ +%s ' % sums[0][0], 240)
    con.send('halt\r')
    con.expect(rb'system halted')
    rc, out = hostfsck(disk)
    check('fsck', rc == 0, out)
    # the same files, read by the host from the packs, and through what upgrade.py does
    sys.path.insert(0, 'tools')
    import upgrade
    packs = [upgrade.Image(f'{tmp}/rp{i}.dsk') for i in (1, 2)]
    want = packs[0].files['/big'][5] * 4
    check('the big files are right, byte for byte',
          len(want) == n and all(p.files['/huge'][5] == want for p in packs))
    upgrade.build(packs[1].files, f'{tmp}/new.fs', packs[1].size)
    with open(f'{tmp}/new.img', 'wb') as o, open(f'{tmp}/new.fs', 'rb') as i:
        o.seek(256 * 512)
        o.write(i.read())
    check('and an upgrade keeps them', upgrade.Image(f'{tmp}/new.img').files['/huge'][5] == want)
    for f in ('rp1.dsk', 'rp2.dsk', 'new.img'):
        rc, out = hostfsck(f'{tmp}/{f}')
        check(f'fsck {f}', rc == 0, out)

def arctest():
    """gzip, zip, lha and tar, against the host's own: a pack of files and of
    archives made here, and the archives the system makes read back here."""
    global sim
    import gzip, io, shutil, struct, tarfile, zipfile, zlib
    sys.path.insert(0, 'tools')
    import mkfs, upgrade
    rd = lambda f: open(f, 'rb').read()
    when = 1000000000                       # 2001-09-09 01:46:40, an even second for zip
    src = {'src/cmds': rd('docs/commands.md'), 'src/netd': rd('build/cmd/netd'), 'src/rand': os.urandom(21000),
           'src/empty': b'', 'src/one': b'x', 'src/zero': bytes(50000), 'src/sub/deep/stress.c': rd('cmd/stress.c')}
    def mktar(fmt, files, extra=()):
        o = io.BytesIO()
        with tarfile.open(fileobj=o, mode='w', format=fmt) as t:
            for i in list(extra) + [tarfile.TarInfo(n) for n in files]:
                i.mtime = when
                if i.isreg():
                    i.size = len(files.get(i.name, b''))
                t.addfile(i, io.BytesIO(files.get(i.name, b'')))
        return o.getvalue()
    def mkzip(files, how):
        o = io.BytesIO()
        with zipfile.ZipFile(o, 'w') as z:
            for n, d in files.items():
                i = zipfile.ZipInfo(n, (2001, 9, 9, 1, 46, 40))
                i.external_attr = 0o100644 << 16
                i.compress_type = how
                z.writestr(i, d)
            z.comment = b'a comment'
        return o.getvalue()
    def crc16(d):
        c = 0
        for x in d:
            c ^= x
            for _ in range(8):
                c = c >> 1 ^ (0xa001 if c & 1 else 0)
        return c
    def lhhead(level, path, d):             # MS-DOS's, stored
        dos = (21 << 9 | 9 << 5 | 9) << 16 | 1 << 11 | 46 << 5 | 20
        dir, _, name = path.rpartition('/')
        if level == 0:
            name, ext = path.replace('/', '\\'), b''
        else:
            dn = dir.replace('/', '\xff').encode('latin1') + b'\xff'
            ext = b'\2' + dn + b'\0\0'
        h = b'-lh0-' + struct.pack('<IIIBBB', len(d) + len(ext), len(d), dos, 32, level, len(name))
        h += name.encode() + struct.pack('<H', crc16(d)) + (b'M' + struct.pack('<H', len(ext)) if level else b'')
        return bytes([len(h), sum(h) & 255]) + h + ext + d
    few = {k: v for k, v in src.items() if k in ('src/one', 'src/sub/deep/stress.c')}
    link = tarfile.TarInfo('link')
    link.type, link.linkname = tarfile.SYMTYPE, '/etc/passwd'
    long = 'src/a_directory_na/' * 6
    data = {**src,
            'h.tgz': gzip.compress(mktar(tarfile.GNU_FORMAT, src)), 'h.tar': mktar(tarfile.PAX_FORMAT, {**few, long + 'x': b'long'}),
            'g.tar': mktar(tarfile.GNU_FORMAT, {long + 'y': b'long too'}),
            'evil.tar': mktar(tarfile.USTAR_FORMAT, {'../up': b'bad', '/abs': b'made relative', 'ok': b'ok'}, [link]),
            'cut.tar': mktar(tarfile.USTAR_FORMAT, {'configuration1': b'1', 'configuration-2': b'2', 'configuration-3': b'3'}),
            'h.zip': mkzip(src, zipfile.ZIP_DEFLATED), 's.zip': mkzip(few, zipfile.ZIP_STORED),
            'evil.zip': mkzip({'../up': b'bad', 'ok': b'ok'}, zipfile.ZIP_DEFLATED),
            'h0.lzh': b''.join(lhhead(0, *x) for x in few.items()) + b'\0',
            'h1.lzh': b''.join(lhhead(1, *x) for x in few.items()) + b'\0',
            'two.gz': gzip.compress(b'first\n', 9, mtime=0) + gzip.compress(b'second\n', 1, mtime=0)}
    bad = bytearray(gzip.compress(src['src/cmds']))
    bad[9000] ^= 0x55
    data['bad.gz'], data['short.gz'] = bytes(bad), bytes(gzip.compress(src['src/cmds'])[:9000])
    tree = {'/': (1, 0o40755, 0, 0, when, b'')}
    for n, d in data.items():
        parts = n.split('/')
        for k in range(1, len(parts)):
            tree.setdefault('/' + '/'.join(parts[:k]), (0, 0o40755, 0, 0, when, b''))
        tree['/' + n] = (0, 0o100755 if n == 'src/netd' else 0o100644, 10, 10, when, d)
    upgrade.build(tree, f'{tmp}/arc.fs', upgrade.Image('build/rlroot.img').size)
    with open(f'{tmp}/rl0.img', 'r+b') as f:
        f.seek(256 * 512)
        f.write(rd(f'{tmp}/arc.fs'))

    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('mount /dev/rl0 /mnt; cd /mnt; mkdir a b c d e f g h i j k', '^$')
    t = time.time()
    con.cmd('tar cf t.tar src; ln src/one src/onelink; tar czf t.tgz src; rm src/onelink', '^$', 120)
    con.cmd('zip -r t src', r'src/cmds \(deflated 5\d%\)(?s:.*)src/rand \(stored\)', 120)
    con.cmd('lha a t src', r'src/rand  21000 to 21000, stored', 120)
    con.cmd('gzip -cv src/cmds > c.gz', r'src/cmds: \d+ bytes read, \d+ compressed, 4\d%', 60)
    con.cmd('gzip -9c < src/netd > n.gz; gzip -1c src/netd > n1.gz; cat src/cmds | gzip | gunzip | wc', rf' {len(src["src/cmds"])} ', 120)
    print(f'info  making them took {time.time() - t:.0f} s')
    # each reads its own
    con.cmd('cd a; tar xf ../t.tar; cd ../b; tar xvf ../t.tgz', r'^src/\r*\n(?s:.*)src/onelink', 120)
    con.cmd('ls -l src/one', r'^-rw-r--r--  2 guest +1 ')
    con.cmd('cd ..; unzip -t t', r'testing: src/netd  OK', 60)
    con.cmd('unzip -q t -d c; cd d; lha xq ../t; cd ..; lha t t src/netd', r'^src/netd  OK\r*\n$', 120)
    # and the host's
    con.cmd('tar xf h.tgz -C e; unzip -qd f h; cd g; tar xf ../h.tar; tar xf ../g.tar; cd ../h; unzip ../s.zip; cd ../i; lha x ../h0.lzh; cd ../j; lha x ../h1.lzh; cd ..',
            r'extracting: src/one', 120)
    con.cmd('tar tvf h.tgz src/cmds', rf'^-rw-r--r-- +\S+ +{len(src["src/cmds"])} Sep  ?9 01:46:40 2001 src/cmds\r*\n$')
    con.cmd('zcat two.gz', r'^first\r*\nsecond\r*\n$')
    # changing archives
    con.cmd('cp t.zip u.zip; cp t.lzh u.lzh; echo new > src/one; echo more > new; zip u src/one new; zip -d u "src/r*"', r'deleting: src/rand', 120)
    con.cmd('unzip -l u', r'src/netd(?s:.*)src/one(?s:.*)new(?s:.*) \d+ files')
    con.cmd('unzip -p u src/one new', r'^new\r*\nmore\r*\n$')
    con.cmd('lha a u src/one new; lha d u "src/r*"; lha p u src/one new', r'deleted: src/rand\r*\nnew\r*\nmore\r*\n$', 120)
    con.cmd('cp t.tar u.tar; tar rf u.tar new; tar tf u.tar', r'(?s)src/netd.*new\r*\n$')
    con.cmd('echo x | unzip s.zip src/one; cat src/one', r'exists: not replaced\r*\nnew')
    con.cmd('unzip -oq s.zip src/one; cat src/one; echo', r'^x')
    # in place, and what must be refused
    con.cmd('cp src/cmds k; cd k; gzip cmds; ls; gunzip cmds; ls; gzip -k cmds; gzip cmds < /dev/null; cd ..',
            r'^cmds.gz\r*\ncmds\r*\ngzip: cmds.gz: exists: not replaced', 60)
    con.cmd('echo precious > fourteen_chars; gzip fourteen_chars; cat fourteen_chars', r'longer than the 14(?s:.*)\nprecious')
    con.cmd('gunzip -t bad.gz; echo $?; gunzip -c short.gz > /dev/null', r'bad.gz: .*(damaged|bad)(?s:.*)\n1\r*\n(?s:.*)short.gz: ends too soon')
    con.cmd('cd k; tar xf ../evil.tar', r'\.\./up: would go outside(?s:.*)|link: a symbolic link')
    con.cmd('unzip -q ../evil.zip -d z; ls -l ../up /abs; cat abs ok z/ok; echo', r"up: no such(?s:.*)abs: no such(?s:.*)made relativeokok")
    con.cmd('tar xf ../cut.tar; cat configuration*; echo; cd ..', r'configuration-3: not extracted: cut to 14')
    con.cmd('tar tf src/cmds; zip; unzip -l src/cmds; lha l src/cmds', r'not a tar archive(?s:.*)usage: zip(?s:.*)not a zip(?s:.*)not an lha')
    con.cmd('ls *.tmp', r'\*\.tmp')         # nothing left behind
    con.cmd('cd /; tar cf - etc 2> /dev/null | tar tf - | grep -v etc/', '^$')
    con.cmd('cd /mnt; tar cf /dev/rl1 src; cd /; tar tvf /dev/rl1 src/netd; tar xOf x', r'src/netd\r*\n(?s:.*)usage: tar', 60)     # a disk with no file system
    con.cmd('umount /mnt; fsck /dev/rl0', 'no problems', 60)
    con.send('halt\r')
    con.expect(rb'system halted')
    pack = upgrade.Image(f'{tmp}/rl0.img').files
    for d, what, want in (('a', 'tar', src), ('b', 'tar through gzip', src), ('c', 'zip', src), ('d', 'lha', src), ('e', "the host's tgz", src),
                          ('f', "the host's zip", src), ('g', "the host's POSIX tar", {**few, long + 'x': b'long', long + 'y': b'long too'}),
                          ('h', "the host's stored zip", few), ('i', 'a level 0 lzh', few), ('j', 'a level 1 lzh', few)):
        for n, w in want.items():
            f = pack.get(f'/{d}/{n}')
            check(f'{what}: {n[-20:]}', f and f[5] == w, f and (len(f[5]), len(w)))
            check(f'{what}: {n[-20:]}: its date', f[4] == when, f[4])
        if want is src:
            check(f'{what}: the mode is kept', pack[f'/{d}/src/netd'][1] & 0o777 == (0o755 if d in 'abcd' else 0o644))
    check('tar run by root keeps owners', pack['/a/src/cmds'][2:4] == (10, 10))
    out = f'{tmp}/out'
    os.mkdir(out)
    for n in ('t.tar', 't.tgz', 't.zip', 't.lzh', 'u.tar', 'u.zip', 'u.lzh', 'c.gz', 'n.gz', 'n1.gz'):
        open(f'{out}/{n}', 'wb').write(pack['/' + n][5])
    def host(*c):
        r = subprocess.run(c, cwd=out, capture_output=True)
        check(f'the host: {" ".join(c)}', r.returncode == 0, (r.stdout + r.stderr)[-500:])
        return r.stdout
    for f, w in (('c.gz', 'src/cmds'), ('n.gz', 'src/netd'), ('n1.gz', 'src/netd')):
        check(f'the host reads {f}', host('gzip', '-dc', f) == src[w])
    cmds = [('t.tar', ('tar', 'xf', '../t.tar')), ('t.tgz', ('tar', 'xzf', '../t.tgz')), ('t.zip', ('unzip', '-q', '../t.zip'))]
    if shutil.which('7z'):
        cmds += [('t.lzh', ('7z', 'x', '../t.lzh'))]
    else:
        print('skip  the host reading .lzh: no 7z')
    for f, c in cmds:
        shutil.rmtree(f'{out}/x', True)
        os.mkdir(f'{out}/x')
        r = subprocess.run(c, cwd=f'{out}/x', capture_output=True)
        check(f'the host reads {f}', r.returncode == 0 and all(rd(f'{out}/x/{n}') == w for n, w in src.items()), (r.stdout + r.stderr)[-500:])
    host('tar', 'tf', 'u.tar')
    host('unzip', '-tq', 'u.zip')
    if shutil.which('7z'):
        host('7z', 't', 'u.lzh')

def ratest():
    """MSCP units: big packs to mount, a locked one, an empty drive."""
    global sim
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('sysinfo | grep disks', r'MSCP')
    # raw transfers: a 24 KB write and read are single commands over several map pages
    con.cmd('dd if=/dev/urandom of=/tmp/r1 bs=24k count=1; dd if=/tmp/r1 of=/dev/ra1 bs=24k count=1 seek=3; dd if=/dev/ra1 of=/tmp/r2 bs=24k count=1 skip=3; ls -l /tmp/r2', r' 24576 ')
    a = con.cmd('cat /tmp/r1 | tr -d "\\000" | wc').split()[:3]
    b = con.cmd('cat /tmp/r2 | tr -d "\\000" | wc').split()[:3]
    check('a 24 KB raw write reads back the same', a == b and int(a[2]) > 24000, (a, b))
    con.cmd('dd if=/dev/zero of=/dev/ra1 bs=16k count=1 seek=4; dd if=/dev/ra1 of=/tmp/r3 bs=512 count=32 skip=128; cat /tmp/r3 | tr -d "\\000" | wc', r'\n +0 +0 +0 ')
    t = time.time()
    con.cmd('dd if=/dev/ra1 of=/dev/null bs=512 count=4096', r'4096\+0 records out(?s:.*)2097152 bytes copied', 300)
    t1 = time.time() - t
    t = time.time()
    con.cmd('dd if=/dev/ra1 of=/dev/null bs=16k count=128', r'128\+0 records out(?s:.*)2097152 bytes copied', 300)
    t2 = time.time() - t
    print(f'info  raw read of 2 MB: {t1:.1f} s in 512-byte reads, {t2:.1f} s in 16 KB reads')
    check('16 KB reads are faster than 512-byte ones', t2 < t1, (t1, t2))
    con.cmd('mkfs /dev/ra0; mkfs /dev/ra1', r'ra0: 890816 blocks(?s:.*)ra1: 2940695 blocks', 600)
    con.cmd('mkfs /dev/ra3; mkfs /dev/ra4', r'ra3: drive not ready(?s:.*)ra4: drive not ready')
    con.cmd('mkdir /a /b; mount /dev/ra0 /a; mount /dev/ra1 /b; mount', r'/dev/ra0 on /a, 890816 blocks\r*\n/dev/ra1 on /b, 2940695')
    con.cmd('cat /bin/* > /tmp/x; cat /tmp/x /tmp/x /tmp/x > /a/big', '^$', 300)
    con.cmd('cp /a/big /b/big & cp /a/big /b/c & cat /a/big > /a/d; wait', None, 300)
    sums = [con.cmd(f'wc {f}', None, 240).split()[:3] for f in ('/a/big', '/b/big', '/b/c', '/a/d')]
    check('copies agree', all(x == sums[0] for x in sums) and int(sums[0][2]) > 4000000, sums)
    con.cmd('df', r'ra0 +445408 .*/a\r*\nra1 +1470347 .*/b')
    con.cmd('umount /a; umount /dev/ra1; fsck /dev/ra0; fsck /dev/ra1', r'ra0: 3 files.*no problems\r*\n.*ra1: 3 files.*no problems', 900)
    con.cmd('mount /dev/ra0 /a; wc /a/big; umount /a', r'^ +%s ' % sums[0][0], 240)
    con.cmd('mkfs /dev/ra2', r'ra2: write protected', 60)
    con.send('halt\r')
    con.expect(rb'system halted')
    rc, out = hostfsck(disk)
    check('fsck', rc == 0, out)

def socktest():
    """Programs written to the standard socket calls, over simh's NAT: UDP to
    an NTP server here, TCP out to a server here and in through the NAT's
    forwarded port, names, the interface, and sysinfo."""
    global sim
    import threading
    if not wire:
        return print('skip  sockets: this simh has no Ethernet support')
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.bind(('127.0.0.1', 0))
    def ntp():
        while True:
            d, a = u.recvfrom(100)
            if len(d) == 48 and d[0] & 7 == 3:
                t = int(time.time()) + 2208988800
                u.sendto(bytes([0x24, 2, 0, 0]) + bytes(36) + struct.pack('>II', t, 0), a)
    threading.Thread(target=ntp, daemon=True).start()
    ls = socket.socket()
    ls.bind(('127.0.0.1', 0))
    ls.listen(1)
    got = []
    def server():
        c, _ = ls.accept()
        d = b''
        while (k := c.recv(4096)):
            d += k
        got.append(d)
        c.sendall(b'thanks for %d bytes\n' % len(d))
        c.close()
    threading.Thread(target=server, daemon=True).start()
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('sysinfo', r'cpu +11/7[03], split I/D(?s:.*)fpu +FP11(?s:.*)memory +4088 KB(?s:.*)DZ11 \(8 lines\)(?s:.*)network +DELUA')
    con.cmd('modload /lib/xu.mod && netd; ifconfig', r'eth0: up\r*\n +inet 10\.0\.2\.15 netmask 255\.255\.255\.0 gw 10\.0\.2\.2')
    con.cmd('date 199001010000; ntpdate -q 10.0.2.2:%d' % u.getsockname()[1], r'offset \d{6,} s\r*\n$', timeout=20)
    con.cmd('ntpdate 10.0.2.2:%d; date' % u.getsockname()[1], r'clock set\r*\n.* %d ' % time.gmtime().tm_year, timeout=20)
    check('ntpdate sets the clock', True)
    con.cmd('ls -l /bin > /tmp/l; wc /tmp/l; nc 10.0.2.2 %d < /tmp/l' % ls.getsockname()[1], r'thanks for \d+ bytes', timeout=30)
    check('nc sends a file and reads the answer', got and got[0].count(b'\n') > 40 and b'sysinfo' in got[0], got)
    con.send('nc -l 23 > /tmp/in\r')
    time.sleep(2)
    t = socket.create_connection(('127.0.0.1', telport))
    t.sendall(b'from outside\n' * 100)
    t.close()
    con.expect(rb'# $', 20)
    con.cmd('wc /tmp/in; uniq /tmp/in', r'^ +100 +200 +1300\b(?s:.*)\nfrom outside\r*\n$')
    check('nc -l takes a connection in', True)
    # the native C compiler: a TCP client and server built on the box
    es = socket.socket()
    es.bind(('127.0.0.1', 0))
    es.listen(1)
    def echo():
        c, _ = es.accept()
        c.sendall(b'echo:' + c.recv(100))
        c.close()
    threading.Thread(target=echo, daemon=True).start()
    con.cmd('cc -o /tmp/sock /usr/examples/sock.c && echo built', r'built', timeout=120)
    con.cmd('/tmp/sock 10.0.2.2 %d' % es.getsockname()[1], r'connected to 10\.0\.2\.2\r*\ngot: echo:hello from cc\r*\n', timeout=30)
    check('cc: a TCP client', True)
    con.send('/tmp/sock -l 23\r')
    time.sleep(2)
    t = socket.create_connection(('127.0.0.1', telport))
    t.sendall(b'ping from outside\n')
    check('cc: a TCP server', t.recv(100) == b'ping from outside\n')
    t.close()
    con.expect(rb'done', 20)
    con.expect(rb'# $', 20)
    con.cmd('host 10.0.2.2; host no.such.name.invalid', r'10.0.2.2 has address 10.0.2.2\r*\nno.such.name.invalid: ', timeout=40)
    con.cmd('ifconfig eth0 10.0.2.16; ifconfig; sysinfo | grep network', r'inet 10\.0\.2\.16(?s:.*)driver xu loaded, 10\.0\.2\.16')
    con.cmd('ifconfig eth0 10.0.2.15; ping -c 1 10.0.2.2', r'1 sent, 1 received', timeout=20)
    con.cmd('ifconfig eth0 0.0.0.0 gw 0.0.0.0 dhcp; sleep 6; ifconfig', r'eth0: up, dhcp\r*\n +inet 10\.0\.2\.15 netmask 255\.255\.255\.0 gw 10\.0\.2\.2 dns 10\.0\.2\.3', timeout=20)
    check('DHCP from the NAT', True)
    con.send('halt\r')
    con.expect(rb'system halted')

def tcptest():
    """TCP against a peer here that loses, repeats and reorders segments."""
    global sim
    if not wire:
        return print('skip  TCP: this simh has no Ethernet support')
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd('modload /lib/xu.mod && netd && telnetd', '^$')
    me, mymac = bytes([10, 0, 2, 15]), bytes.fromhex('08002b010203')
    ip, mac = bytes([10, 0, 2, 2]), bytes.fromhex('020000000001')
    def tx(port, seq, ack, flags, data=b'', win=4000, dport=23, bad=0):
        t = bytearray(struct.pack('>HHIIBBHHH', port, dport, seq & 0xffffffff, ack & 0xffffffff, 0x50, flags, win, 0, 0) + data)
        t[16:18] = struct.pack('>H', ipsum(ip + me + struct.pack('>HH', 6, len(t)) + bytes(t)) ^ bad)
        h = bytearray(struct.pack('>BBHHHBBH4s4s', 0x45, 0, 20 + len(t), 7, 0, 64, 6, 0, ip, me))
        h[10:12] = struct.pack('>H', ipsum(bytes(h)))
        net.sendto((mymac + mac + b'\x08\0' + bytes(h) + bytes(t)).ljust(60, b'\0'), ('127.0.0.1', xuport))
    def rx(secs=6):
        """The next TCP segment: seq, ack, flags, window, data; None if none."""
        end = time.time() + secs
        while time.time() < end:
            net.settimeout(max(0.01, end - time.time()))
            try:
                f = net.recv(2000)
            except socket.timeout:
                return None
            if f[12:14] == b'\x08\x06' and f[21] == 1 and f[38:42] == ip:
                net.sendto((f[6:12] + mac + f[12:21] + b'\x02' + mac + ip + f[22:32]).ljust(60, b'\0'), ('127.0.0.1', xuport))
            elif f[12:14] == b'\x08\0' and f[23] == 6:
                p = f[14:14 + struct.unpack('>H', f[16:18])[0]]
                t = p[20:]
                assert ipsum(p[:20]) == 0 and ipsum(p[12:20] + struct.pack('>HH', 6, len(t)) + t) == 0, 'bad checksum'
                _, dp, s, a, o, fl, w = struct.unpack('>HHIIBBH', t[:16])
                return s, a, fl, w, t[(o >> 4) * 4:]
        return None
    tx(5000, 100, 0, 2, dport=80)
    r = rx()
    check('other ports answer RST', r and r[2] == 0x14 and r[1] == 101, r)
    tx(5000, 100, 555, 0x10)
    r = rx()
    check('a stray ACK gets RST', r and r[2] & 4 and r[0] == 555, r)     # lwIP sets ACK too
    tx(5001, 100, 0, 2, bad=1)
    check('a bad checksum is ignored', rx(2) is None)
    seq = 0xfffffff0                        # wraps soon
    tx(5001, seq, 0, 2)
    r1 = rx()
    r2 = rx()                               # pretend the first was lost
    check('SYN ACK, and again when not answered', r1 and r2 and r1[:3] == r2[:3] and r1[2] == 0x12 and r1[1] == seq + 1, (r1, r2))
    seq += 1
    una = r1[0] + 1
    tx(5001, seq, una, 0x10)
    got, lost = b'', 0
    def pull(until, drop=0, secs=20):
        """Collect output up to a pattern, ignoring (losing) some segments."""
        nonlocal una, got, lost
        end = time.time() + secs
        while time.time() < end:
            r = rx(2)
            if r and r[4]:
                if drop:
                    drop -= 1
                    lost += 1
                    continue
                if r[0] == una:
                    got += r[4]
                    una += len(r[4])
                tx(5001, seq, una, 0x10)
            if re.search(until, got):
                return
        raise AssertionError(f'no {until!r} in {got!r}')
    pull(rb'login: ', drop=2)
    check('lost output is sent again', lost == 2 and got.count(b'login: ') == 1 and got.startswith(b'\xff\xfb\x01\xff\xfb\x03'), got)
    got = b''
    tx(5001, seq + 2, una, 0x18, b'ot\r\n')           # early: refused
    tx(5001, seq, una, 0x18, b'ro')
    tx(5001, seq, una, 0x18, b'ro')                   # repeated
    tx(5001, seq, una, 0x18, b'root\r\n')             # overlapping
    seq += 6
    pull(rb'Password: ')
    check('early, repeated and overlapping input', got.startswith(b'root\r\n'), got)
    tx(5001, seq, una, 0x18, b'ro\xff\xfd\x18\xff\xfa\x18\0xx\xff\xf0ot\r\0')   # telnet options amid the text
    seq += 17
    got = b''
    pull(rb'# $')
    check('telnet options are refused and not typed', b'\xff\xfc\x18' in got, got)
    got = b''
    # no room here.  The window closes on a segment further on, as a stack
    # takes no window update from one that repeats the last's numbers.
    tx(5001, seq, una, 0x18, b'c')
    seq += 1
    time.sleep(0.3)
    tx(5001, seq, una, 0x18, b'at /etc/rc /etc/ttys /etc/rc\r', win=0)
    seq += 29
    n = 0
    t0 = time.time()
    while time.time() - t0 < 6:
        r = rx(1)
        n += len(r[4]) if r else 0
    check('a closed window gets single-byte probes', 1 <= n <= 8, n)
    tx(5001, seq, una, 0x10)
    pull(rb'ttyS3\r\n(?s:.*)\n# $')
    check('and all the output once it opens', got.count(b'Run by init') == 2 and got.count(b'ttyS3') == 1, got)
    tx(5001, seq + 9, una, 4)                         # RST with the wrong number
    tx(5001, seq, una, 0x18, b'echo alive\r')
    seq += 11
    got = b''
    pull(rb'\nalive')
    check('a forged RST is ignored', True)
    pull(rb'# $')
    tx(5001, seq, una, 0x11)
    seq += 1
    fin = None
    for _ in range(8):
        r = rx(3)
        if r and r[2] & 1:
            fin = r
            break
    check('a FIN is answered by one', fin and fin[1] == seq & 0xffffffff, fin)
    tx(5001, seq, fin[0] + len(fin[4]) + 1, 0x10)
    time.sleep(2)
    con.cmd('who', r'^(?!(?s:.*)ttyp)')
    con.send('halt\r')
    con.expect(rb'system halted')

def dapfiles(con, fal, odd):
    """DAP: list, read, write, delete and rename files on cppdecnet's FAL."""
    out = con.cmd('dndir cppnod::', None, 60)
    check('dndir', re.search(r'Directory CPPNOD::/', out) and re.search(r'(?m)^hello.txt +1 ', out) and
          re.search(r'(?m)^odd.bin +3 ', out) and re.search(r'(?m)^sub/', out) and
          re.search(r'Total of 4 files', out), out)
    con.cmd('dntype cppnod::hello.txt', r'^Hello from CPPNOD\.\r*\nSecond line\.\r*\n$', 60)
    # Access control longer than the node buffer once was (cppdecnet takes any).
    con.cmd('dntype \'cppnod"somebody a-long-password-here acct"::hello.txt\'', r'^Hello from CPPNOD\.', 60)
    con.cmd('dntype cppnod::nosuch', r'dntype: file not found', 60)
    con.cmd('dncopy cppnod::odd.bin /tmp/odd.bin; wc /tmp/odd.bin', r' 1320 /tmp/odd.bin', 60)
    con.cmd('dncopy -v /tmp/odd.bin cppnod::back.bin', r'/tmp/odd.bin -> CPPNOD::', 60)
    check('a binary file goes there and back unchanged', open(f'{fal}/back.bin', 'rb').read() == odd)
    con.cmd('dncopy /etc/motd cppnod::motd.txt', '^$', 60)
    check('a text file arrives as text', open(f'{fal}/motd.txt').read() == open('etc/motd').read())
    con.cmd('dncopy /bin/sh cppnod::sub/', '^$', 180)
    check('a program arrives whole', open(f'{fal}/sub/sh', 'rb').read() == open('build/cmd/sh', 'rb').read())
    con.cmd('mkdir /tmp/w; dncopy -v "cppnod::*.txt" /tmp/w; ls /tmp/w', r'hello.txt\r*\nmotd.txt\r*\nnotes.txt', 90)
    out = con.cmd('wc /tmp/w/motd.txt; wc /etc/motd')
    a, b = out.split('\n')[0].split()[:3], out.split('\n')[1].split()[:3]
    check('and comes back the same', a == b, out)
    con.cmd('dnrename cppnod::notes.txt renamed.txt', '^$', 60)
    check('dnrename', os.path.exists(f'{fal}/renamed.txt') and not os.path.exists(f'{fal}/notes.txt'))
    con.cmd('dndel cppnod::back.bin', '^$', 60)
    check('dndel', not os.path.exists(f'{fal}/back.bin'))
    con.cmd('dndel cppnod::back.bin', r'dndel: file not found', 60)

def falmount(con, fal, odd):
    """mount NODE::dir: cppdecnet's FAL's files, through the kernel's remote mount."""
    con.cmd('mkdir /f; mount' + (' -t' if os.environ.get('MNTTRACE') else '') + ' cppnod:: /f; mount', r'CPPNOD:: on /f', 90)
    out = con.cmd('ls /f', None, 60)
    check('mount: ls lists the files there', all(n in out.split() for n in
          ('hello.txt', 'odd.bin', 'motd.txt', 'renamed.txt', 'sub')), out)
    con.cmd('cat /f/hello.txt', r'^Hello from CPPNOD\.\r*\nSecond line\.\r*\n$', 60)
    con.cmd('wc /f/odd.bin', r' 1320 /f/odd.bin', 60)
    con.cmd('ls /f/sub', r'^sh\r*\n$', 60)
    con.cmd('cd /f/sub; pwd; cd /', r'^/f/sub\r*\n$', 60)
    con.cmd('echo made here > /f/made.txt; cat /f/made.txt', r'^made here\r*\n$', 60)
    if os.environ.get('MNTTRACE'):
        print(con.cmd('ls -l /f; cat /tmp/dnmount.log', None, 60))
    check('mount: a file made here is there', os.path.exists(f'{fal}/made.txt') and
          open(f'{fal}/made.txt').read() == 'made here\n', [(d, f) for d, _, f in os.walk(fal)])
    con.cmd('cp /tmp/odd.bin /f/odd2.bin', '^$', 90)
    check('mount: a binary copied there is unchanged', open(f'{fal}/odd2.bin', 'rb').read() == odd)
    out = con.cmd('cp /bin/sh /f/sub/sh2; wc < /bin/sh; wc < /f/sub/sh2', None, 240).split('\n')
    check('mount: and reads back the same', len(out) > 1 and out[0].split() == out[1].split(), out)
    check('mount: a program copied there is whole',
          open(f'{fal}/sub/sh2', 'rb').read() == open('build/cmd/sh', 'rb').read())
    con.cmd('echo more >> /f/made.txt', '^$', 60)
    check('mount: appending', open(f'{fal}/made.txt').read() == 'made here\nmore\n')
    con.cmd('mv /f/made.txt /f/moved.txt; ls /f', r'moved\.txt', 60)
    check('mount: mv renames there', os.path.exists(f'{fal}/moved.txt') and not os.path.exists(f'{fal}/made.txt'))
    con.cmd('rm /f/moved.txt /f/odd2.bin /f/sub/sh2', '^$', 60)
    check('mount: rm deletes there', not any(os.path.exists(f'{fal}/{n}') for n in ('moved.txt', 'odd2.bin', 'sub/sh2')))
    with open(f'{fal}/late.txt', 'w') as f:
        f.write('made there\n')
    time.sleep(8)       # dnmount relists after a miss 3 s on; the guest's clock can lag
    con.cmd('cat /f/late.txt', r'^made there\r*\n$', 60)
    con.cmd('cat /f/nosuch', r'/f/nosuch: no such file', 60)
    con.cmd('mkdir /f/newdir', r'^/f/newdir: not permitted', 60)
    con.cmd('cd /f; umount /f; cd /', r'^/f: \w', 60)
    con.cmd('umount /f; mount; ls /f', r'^$', 60)

PNWSETHOST = os.environ.get('PNWSETHOST', os.path.expanduser('~/Source/PathNoWorks/build/tools/pnw-sethost/pnw-sethost'))

class SetHost(Line):
    """SET HOST to us from CPPNOD, with PathNoWorks's pnw-sethost."""
    def __init__(self, name, api):
        super().__init__(name)
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            os.execv(PNWSETHOST, [PNWSETHOST, '--8bit', '-s', api, 'PDPOS'])
        os.set_blocking(self.fd, False)
        self.asked = 0
    def recv(self):
        try:
            d = os.read(self.fd, 4096)
        except OSError:
            return b''
        if b'\x1b[6n' in d:
            self.asked += 1
            self.send('\x1b[24;%dR' % (80 if self.asked % 2 else 2))
        return d
    def send(self, s):
        os.write(self.fd, s.encode())
    def close(self):
        os.kill(self.pid, 9)
        os.waitpid(self.pid, 0)
        os.close(self.fd)

def bbsdecnet(con, api):
    """The BBS over DECnet: two callers with SET HOST, who log in as bbs."""
    if not os.path.exists(PNWSETHOST):
        return print(f'skip  BBS over DECnet: {PNWSETHOST} not built')
    bbsinstall(con)
    a, b = SetHost('dn ann', api), SetHost('dn bob', api)
    for c, name in ((a, 'Ann'), (b, 'Bob')):
        c.do = Caller.do.__get__(c)
        c.do('login: ', 'bbs\r')
        bbsjoin(c, name)
    check('BBS over DECnet: two callers join, with no password for bbs', True)
    a.do('', 'm', r'General.*\): \S*$', 'p', 'To .*:', '\r', 'Subject:', 'Over DECnet\r', ' 1\x1b.* ', 'hello from CPPNOD\r', ' 2\x1b.* ', '/s\r',
         'Posted as message 1', 'q', MAIN, 'c', 'Ann has come in', None)
    b.do('', 'm', r'\): \S*$', 'n', 'hello from CPPNOD', 'q', r'\): \S*$', 'q', MAIN, 'c', 'Bob has come in', 'hi\r')
    a.do('Bob: hi', '/q\r', MAIN, None)
    b.do('Ann has left', '/q\r', MAIN, 'g', 'Leave the BBS', 'y', 'DISCONNECTED', None)
    check('BBS over DECnet: messages, chat, goodbye', True)
    a.close()
    time.sleep(5)
    out = con.cmd('ps -u bbs')
    check('BBS over DECnet: losing the link frees the node', not re.search(r' bbs\r*\n', out), out)

def ctermd(con, api):
    """Incoming SET HOST: PathNoWorks's pnw-sethost, through cppdecnet, to ctermd."""
    con.cmd('ctermd', '^$')
    if not os.path.exists(PNWSETHOST):
        print(f'skip pnw-sethost: {PNWSETHOST} not built')
        return
    import pty as ptymod
    pid, fd = ptymod.fork()
    if pid == 0:
        os.execv(PNWSETHOST, [PNWSETHOST, '--8bit', '-s', api, 'PDPOS'])
    got = b''
    def want(pat, t=60):
        nonlocal got
        end = time.time() + t
        while time.time() < end:
            m = re.search(pat, got)
            if m:
                got = got[m.end():]
                return True
            r, _, _ = select.select([fd], [], [], 0.5)
            if r:
                try:
                    got += os.read(fd, 4096)
                except OSError:
                    break
        print(f'pnw-sethost: no {pat!r}; got ...{got[-300:]!r}')
        return False
    ok = want(rb'login: ')
    check('ctermd: pnw-sethost gets a login prompt', ok)
    if ok:
        os.write(fd, b'root\r')
        ok = want(rb'Password:') and (os.write(fd, b'root\r') or True) and want(rb'# ')
        check('ctermd: and logs in', ok)
    if ok:
        os.write(fd, b'echo over cterm; who\r')
        check('ctermd: commands run, echoed and answered', want(rb'echo over cterm; who\r*\n+over cterm\r*\n(?s:.*)root +ttyp\d'))
        # bursts of more than dnetd queues, with nothing typed after: the end must come by itself
        con.cmd('cat' + ' /etc/rc' * 8 + ' > /tmp/b1; cat' + ' /tmp/b1' * 4 + ' > /tmp/burst; rm /tmp/b1', '^$')
        check('ctermd: 8 KB to send', int(con.cmd('cat /tmp/burst | wc').split()[2]) > 8000)
        for i in range(20):
            os.write(fd, b'cat /tmp/burst; echo done%d.\r' % i)
            ok = want(rb'\ndone%d\.' % i, 30)
            if not ok:
                break
        check('ctermd: long output arrives whole, unprompted', ok, f'round {i}')
        con.cmd('rm /tmp/burst', '^$')
        os.write(fd, b'exit\r')
        check('ctermd: logging out ends the session', want(rb'DISCONNECTED', 30))
    try:
        os.kill(pid, 9)
        os.waitpid(pid, 0)
    except OSError:
        pass
    os.close(fd)
    con.cmd('who', r'^(?!(?s:.*)ttyp)')

PNWNFT = os.environ.get('PNWNFT', os.path.expanduser('~/Source/PathNoWorks/build/tools/pnw-nft'))

def fald(con, api, tmp):
    """Incoming DAP: PathNoWorks's NFT tools, through cppdecnet, to fald."""
    con.cmd(os.environ.get('FALD', 'fald'))
    if os.environ.get('FALD'):
        print(con.cmd('ps'))
    con.cmd('mkdir /tmp/fs; echo hello there >/tmp/fs/a.txt; echo two >/tmp/fs/b.txt', '^$')
    if not os.path.exists(f'{PNWNFT}/pnw-dir'):
        print(f'skip fald: {PNWNFT} not built')
        return
    def nft(tool, *a):
        r = subprocess.run([f'{PNWNFT}/pnw-{tool}', '-s', api, *a], capture_output=True, text=True, timeout=120)
        return r.returncode, r.stdout + r.stderr
    who = 'PDPOS"root root"::'
    rc, out = nft('dir', who + '/tmp/fs/*')
    if os.environ.get('FALD'):  # e.g. FALD='fald -d /tmp/fald.log'
        print(con.cmd('cat /tmp/fald.log; ps'))
        print(con.buf)
    check('fald: a directory listing', rc == 0 and re.search(r'(?i)a\.txt', out) and re.search(r'(?i)b\.txt', out), out)
    rc, out = nft('type', who + '/tmp/fs/a.txt')
    check('fald: a file typed', rc == 0 and out.strip() == 'hello there', out)
    rc, out = nft('type', who + '[TMP.FS]A.TXT;1')
    check('fald: a VMS name, in any case', rc == 0 and out.strip() == 'hello there', out)
    rc, out = nft('dir', 'PDPOS"root wrong"::/tmp/fs/*')
    check('fald: a wrong password is refused', rc != 0, out)
    rc, out = nft('dir', 'PDPOS::/tmp/fs/*')
    check('fald: no account is refused', rc != 0, out)
    data = bytes((i * 7 + i // 256) & 255 for i in range(1500))
    open(f'{tmp}/bin.dat', 'wb').write(data)
    open(f'{tmp}/text.txt', 'w').write('line one\nline two\n\nlast\n')
    rc, out = nft('copy', f'{tmp}/bin.dat', who + '/tmp/fs/')
    rc2, out2 = nft('copy', f'{tmp}/text.txt', who + '[TMP.FS]')
    check('fald: files copied in', rc == 0 and rc2 == 0, out + out2)
    con.cmd('ls -l /tmp/fs/bin.dat; cat /tmp/fs/text.txt', r' 1500 [^\n]*bin.dat\r*\nline one\r*\nline two\r*\n\r*\nlast\r*\n$')
    os.unlink(f'{tmp}/bin.dat')
    rc, out = nft('copy', who + '/tmp/fs/bin.dat', f'{tmp}/back.dat')
    got = open(f'{tmp}/back.dat', 'rb').read() if os.path.exists(f'{tmp}/back.dat') else b''
    check('fald: a binary file comes back as it went', rc == 0 and got == data, out + f' {len(got)} bytes')
    rc, out = nft('rename', who + '/tmp/fs/b.txt', who + '/tmp/fs/c.txt')
    rc2, out2 = nft('delete', who + '/tmp/fs/a.txt')
    check('fald: rename and delete', rc == 0 and rc2 == 0, out + out2)
    con.cmd('ls /tmp/fs', r'^bin.dat\r*\nc.txt\r*\ntext.txt\r*\n$')
    rc, out = nft('type', who + '/etc/shadow')
    check('fald: as the user: root reads /etc/shadow', rc == 0 and 'root' in out, out)
    rc, out = nft('type', 'PDPOS"guest guest"::/etc/shadow')
    rc2, out2 = nft('type', 'PDPOS"GUEST GUEST"::[ETC]PASSWD.')
    check('fald: guest may not read /etc/shadow, but reads /etc/passwd', rc != 0 and rc2 == 0 and 'guest' in out2, out + out2)

PNWNCP = os.environ.get('PNWNCP', os.path.expanduser('~/Source/PathNoWorks/build/tools/pnw-ncp/pnw-ncp'))

def nml(con, api):
    """NICE: nmld tells the router (which has only "node @neighbours") our name."""
    con.cmd('ps', r'nmld')
    if not os.path.exists(PNWNCP):
        print(f'skip nml: {PNWNCP} not built')
        return
    def ncp(*a):
        r = subprocess.run([PNWNCP, '-s', api, *a], capture_output=True, text=True, timeout=60)
        return r.stdout + r.stderr
    for i in range(30):
        out = ncp('show', 'node', '63.152')
        if 'PDPOS' in out:
            break
        time.sleep(2)
    check('nml: the router learned our name', 'PDPOS' in out, out)
    out = ncp('tell', '63.152', 'show', 'executor')
    check('nml: TELL 63.152 SHOW EXECUTOR', re.search(r'(?i)node = 63.152 \(PDPOS\)', out) and
          re.search(r'(?i)identification = pdp11_os', out), out)
    con.cmd('ncp define node 63.150 name cppnod', '^$')          # a local name, for it to list
    out = ncp('tell', 'pdpos', 'show', 'known', 'nodes')
    con.cmd('ncp purge node cppnod', '^$')
    check('nml: TELL PDPOS SHOW KNOWN NODES', re.search(r'63.152 \(PDPOS\)', out) and re.search(r'63.150 \(CPPNOD\)', out), out)
    out = ncp('tell', 'pdpos', 'show', 'node', 'nosuch')
    check('nml: an unknown node', re.search(r'(?i)unrecognized component', out), out)
    out = ncp('tell', 'pdpos', 'show', 'known', 'circuits')
    check('nml: what it does not answer', re.search(r'(?i)unrecognized function', out), out)

def sethost(con):
    """CTERM: sethost to cppdecnet's gate, which runs tests/ctermhost.py."""
    con.send('sethost cppnod\r')
    con.expect(rb'Connected to CPPNOD', 60)
    con.expect(rb'Welcome to CPPNOD over CTERM\.\r*\n> ', 60)
    con.send('hello there\r')
    con.expect(rb"got 'hello there', 11 characters\r*\n> ", 30)
    check('sethost: a line there and an answer back', True)
    con.send('bye\r')
    con.expect(rb'Goodbye\.', 30)
    con.expect(rb'Connection to CPPNOD closed\.\r*\n# ', 30)
    check('sethost: the session ends when the program does', True)
    con.send('sethost cppnod\r')
    con.expect(rb'> ', 60)
    con.send('\x1dq')
    con.expect(rb'Connection to CPPNOD closed: session ended here\.\r*\n# ', 30)
    check('sethost: Ctrl-] q leaves', True)
    con.cmd('echo the terminal is back to normal', r'^the terminal is back to normal\r*\n$')
    con.cmd('sethost nosuch', r'sethost: nosuch: unknown node')

def dnauto(con, bin, conf, env):
    """/etc/decnet says AUTO: cppdecnet's MOP AUTOCONFIG gives the address."""
    state = f'{tmp}/state'
    os.mkdir(state)
    text = open(conf).read().replace(' --t3 5', ' --t3 5 --mop') + f'http --state {state}\n'
    open(conf, 'w').write(text)
    router = None

    def serve(settings):                # (re)start the server, with new settings if given
        nonlocal router
        if router:
            router.terminate()
            router.wait()
            router = None
        if settings:
            path = f'{state}/mop-autoconfig'
            old = open(path).read() if os.path.exists(path) else ''
            leases = [l for l in old.splitlines() if l.startswith('lease ')]
            open(path, 'w').write('\n'.join([f'settings enabled {settings}'] + leases) + '\n')
            log = open(f'{tmp}/decnetd-auto.log', 'a')
            router = subprocess.Popen([f'{bin}/decnetd', '-L', 'debug', conf], stdout=log, stderr=log, env=env, cwd=tmp)
            time.sleep(1)

    def stop():
        procs = [l.split() for l in con.cmd('ps').splitlines() if l.rstrip().endswith('dnetd')]
        con.cmd('kill ' + [p for p in procs if p[1] == '1'][0][0])
        time.sleep(2)

    def until(what, want, secs):
        for i in range(secs):
            out = con.cmd(what)
            if re.search(want, out):
                return out
            time.sleep(1)
        raise AssertionError(f'{what}: no {want!r} in {out!r}')

    def expiry():
        return int(re.search(r'# expires (\d+)', con.cmd('cat /etc/dnauto')).group(1))

    try:
        serve('63.160-63.170 70')
        stop()
        con.cmd(time.strftime('date %Y%m%d%H%M%S', time.gmtime()), 'UTC')    # as the server's
        con.cmd('echo AUTO pdpos > /etc/decnet')
        con.cmd('dnetd', r'dnetd: address 63\.160 PDPOS, from 63\.150 CPPNOD', 30)
        con.cmd('cat /etc/dnauto', r'\n63\.160 PDPOS\r*\n# expires \d+')
        until('ifconfig | grep ether', r'ether aa:00:04:00:a0:fc', 20)      # netd follows
        until('ncp show executor', r'63\.160 \(PDPOS\)(?s:.*)router = 63\.150', 20)
        con.cmd('loop cppnod', r'^Loop test to cppnod: 1 message')
        con.cmd('loop pdpos', r'^Loop test to pdpos: 1 message')          # its own name
        con.cmd('dnetd', r'already running')
        first = expiry()
        time.sleep(45)
        check('AUTO: the lease is renewed', expiry() > first, first)
        serve('63.165-63.170 70')         # 63.160 no longer allowed: moved at the next renewal
        until('cat /etc/dnauto', r'63\.165 PDPOS', 90)
        until('ncp show executor', r'63\.165 \(PDPOS\)(?s:.*)router = 63\.150', 40)
        con.cmd('loop cppnod', r'^Loop test to cppnod: 1 message')
        serve('63.165-63.170 3600')
        stop()
        con.cmd('dnetd', r'dnetd: address 63\.165 PDPOS', 30)
        serve(None)                       # no server: the address kept in the file
        stop()
        con.cmd('dnetd', r'keeping the address', 40)
        until('ncp show executor', r'63\.165 \(PDPOS\)', 20)
        stop()
        con.cmd('rm /etc/dnauto; dnetd', r'no MOP load server answered: still asking', 40)
        serve('63.165-63.170 3600')
        until('ncp show executor', r'63\.16[5-9] \(PDPOS\)', 60)      # a new one, the old unknown
        check('AUTO: asked until a server answered', True)
        stop()                            # and a fixed address again
        con.cmd('echo 63.152 PDPOS > /etc/decnet; dnetd; ls /etc/dnauto', r'/etc/dnauto: no such')
        until('ncp show executor', r'63\.152 \(PDPOS\)', 20)
    finally:
        serve(None)

def dntest():
    """DECnet: dnetd as an endnode, against cppdecnet's decnetd as the level 1
    router on the other end of the DELUA's UDP wire; then dnping loops back
    through our MIRROR."""
    global sim
    if not wire:
        return print('skip  DECnet: this simh has no Ethernet support')
    bin = os.environ.get('CPPDECNET', os.path.expanduser('~/Source/Decnet/cppdecnet/build/release/bin'))
    if not os.path.exists(f'{bin}/decnetd'):
        return print(f'skip  DECnet: no decnetd in {bin} (set CPPDECNET)')
    # A relay between simh and the peer: simh's UDP wire stops for good on
    # an ICMP error, which a peer restarting would give it.
    import threading
    side = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    side.bind(('127.0.0.1', 0))
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
        u.bind(('127.0.0.1', 0))
        rport = u.getsockname()[1]
    net.settimeout(None)
    def relay(a, b, to):
        while True:
            try:
                d = a.recv(2000)
                b.sendto(d, to)
            except OSError:
                pass
    threading.Thread(target=relay, args=(net, side, ('127.0.0.1', rport)), daemon=True).start()
    threading.Thread(target=relay, args=(side, net, ('127.0.0.1', xuport)), daemon=True).start()
    nport = side.getsockname()[1]
    conf = f'{tmp}/router.conf'
    open(conf, 'w').write(f'''routing 63.150 --type l1router
node 63.150 CPPNOD
node @neighbours
circuit eth-0 Ethernet udp:{rport}:127.0.0.1:{nport} --t3 5
object --number 17 --name FAL --file {bin}/dnfal --argument {tmp}/fal --argument rw
chost TEST --file {sys.executable} --argument {os.path.abspath('tests/ctermhost.py')}
api {tmp}/api.sock
''')
    fal = f'{tmp}/fal'
    os.mkdir(fal)
    os.mkdir(f'{fal}/sub')
    open(f'{fal}/hello.txt', 'w').write('Hello from CPPNOD.\nSecond line.\n')
    open(f'{fal}/notes.txt', 'w').write('notes\n')
    odd = bytes((i * 7 + 3) & 0xff for i in range(1300)) + bytes(20)      # binary, not whole blocks
    open(f'{fal}/odd.bin', 'wb').write(odd)
    env = dict(os.environ, HOME=tmp, XDG_STATE_HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_CACHE_HOME=tmp)
    log = open(f'{tmp}/decnetd.log', 'w')
    router = subprocess.Popen([f'{bin}/decnetd', '-L', os.environ.get('DNLEVEL', 'debug'), conf], stdout=log, stderr=log, env=env, cwd=tmp)
    try:
        con = sim = Console()
        con.login('root', 'root')
        con.expect(rb'# $')
        con.cmd('modload /lib/xu.mod && dnetd && netd', '^$')
        con.cmd('ifconfig | grep ether', r'ether aa:00:04:00:98:fc')                 # netd follows
        for i in range(20):
            out = con.cmd('ncp show executor')
            if 'router = 63.150' in out:
                break
            time.sleep(1)
        check('the router is found', 'Designated router = 63.150 (CPPNOD), level 1' in out, out)
        check('executor', 'Executor node = 63.152 (PDPOS)' in out and 'AA-00-04-00-98-FC' in out, out)
        if '--clk50' in sys.argv:     # the kernel starts at 60: three hellos put it right
            con.expect(rb'clock: the line clock is 50 Hz', 60)
            check('a 50 Hz line clock is found from the hellos', True)
        con.cmd('loop cppnod', r'^Loop test to cppnod: 1 message of 40 bytes')
        con.cmd('ncp loop node 63.150 count 10 length 300', r'10 messages of 300 bytes')
        con.cmd('loop cppnod length 1000', r'1 message of 1000 bytes')       # segmented both ways
        con.cmd('loop 63.199', r'loop: 63.199: (node unreachable|timed out)', 90)
        con.cmd('loop nosuch', r'loop: nosuch: unknown node')
        out = con.cmd('ncp show known nodes')
        check('known nodes', re.search(r'63.150 +CPPNOD +designated router', out) and
              re.search(r'63.152 +PDPOS +executor', out), out)
        con.cmd('ncp define node 63.160 name testnd; ncp show node testnd; ncp purge node testnd; ncp show node testnd',
                r'63.160 +TESTND(?s:.*)ncp: testnd: no such node')
        con.cmd('ncp show known links', r'^Link +Remote')
        only = os.environ.get('DNONLY')     # one of these alone, when debugging
        con.cmd('ncp show known circuits', r'ETH-0 +on +63.150 \(CPPNOD\)')
        if only in (None, 'nml'):
            nml(con, f'{tmp}/api.sock')
        if only in (None, 'dapfiles'):
            dapfiles(con, fal, odd)
        if only in (None, 'sethost'):
            sethost(con)
        if only in (None, 'falmount'):
            falmount(con, fal, odd)
        if only in (None, 'ctermd'):
            ctermd(con, f'{tmp}/api.sock')
            bbsdecnet(con, f'{tmp}/api.sock')
        if only in (None, 'fald'):
            fald(con, f'{tmp}/api.sock', tmp)
        out = con.cmd('ncp show executor')
        hz = 50 if '--clk50' in sys.argv else 60
        con.cmd('sysinfo | grep clock', rf'KW11-L line clock, {hz} Hz')
        took = []                   # simh's clock may be off at first, while it calibrates
        while len(took) < 6 and not (took and 19 < took[-1] < 22):
            t = time.time()
            con.cmd('sleep 20')
            took.append(time.time() - t)
        check('20 seconds take 20 seconds', 19 < took[-1] < 22, took)
        con.cmd('sysinfo | grep clock', rf'KW11-L line clock, {hz} Hz')
        check('nothing dropped or resent', re.search(r'resent 0 times, dropped 0', out), out)
        if only in (None, 'burst'):         # after that check: this node to itself drops some
            for i in range(4):
                con.cmd(f'stress dnet {i}', 'dnet passed', 120)
        # dnetd watches its worker: kill the worker and it comes back, finds the router and answers
        ps = con.cmd('ps')
        procs = [l.split() for l in ps.splitlines() if l.rstrip().endswith('dnetd')]
        check('dnetd is a supervisor and a worker', len(procs) == 2, ps)
        worker = [p for p in procs if p[1] != '1'][0][0]
        con.cmd(f'kill -9 {worker}')
        for i in range(30):
            out = con.cmd('ncp show executor')
            if 'router = 63.150' in out:
                break
            time.sleep(1)
        check('dnetd is restarted and finds its router', 'Designated router = 63.150 (CPPNOD)' in out, out)
        con.cmd('loop cppnod', r'^Loop test to cppnod: 1 message of 40 bytes')
    finally:
        router.terminate()
        router.wait()
        if os.environ.get('DNLOG'):
            shutil.copy(f'{tmp}/decnetd.log', os.environ['DNLOG'])
    # the other way: dnping, a node of its own, loops through our MIRROR
    time.sleep(1)
    r = subprocess.run([f'{bin}/dnping', '-c', conf, '63.152', '5', '200'], capture_output=True, text=True,
                       env=env, cwd=tmp, timeout=120)
    check('dnping loops through MIRROR', r.returncode == 0, r.stdout + r.stderr)
    con.cmd('ncp show known links', r'^Link')
    with open(f'{bin}/decnetd', 'rb') as f:
        if b'mop-autoconfig' in f.read():
            dnauto(con, bin, conf, env)
        else:
            print('skip  AUTO: this decnetd is built without MOPAUTO=yes (set CPPDECNET)')
    con.send('halt\r')
    con.expect(rb'system halted')

class Caller(Tel):
    """A BBS caller: a terminal that says its size and takes binary transmission."""
    def __init__(self, name, port, kind='utf8'):
        super().__init__(name, port)
        self.bin, self.zlast = False, b''
        self.kind, self.asked = kind, 0     # utf8, pc, vt (no colour) or plain (not ANSI)
    def recv(self):
        try:
            self.raw += self.s.recv(4096)
        except BlockingIOError:
            pass
        d, out, i = self.raw, bytearray(), 0
        while i < len(d):
            if d[i] != 255:
                out.append(d[i])
                i += 1
            elif i + 1 < len(d) and d[i + 1] == 255:
                out.append(255)
                i += 2
            elif i + 2 < len(d):
                if d[i + 2] == 0:           # BINARY: yes, both ways
                    self.s.sendall(bytes([255, {253: 251, 251: 253}[d[i + 1]], 0]))
                    self.bin = True
                i += 3
            else:
                break
        self.raw = d[i:]
        if b'\x1b[6n' in out and self.kind != 'plain':
            self.asked += 1
            # the far corner; then a half block and an e acute, each one column in UTF-8, three or two in the PC's characters
            self.s.sendall(b'\x1b[24;%dR' % (80 if self.asked == 1 else 2 if self.kind == 'utf8' else 4))
        if b'\x1b[c' in out and self.kind == 'vt':
            self.s.sendall(b'\x1b[?62;1;6c')
        return bytes(out)
    def sendb(self, b):
        self.s.sendall(b.replace(b'\xff', b'\xff\xff'))
    def do(self, *steps, timeout=30):
        """Pairs: wait for this, then send that (None: nothing)."""
        for pat, s in zip(steps[::2], steps[1::2]):
            m = self.expect(pat if isinstance(pat, bytes) else pat.encode(), timeout)
            if s is not None:
                self.send(s)
        return m
    def getc(self, timeout=20):
        end = time.time() + timeout
        while not self.buf:
            if time.time() > end:
                raise AssertionError(f'{self.name}: nothing comes')
            self.buf += self.recv()
            time.sleep(0.001)
        c, self.buf = self.buf[0], self.buf[1:]
        return c
    def getn(self, n, timeout=20):
        return bytes(self.getc(timeout) for _ in range(n))

def crc16(d):
    c = 0
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = (c << 1 ^ 0x1021 if c & 0x8000 else c << 1) & 0xffff
    return c

def ysend(c, name, data, spoil=False):
    """Send a file with YMODEM; spoil: damage a block once."""
    def want(*w):
        while (k := c.getc(40)) not in w:
            pass
        return k
    def block(n, d, size):
        nonlocal spoil
        d = d.ljust(size, b'\x1a' if n else b'\0')
        p = bytes([2 if size == 1024 else 1, n & 255, ~n & 255]) + d + struct.pack('>H', crc16(d))
        if spoil and n == 2:
            spoil = False
            c.sendb(p[:500] + b'X' + p[501:])
            assert want(6, 21) == 21
        c.sendb(p)
        assert want(6, 21) == 6, n
    want(67)
    block(0, name.encode() + b'\0' + str(len(data)).encode(), 128)
    want(67)
    for i in range(0, len(data), 1024):
        block(i // 1024 + 1, data[i:i + 1024], 1024)
    c.sendb(b'\4')
    if want(6, 21) == 21:
        c.sendb(b'\4')
        want(6)
    want(67)
    block(0, b'', 128)

def yrecv(c, g=False, lose=False):
    """Receive a YMODEM batch; g: streaming; lose: refuse a block once."""
    files = []
    def block():
        nonlocal lose
        while True:
            h = c.getc(30)
            if h == 4:
                return None, b''
            if h not in (1, 2):
                continue
            n, m = c.getn(2)
            size = 1024 if h == 2 else 128
            d, k = c.getn(size), c.getn(2)
            assert n == 255 - m and crc16(d) == k[0] << 8 | k[1], (n, m)
            if lose and n == 1:
                lose = False
                c.sendb(b'\x15')
                continue
            return n, d
    go = b'G' if g else b'C'
    while True:
        c.sendb(go)
        n, d = block()
        assert n == 0, n
        name, rest = d.split(b'\0', 1)
        if not name:
            c.sendb(b'\6')
            return files
        size = int(rest.split(b'\0')[0].split()[0])
        c.sendb((b'' if g else b'\6') + go)
        data, want = b'', 1
        while True:
            n, d = block()
            if n is None:
                c.sendb(b'\6')
                break
            assert n == want & 255, (n, want)
            want += 1
            data += d
            if not g:
                c.sendb(b'\6')
        files.append((name.decode(), data[:size]))

def zmodem(c, args, cwd, spoil=None, timeout=180, stop=None):
    """ZMODEM with lrzsz's sz or rz (args) on caller c's connection, the program in cwd.
    spoil: change the byte at that offset of what goes to the receiver, once.
    stop: (offset, junk): at that offset cancel, as a terminal program does, and send
    junk as though much more of the file were still on its way."""
    # its log to a file: a pipe left unread until the end stops it once full
    errf = tempfile.TemporaryFile()
    p = subprocess.Popen(args, cwd=cwd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errf)
    out = p.stdout.fileno()
    os.set_blocking(out, False)
    down = args[0] == 'rz'
    fed, sent, tail = 0, 0, c.buf
    c.buf = b''
    end = time.time() + timeout
    def spoilt(d, at):
        if spoil is None or not at <= spoil < at + len(d):
            return d
        d = bytearray(d)
        d[spoil - at] ^= 0x41
        return bytes(d)
    while p.poll() is None:
        if time.time() > end:
            p.kill()
            errf.seek(0)
            raise AssertionError(f'{args[0]}: too long; {errf.read()[-300:]!r}')
        d, tail = tail + c.recv(), b''
        if d:
            if down:
                d = spoilt(d, fed)
            fed += len(d)
            c.zlast = (c.zlast + d)[-2000:]
            try:
                p.stdin.write(d)
                p.stdin.flush()
            except BrokenPipeError:
                pass
        try:
            o = os.read(out, 65536)
        except BlockingIOError:
            o = b''
        if o:
            if stop and sent + len(o) > stop[0]:
                o = o[:stop[0] - sent]	# the rest never goes
            if not down:
                o = spoilt(o, sent)
            sent += len(o)
            c.sendb(o)
            if stop and sent >= stop[0]:
                p.kill()
                p.wait()
                c.sendb(b'\x18' * 8 + b'\x08' * 8)
                # in bursts, a second apart, as from a far end slowed by TCP/IP
                for i in range(0, len(stop[1]), 1000):
                    c.sendb(stop[1][i:i + 1000])
                    time.sleep(1)
                break
        if not d and not o:
            time.sleep(0.005)
    try:
        o = os.read(out, 65536)
        c.sendb(o)
    except BlockingIOError:
        pass
    # what the program took last may be the BBS talking again after the transfer
    c.buf = c.zlast + c.buf
    c.zlast = b''
    errf.seek(0)
    return p.returncode, errf.read().decode(errors='replace')

MAIN = r'for the menu\).*: \S*$'
def bbsinstall(con):
    con.cmd('bbs', r'not set up here')
    con.send('bbsadm -i\r')
    con.expect(rb"sysop's name on the BBS: ")
    con.send('Operator\r')
    con.expect(rb'characters: ')
    con.send('secret\r')
    con.expect(rb'Again: ')
    con.send('secret\r')
    con.expect(rb'The BBS is ready(?s:.*)# $')

def bbsjoin(c, name, pw='pass'):
    c.do('or NEW:', 'new\r', 'you want:', name + '\r', r'characters\):', pw + '\r', 'Again:', pw + '\r',
         'calling from', 'a test\r', 'Press a key', ' ', MAIN, None)

def bbson(c, name, pw):
    c.do('or NEW:', name + '\r', 'Password:', pw + '\r', 'Press a key', ' ', MAIN, None)

def bbstest():
    """The BBS: several callers over telnet, the sysop on the console."""
    global sim
    if not wire:
        return print('skip  BBS: this simh has no Ethernet support')
    con = sim = Console()
    con.login('root', 'root')
    con.expect(rb'# $')
    con.cmd(time.strftime('date %Y%m%d%H%M%S', time.gmtime()), 'UTC')
    bbsinstall(con)
    check('bbsadm -i sets it up', True)
    con.cmd('ls -ld /bbs; grep bbs /etc/passwd', r'^drwx------ .*\nbbs:x:')
    con.cmd('modload /lib/xu.mod && netd && telnetd; telnetd -b -u bbs -l /bin/bbs 8080', '^$')
    con.cmd('telnetd -u nobody -l /bin/bbs 99', 'no such user')
    con.cmd('telnetd -q', 'usage')
    def call(name):
        return Caller(name, web2port)
    # each kind of terminal gets the picture it can show
    art = open('apps/bbs/data/welcome.ans', 'rb').read()
    for kind, want in (('utf8', art.decode('cp437').encode()), ('pc', art), ('vt', None), ('plain', None)):
        c = Caller(kind, web2port, kind)
        out = c.expect(rb'(?s).*Sysop: Operator').group()
        c.s.close()
        ok = want in out and b'____' not in out if want else b'____' in out and not re.search(rb'[\x80-\xff]', out.split(b'____')[1])
        check(f'the welcome on a {kind} terminal', ok, out)
    a = call('ann')
    bbsjoin(a, 'Ann')
    check('a new caller joins', a.bin)
    b = call('bob')
    bbsjoin(b, 'Bob')
    con.cmd('who', r'bbs +ttyp\d(?s:.*)bbs +ttyp\d')
    con.cmd('ps -u bbs', r' bbs\r*\n(?s:.*) bbs\r*\n')
    a.send('w')
    a.do(r' 1.*Ann .*Main menu(?s:.*) 2.*Bob .*Main menu', None, MAIN, None)
    check('both are on', True)
    # messages
    a.do('', 'm', r'General.*\): \S*$', 'p', 'To .*:', '\r', 'Subject:', 'Hello there\r',
         ' 1\x1b.* ', 'A first line that is so long that it must be wrapped by the editor, as it has more than 75 characters\r',
         ' 3\x1b.* ', 'Second\x07 line\r', ' 4\x1b.* ', '/d 3\r', 'deleted', '/s\r', 'Posted as message 1', None)
    check('a message is posted', True)
    b.do('', 'm', r'General.*\): \S*$', 's', 'Hello there(?s:.*)wrapped by the(?s:.*)75 characters(?s:.*)uit:', 'r',
         r'Re: Hello there(?s:.*) 1\x1b.* ', '/q\r', 'Quoted: 3 lines', 'I agree |12 |15\r', ' 5\x1b.* ', '/s\r',
         'Posted as message 2', 'q', r'\): \S*$', 'q', MAIN, None)
    a.do(r'\): \S*$', 'n', r'answers #1(?s:.*)Ann wrote:(?s:.*)> A first(?s:.*)I agree \|12 \|15', '\r', 'the last', 'q', MAIN, None)
    check('and answered, with the text quoted', True)
    # mail, which a third caller cannot see
    a.do('', 'e', r'Mail.*\): \S*$', 'w', r'commas\):', 'bob\r', 'Subject:', 'Secret\r', ' 1\x1b.* ', 'psst\r', ' 2', '/s\r', 'Sent: mail 1',
         'q', MAIN, None)
    b.do('', 'e', r'\): \S*$', 'n', 'Secret(?s:.*)psst(?s:.*)uit:', 'q', r'\): \S*$', 'q', MAIN, None)
    c = call('cat')
    bbsjoin(c, 'Cat')
    c.do('', 'e', r'\): \S*$', 'r', 'number:', '1\r', 'No more messages', 'l', 'last 20', '\r', r'\): \S*$', 'n', 'No more messages', 'q', MAIN, None)
    check('mail is private', b'Secret' not in c.buf)
    # chat and pages
    a.do('', 'c', 'Ann has come in', None)
    b.send('c')
    a.do('Bob has come in', 'hello bob\r')
    b.do('Ann: hello bob', 'hello ann\r')
    a.do('Bob: hello ann', None)
    c.do('', 'p', 'which node', '1\r', 'Say:', 'dinner is ready\r', 'Sent', None)
    a.do(r'\*\*\* Cat: dinner is ready', '/q\r', MAIN, None)
    b.do('Ann has left', '/q\r', MAIN, None)
    check('chat and pages', True)
    # doors: one played, one with its time up, one hung up on
    a.do('', 'd', 'Which one', '5\r', 'cave', None)
    time.sleep(1)
    a.send('\x03')
    a.do('Press a key', ' ', 'Which one', '7\r', r'(?i)enterprise|klingon|trek', None)
    time.sleep(3)
    a.send('\x03')
    a.do('Press a key', ' ', 'Which one', '\r', MAIN, None, timeout=60)
    check('doors: ^C ends a game, and BASIC, without a prompt', True)
    c.do('', 'd', 'Which one', '1\r', '.', None)
    time.sleep(2)
    con.cmd('ps -u bbs', r'snake')
    c.close()
    time.sleep(6)
    out = con.cmd('ps -u bbs')
    check('hanging up ends the door and frees the node', 'snake' not in out and len(re.findall(r' bbs\r*\n', out)) == 2, out)
    # the sysop's screens
    con.scr.clear(); con.send('bbsadm\r')
    con.sexpect(r': Nodes(?s:.*)Ann (?s:.*)Bob ')
    con.send('2')
    con.sexpect(r': Users(?s:.*)Operator(?s:.*)Cat ')
    con.send('\x1b[B')
    con.sexpect(r'Ann ')
    con.send('\r')
    con.sexpect(r'Level \(200 and up')
    con.send('\x7f\x7f\x7f210\r')
    con.sexpect(r'Minutes')
    con.send('\r')
    con.sexpect(r'Ann changed')
    con.send('5')
    con.sexpect(r': Doors(?s:.*)Snake')
    con.send('a')
    con.sexpect(r'Name')
    con.send('Slow\r')
    con.sexpect(r'Command')
    con.send('sleep 500\r')
    con.sexpect(r'Level')
    con.send('\r')
    con.sexpect(r'Minutes')
    con.send('\x7f\x7f1\r')
    con.sexpect(r'Saved')
    con.send('1')
    con.sexpect(r': Nodes(?s:.*)1 +Ann(?s:.*)2 +Bob ')
    con.send('q')
    con.expect(rb'# $')
    check('bbsadm: levels and doors', True)
    b.do('', 'd', r'10\S*  Slow(?s:.*)Which one', '10\r')
    b.expect(rb'Time is up', 90)
    b.do('Press a key', ' ', 'Which one', '\r', MAIN, None)
    check('a door is stopped when its time is up', True)
    # the sysop's menu from the BBS: Ann has the level now
    a.do('', 'y', 'level 210', 'q', MAIN, 's', r': Nodes', '7', r': Settings(?s:.*)Minutes a day', 'q', MAIN, None)
    check('a sysop manages it from the BBS', True)
    # files: every byte value, and runs of what telnet might change
    odd = bytes(range(256)) * 9 + b'\r\r\0\r\n\xff\xff\0\r' * 300 + os.urandom(3000)
    b.do('', 'f', 'Number to open', '1\r', r'General.*\): \S*$', 'u', 'none:', 'y', 'Start sending now.*\n', None)
    ysend(b, 'odd.bin', odd, spoil=True)
    b.do('Received', None, 'Describe it:', 'All the bytes\r', 'Thank you', None, r'General.*\): \S*$', 'l', 'No files here yet', None)
    check('an upload waits for the sysop', True)
    b.do(r'General.*\): \S*$', 'u', 'none:', 'y', 'Start sending now.*\n', None)
    ysend(b, '../../passwd', b'x' * 5)
    b.do('Received', None, 'Describe it:', '\r', r'General.*\): \S*$', 'u', 'none:', 'y', 'Start sending now.*\n', None)
    ysend(b, '.hid den', b'y' * 5)
    b.do('cannot be its name', None, 'Name for it', '\r', r'General.*\): \S*$', None)
    b.do('', 'u', 'none:', 'y', 'Start sending now.*\n', None)
    ysend(b, 'a_name_longer_than_14.bin', b'z' * 5)
    b.do('keeps names of 14 characters only', None, 'Name for it', '\r', r'General.*\): \S*$', None)
    check('a name of more than 14 characters is refused where the disk would cut it', True)
    con.cmd('ls /bbs/files/area1', '^$')
    con.cmd('ls -a /bbs/hold /bbs/hold/00', r'^(?!(?s:.*)(up\d|hid))(?s:.*)odd\.bin(?s:.*)passwd')
    con.scr.clear(); con.send('bbsadm\r')
    con.sexpect(r': Nodes')
    con.send('4')
    con.sexpect(r': Files(?s:.*)General .* 0 +2 +/bbs/files/area')
    con.send('f')
    con.sexpect(r'files in General(?s:.*)odd\.bin +%d\* +Bob ' % len(odd))
    con.send('y')
    con.sexpect(r'odd\.bin is in the list now')
    con.send('\x1b[B')
    con.sexpect(r'passwd')
    con.send('d')
    con.sexpect(r'Delete the file')
    con.send('y')
    con.sexpect(r'passwd deleted')
    con.send('q')
    con.sexpect(r'General .* 1 +0 +/bbs')
    con.send('q')
    con.expect(rb'# $')
    con.cmd('ls /bbs/hold/00', '^$')
    con.cmd('ls -l /bbs/files/area1', r'^-rw------- .* bbs .* %d .*odd\.bin\r*\n$' % len(odd))
    check('the sysop approves one and deletes one', True)
    for what, key, kw in (('YMODEM', 'y', {'lose': True}), ('YMODEM-g', 'g', {'g': True})):
        b.do('', 'd', 'Download which', '1\r', 'none:', key, 'Start receiving now.*\n', None)
        got = yrecv(b, **kw)
        check(f'{what} brings back what was sent', got == [('odd.bin', odd)], [(n, len(d)) for n, d in got])
        b.do('Done', None, r'General.*\): \S*$', None)
    # ZMODEM, with lrzsz's programs, a byte spoilt on the way each time
    zdir = tempfile.mkdtemp()
    try:
        b.do('', 'd', 'Download which', '1\r', 'Receive with .*Ymodem-.*G.*none:', 'z', 'Start receiving now.*\n', None)
        t = time.time()
        st, err = zmodem(b, ['rz', '-b', '-y'], zdir, spoil=5000)
        t = time.time() - t
        path = os.path.join(zdir, 'odd.bin')
        got = open(path, 'rb').read() if os.path.exists(path) else b''
        check(f'ZMODEM brings back what was sent, past a spoilt byte, {len(odd) / t / 1000:.1f} KB/s', st == 0 and got == odd, (st, len(got), err[-400:]))
        b.do('Done', None, r'General.*\): \S*$', None)
        zup = os.urandom(20000) + odd[:3000]
        with open(os.path.join(zdir, 'zup.bin'), 'wb') as f:
            f.write(zup)
        b.do('', 'u', 'Send with .*Xmodem-.*1.*none:', 'z', 'Start sending now.*\n', None)
        t = time.time()
        st, err = zmodem(b, ['sz', '-b', 'zup.bin'], zdir, spoil=9000)
        t = time.time() - t
        b.do('Received', None, 'Describe it:', 'By Zmodem\r', 'Thank you', None, r'General.*\): \S*$', None)
        con.cmd('ls -l /bbs/hold/00', r' %d .*zup\.bin' % len(zup))
        check(f'ZMODEM takes an upload, past a spoilt byte, {len(zup) / t / 1000:.1f} KB/s', st == 0, err[-400:])
        with open(os.path.join(zdir, 'zbig.bin'), 'wb') as f:      # for the stopped upload below
            f.write(os.urandom(40000))
        # ^C is data on a raw line: one that meets a full pty used to be lost
        zc = (b'\x03' * 2000 + os.urandom(48)) * 30
        with open(os.path.join(zdir, 'zc.bin'), 'wb') as f:
            f.write(zc)
        b.do('', 'u', 'Send with .*none:', 'z', 'Start sending now.*\n', None)
        st, err = zmodem(b, ['sz', '-vvvvv', '-b', 'zc.bin'], zdir)
        b.do('Received', None, 'Describe it:', '\r', 'Thank you', None, r'General.*\): \S*$', None)
        con.cmd('ls -l /bbs/hold/00', r' %d .*zc\.bin' % len(zc))
        again = err.count('zgethdr: ZRPOS') - 1     # the first says where to start
        check('ZMODEM takes 60 KB of ^C, none lost on the way', st == 0 and again == 0, (st, again, err[-400:]))
        # stopped by the caller with more still coming: none of it is taken for keys
        b.do('', 'u', 'Send with .*none:', 'z', 'Start sending now.*\n', None)
        zmodem(b, ['sz', '-b', 'zbig.bin'], zdir, stop=(8000, b'qcHello from the rest of the file\r' * 300))
        b.do('Waiting for the rest', None, 'did not finish', None, r'General.*\): \S*$', 'l', r'odd\.bin', None, r'General.*\): \S*$', None)
        check('a stopped upload: what is still coming is not taken for keys', True)
    finally:
        shutil.rmtree(zdir)
    b.do('', 'd', 'Download which', '1\r', 'none:', 'y', 'Start receiving now.*\n', None)
    b.sendb(b'\x18\x18\x18')
    b.do('did not finish', None, r'General.*\): \S*$', 'l', r'odd\.bin +\d+ .* 3  All the bytes', None, r'\): \S*$', 'q', MAIN, None)
    check('a download is cancelled', True)
    # a file bigger than memory allows a program, by way of a directory elsewhere on the disk
    con.cmd('mkdir /pub; cat /bin/netd /bin/basic /bin/fald /bin/dnetd /bin/xedit > /pub/big; cp /etc/motd /pub/motd; wc /pub/big', None)
    con.scr.clear(); con.send('bbsadm\r')
    con.sexpect(r': Nodes')
    con.send('4')
    con.sexpect(r': Files')
    con.send('a')
    con.sexpect(r'hold other areas')
    con.send('n')
    con.sexpect(r'Put it under')
    con.send('\r')
    con.sexpect(r'Name')
    con.send('Big\r')
    con.sexpect(r'Directory')
    con.send('\x15/pub\r')
    con.sexpect(r'Level to see')
    con.send('\r')
    con.sexpect(r'Level to upload')
    con.send('\r')
    con.sexpect(r'Nobody can upload there')
    con.send('\x1b[B')
    con.sexpect(r'Big')
    con.send('f')
    con.sexpect(r'files in Big')
    con.send('s')
    con.sexpect(r'2 files added')
    con.send('qq')
    con.expect(rb'# $')
    size = int(con.cmd('wc /pub/big').split()[2])
    b.do('', 'f', 'Number to open', '2\r', r'Big.*\): \S*$', 'd', 'Download which', '1 2\r', 'none:', 'g', 'Start receiving now.*\n', None)
    t = time.time()
    got = yrecv(b, g=True)
    t = time.time() - t
    check(f'a batch of two, {size} bytes at {size // t / 1000:.1f} KB/s', [(n, len(d)) for n, d in got][0] == ('big', size) and got[1][0] == 'motd', [(n, len(d)) for n, d in got])
    zdir = tempfile.mkdtemp()
    try:
        b.do('Done', None, r'Big.*\): \S*$', 'd', 'Download which', '1 2\r', 'none:', 'z', 'Start receiving now.*\n', None)
        t = time.time()
        st, err = zmodem(b, ['rz', '-b', '-y'], zdir)
        t = time.time() - t
        sizes = {n: os.path.getsize(os.path.join(zdir, n)) for n in os.listdir(zdir)}
        check(f'a ZMODEM batch of two, {size} bytes at {size // t / 1000:.1f} KB/s', st == 0 and sizes.get('big') == size and 'motd' in sizes, (st, sizes, err[-300:]))
    finally:
        shutil.rmtree(zdir)
    b.do('Done', None, r'Big.*\): \S*$', 'u', 'takes no uploads', None, r'Big.*\): \S*$', 'q', MAIN, None)
    # FILE_ID.DIZ in the directory is the list's heading; callers may not send one
    b.do('', 'f', 'Number to open', '1\r', r'General.*\): \S*$', 'u', 'none:', 'y', 'Start sending now.*\n', None)
    ysend(b, 'FILE_ID.DIZ', b'mine now')
    b.do('it is not kept', None, r'General.*\): \S*$', 'q', MAIN, None)
    con.cmd("ls /bbs/files/area1 | grep -i diz; echo 'Programs |12of all kinds\x1b[2J and' > /pub/FILE_ID.DIZ; echo more >> /pub/FILE_ID.DIZ".replace('\x1b', ''), '^$')
    con.scr.clear(); con.send('bbsadm\r')
    con.sexpect(r': Nodes')
    con.send('4')
    con.sexpect(r': Files(?s:.*)Q quit')
    con.send('\x1b[B')
    con.sexpect(r'Big')
    con.send('f')
    con.sexpect(r'files in Big(?s:.*)Scan the directory')
    con.send('s')
    con.sexpect(r'0 files added')
    con.send('qq')
    con.expect(rb'# $')
    # FILES.BBS describes what is in it
    for f, l in (('FILES.BBS', ('--- The files ---', 'BIG         [ 12] Five programs, one after another, as one file to send', '            | and to take', 'motd  38  12-01-26  Short', 'nosuch.zip  Not here', '+ nor this')),):
        con.cmd(f'rm -f /pub/{f}', '^$')
        for x in l:
            con.cmd(f"echo '{x}' >> /pub/{f}", '^$')
    con.scr.clear(); con.send('bbsadm\r')
    con.sexpect(r': Nodes')
    con.send('4')
    con.sexpect(r': Files(?s:.*)Q quit')
    con.send('\x1b[B')
    con.sexpect(r'Big')
    con.send('f')
    con.sexpect(r'files in Big(?s:.*)Scan the directory')
    con.send('s')
    con.sexpect(r'0 files added, 2 described')
    con.send('qq')
    con.expect(rb'# $')
    out = b.do('', 'f', 'Number to open', '2\r', r'Big.*\): \S*$', 'l', r'Big.*\): \S*$', 'q').string
    b.do(MAIN, None)
    plain = re.sub(rb'\x1b\[[\d;]*m', b'', out).replace(b'\r', b'')
    check('FILE_ID.DIZ heads the list', b'  Programs |12of all kinds[2J and\n  more\n\n No  Name' in plain and b'FILE_ID' not in plain, plain)
    check('FILES.BBS describes the files', re.search(rb' big  .*\d +\n       Five programs, one after another, as one file to send\n       and to take\n', plain) and
          re.search(rb' motd  .* Short\n', plain) and b'FILES.BBS' not in plain, plain)
    # lrzsz, if this machine has it, for a second opinion
    if shutil.which('sb') and shutil.which('rb'):
        b.do('', 'f', 'Number to open', '1\r', r'General.*\): \S*$', None)
        os.mkdir(f'{tmp}/rb')
        with open(f'{tmp}/lr.bin', 'wb') as f:
            f.write(odd[::-1])
        def lrzsz(av, cwd):
            p = subprocess.Popen(av, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, cwd=cwd)
            os.set_blocking(p.stdout.fileno(), False)
            end = time.time() + 90
            while p.poll() is None and time.time() < end:
                b.buf += b.recv()
                if b.buf:
                    d, b.buf = b.buf, b''
                    p.stdin.write(d)
                    p.stdin.flush()
                d = p.stdout.read()
                if d:
                    b.sendb(d)
                time.sleep(0.005)
            d = p.stdout.read()         # its last answer, as it ends
            if d:
                b.sendb(d)
            p.kill()
            return p.wait()
        b.do('', 'u', 'none:', 'y', 'Start sending now.*\n', None)
        lrzsz(['sb', '-q', f'{tmp}/lr.bin'], tmp)
        b.do('Describe it:', 'from lrzsz\r', r'General.*\): \S*$', None)
        con.cmd('wc /bbs/hold/00/lr.bin', r' %d ' % len(odd))
        b.do('', 'd', 'Download which', '1\r', 'none:', 'y', 'Start receiving now.*\n', None)
        lrzsz(['rb', '-q'], f'{tmp}/rb')
        b.do('Done', None, r'General.*\): \S*$', 'q', MAIN, None)
        check('lrzsz sends and receives', open(f'{tmp}/rb/odd.bin', 'rb').read() == odd)
    else:
        print('skip  lrzsz: not here')
    # two posting at once
    for x in (a, b):
        x.do('', 'm', r'\): \S*$', 'a', 'Which area', '2\r', r'PDP-11.*\): \S*$', None)
    def many(x, who, n):
        for i in range(n):
            x.do('', 'p', 'To .*:', '\r', 'Subject:', f'{who} {i}\r', ' 1\x1b.* ', f'text of {who} {i}\r', ' 2\x1b.* ', '/s\r',
                 'Posted as message', None, r'PDP-11.*\): \S*$', None, timeout=60)
    import threading
    err = []
    def guard(*w):
        try:
            many(*w)
        except AssertionError as e:
            err.append(e)
    ts = [threading.Thread(target=guard, args=w) for w in ((a, 'ann', 25), (b, 'bob', 25))]
    [t.start() for t in ts]
    [t.join() for t in ts]
    check('two callers post at once', not err, err)
    raw = con.cmd('cat /bbs/msg/02.t0')
    check('none is lost or mixed', sorted(raw.split('\r\n')[:-1]) == sorted(f'text of {w} {i}' for w in ('ann', 'bob') for i in range(25)), raw)
    # a lock whose owner is dead, and a node
    con.cmd('echo 9999 > /bbs/lock/m02; ls /bbs/lock', 'm02')
    many(a, 'ann', 1)
    check('a dead program\'s lock is broken', True)
    ps = con.cmd('ps -u bbs')
    pid = [l.split()[0] for l in ps.splitlines() if l.rstrip().endswith(' bbs')][1]
    con.cmd(f'kill -9 {pid}; sleep 3')
    d = call('dan')
    d.do('or NEW:', 'nobody\r', 'Password:', 'x\r', 'Wrong name or password', None, timeout=40)
    d.do('or NEW:', 'bob\r', 'Password:', 'pass\r', 'Press a key', ' ', MAIN, 'w', r'  2\S*  (Bob|Ann) ', None, MAIN, None)
    check('the node of a killed session is used again', True)
    # upkeep, and the area purged to its number
    d.do('', 'm', r'\): \S*$', 'a', 'Which area', '1\r', r'General.*\): \S*$', 'r', 'number:', '2\r', 'uit:', 'd', 'Delete it', 'y', 'Deleted', 'q', r'\): \S*$', 'q', MAIN, None)
    con.cmd('bbsadm -m; tail /bbs/log', r'downloaded odd\.bin(?s:.*)upkeep: 1 old messages removed|upkeep: 1 old messages removed')
    con.cmd('ls /bbs/msg', r'01\.t1')
    d.do('', 'm', r'\): \S*$', 'r', 'number:', '1\r', 'A first line', 'q', r'\): \S*$', 'q', MAIN, None)
    check('a purge keeps the rest', True)
    # the second call under a name ends the first
    e = call('eve')
    e.do('or NEW:', 'bob\r', 'Password:', 'pass\r', 'on already', None, 'End that call', 'y', 'Press a key', ' ', MAIN, None, timeout=60)
    d.do('sysop has ended this call', None)
    # goodbye, and the connection closes
    e.do('', 'g', 'Leave the BBS', 'y', 'Thank you for calling', None)
    e.s.settimeout(15)
    while e.s.recv(100):
        pass
    check('goodbye hangs up', True)
    # wrong passwords close a name, after as many as the settings say
    con.scr.clear(); con.send('bbsadm\r')
    con.sexpect(r': Nodes')
    con.send('7')
    con.sexpect(r': Settings(?s:.*)Wrong passwords to lock \(0: no\) +5')
    con.send('\x1b[B' * 8)
    con.sexpect(r'Wrong passwords')
    con.send('\r')
    con.sexpect(r'Enter accepts')
    con.send('\x7f2\r')
    con.sexpect(r'Saved')
    con.send('q')
    con.expect(rb'# $')
    def bob(*says):
        c = call('bob again')
        c.do(*says)
        c.s.close()
        time.sleep(3)
    wrong = ('or NEW:', 'bob\r', 'Password:', 'no\r', 'Wrong name or password', None)
    right = ('or NEW:', 'bob\r', 'Password:', 'pass\r', 'Press a key', ' ', MAIN, None)
    bob(*wrong)
    bob(*right)
    bob(*wrong)                 # the right one started the count again
    bob('or NEW:', 'bob\r', 'Password:', 'no\r', 'too many wrong passwords', None)
    bob('or NEW:', 'bob\r', 'Password:', 'pass\r', 'too many wrong passwords', None)
    con.cmd('tail /bbs/log', 'Bob: closed after 2 wrong passwords')
    con.scr.clear(); con.send('bbsadm\r')
    con.sexpect(r': Nodes')
    con.send('2')
    con.sexpect(r': Users(?s:.*)Bob +\d+L')
    con.send('/')
    con.sexpect(r'Find')
    con.send('bob\r')
    con.sexpect(r'Bob ')
    con.send('l')
    con.sexpect(r'Bob unlocked')
    con.send('q')
    con.expect(rb'# $')
    bob(*right)
    check('wrong passwords lock a name, and the sysop opens it', True)
    # the other ways in: a serial line, and who may not
    l = Tel('tty0')
    l.send('\r')
    l.do = Caller.do.__get__(l)
    l.do('login: ', 'bbs\r', 'or NEW:', 'ann\r', 'Password:', 'pass\r', 'Press a key|on already', None)
    check('a serial line logs in as bbs without a password', True)
    l.close()
    time.sleep(3)               # hung up by now: the next call is a new one
    con.cmd('user lock bbs; user list', r'bbs .* locked')
    l = Tel('tty1')
    l.do = Caller.do.__get__(l)
    l.send('\r')
    l.do('login: ', 'bbs\r', 'Password: ', '\r', 'Login incorrect', None)
    con.cmd('user unlock bbs', '^bbs unlocked')
    l.do('login: ', 'guest\r', 'Password: ', 'guest\r', r'\$ $', 'su bbs\r', 'Password', '\r', r'\$ $', 'bbsadm\r', 'only root', None, r'\$ $', 'cat /bbs/users.dat\r', 'denied', None)
    check('user lock bbs closes it; su and others get nowhere', True)
    con.cmd("grep -v '^root' /etc/shadow > /tmp/s; echo root:-:open >> /tmp/s; cp /etc/shadow /tmp/o; cp /tmp/s /etc/shadow", '^$')
    l = Tel('tty2')
    l.do = Caller.do.__get__(l)
    l.send('\r')
    l.do('login: ', 'root\r', 'Login incorrect', None)
    con.cmd('cp /tmp/o /etc/shadow; rm /tmp/s /tmp/o', '^$')
    check('the superuser is never let in without a password', True)
    # config starts it at boot, and reads its own line back
    for want in ('(changed)', None):
        con.send('config\r')
        con.expect(rb'BBS \(port 2323\) +%s' % (b'off' if want else b'on '))
        if want:
            for k in ('\r',) + ('\x1b[B',) * 6 + ('\r',) + ('\x1b[B',) * 3 + ('\r', 's'):
                con.send(k)
                time.sleep(0.15)
            con.expect(rb'saved; the changes')
        con.send('q')
        con.expect(rb'# $')
    con.cmd('cat /etc/rc', r'modload /lib/xu\.mod && netd && telnetd -b -u bbs -l /bin/bbs 2323\r*\n')
    con.send('halt\r')
    con.expect(rb'system halted')
    time.sleep(0.5)
    rc, out = hostfsck(disk)
    check('fsck', rc == 0, out)
    sim.p.kill()
    sim.p.wait()
    r = subprocess.run([sys.executable, 'tools/upgrade.py', '--force', disk, built], capture_output=True, text=True)
    check('upgrade.py', r.returncode == 0, r.stdout + r.stderr)
    sys.path.insert(0, 'tools')
    import upgrade
    keep = upgrade.Image(disk).files
    check('an upgrade keeps the BBS', '/bbs/files/area1/odd.bin' in keep and keep['/bbs/users.dat'][5][:8] == b'Operator' and b'bbs:-:open' in keep['/etc/shadow'][5])


try:
    pettest() if '--pets' in sys.argv else cconly() if '--cc' in sys.argv else nfstest() if '--nfs' in sys.argv else ftpmounttest() if '--ftpmount' in sys.argv else bbstest() if '--bbs' in sys.argv else dntest() if '--decnet' in sys.argv else webtest() if '--web' in sys.argv else ftptest() if '--ftp' in sys.argv else tlstest() if '--tls' in sys.argv else telnat() if '--telnet' in sys.argv else socktest() if '--sock' in sys.argv else arctest() if '--arc' in sys.argv else ratest() if '--ra' in sys.argv else writetest() if '--writes' in sys.argv else extprof() if '--extprof' in sys.argv else speedtest() if '--speed' in sys.argv else parttest() if '--part' in sys.argv else rptest() if '--rp' in sys.argv else tcptest() if '--tcp' in sys.argv else iptest() if '--ip' in sys.argv else nettest() if '--net' in sys.argv else fscktest() if '--fsck' in sys.argv else texttools() if '--text' in sys.argv else script() if '--script' in sys.argv else tools() if '--tools' in sys.argv else rlboot3() if '--rlboot3' in sys.argv else badboot() if '--badboot' in sys.argv else rl() if '--rl' in sys.argv else upgrade() if '--upgrade' in sys.argv else serial() if kl or both else main()
    print(f'login test: all {passed} checks passed')
except AssertionError as e:
    print('FAIL', e)
    if sim:
        print('console tail:', (sim.buf + sim.recv())[-800:])
    sys.exit(1)
finally:
    if sim:
        sim.p.kill()
    shutil.rmtree(tmp)
