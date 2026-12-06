#!/usr/bin/env python3
"""The TU58 driver.  Boot 1: tu58d serving image files; make, fill, check and
mount file systems on /dev/tu0 and tu1.  Boot 2: tu58d on tty7 (simh's KL11 receives only about 60 characters a second) talking RSP to
a real emulator, tu58fs (github.com/RichardPar/tu58fs), through a socat bridge
to simh's serial line, doing the same."""
import os, pty, re, shutil, socket, subprocess, sys, tempfile, time

simh = os.path.abspath(sys.argv[1])
verbose = '-v' in sys.argv
tmp = tempfile.mkdtemp(prefix='pdp11os-tu-')
disk = f'{tmp}/disk.img'
subprocess.run(['cp', '--sparse=always', 'build/disk.img', disk], check=True)
for n in (0, 1):
    open(f'{tmp}/tape{n}.img', 'wb').truncate(512 * 512)

def freeport():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]

passed = 0
def check(what, ok, detail=''):
    global passed
    if not ok:
        raise AssertionError(f'{what}: {detail!r}')
    passed += 1
    print('ok  ', what)

class Console:
    def __init__(self, ini):
        open(f'{tmp}/boot.ini', 'w').write(ini)
        self.buf = b''
        self.fd, slave = pty.openpty()
        self.p = subprocess.Popen([simh, f'{tmp}/boot.ini'], stdin=slave, stdout=slave, stderr=slave,
                                  start_new_session=True)
        os.close(slave)
        os.set_blocking(self.fd, False)
    def expect(self, pat, timeout=60):
        end = time.time() + timeout
        while True:
            m = re.search(pat, self.buf)
            if m:
                self.buf = self.buf[m.end():]
                return m
            if time.time() > end:
                raise AssertionError(f'no {pat!r}; got ...{self.buf[-800:]!r}')
            try:
                d = os.read(self.fd, 4096)
            except OSError:
                d = b''
            if verbose and d:
                print(d.decode(errors='replace'), end='')
            self.buf += d
            time.sleep(0.01)
    def send(self, s):
        os.write(self.fd, s.encode())
    def login(self):
        self.expect(rb'login: ')
        self.send('root\r')
        self.expect(rb'Password: ')
        self.send('root\r')
        self.expect(rb'# $')
    def cmd(self, c, pat=None, timeout=600):
        self.send(c + '\r')
        self.expect(re.escape(c.encode()) + rb'\r*\n')
        out = self.expect(rb'(?s)(.*?)(?:^|(?<=\n))[$#] $', timeout).group(1).decode()
        if pat is not None:
            check(c, re.search(pat, out), out)
        return out
    def halt(self):
        self.send('halt\r')
        self.expect(rb'system halted')
        time.sleep(0.5)
        self.p.kill()
        self.p.wait()

def tapework(con, tag):
    """The same checks for both transports."""
    con.cmd('mkdir -p /mnt /mnt2')
    con.cmd('mkfs /dev/tu0; mount /dev/tu0 /mnt; mount', r'/dev/tu0 on /mnt, \d+ blocks')
    con.cmd('df', r'tu0 +\d+ +\d+ +\d+')
    con.cmd('echo hello %s > /mnt/f; cp /bin/ls /mnt/ls; cp /bin/ls /tmp/ls; ls /mnt' % tag, r'(?s)f\r*\nls')
    con.cmd('umount /mnt; mount /dev/tu0 /mnt; cat /mnt/f', r'hello %s' % tag)
    con.cmd('cp /mnt/ls /tmp/ls2; wc /tmp/ls /tmp/ls2', r'(\d+) /tmp/ls\r*\n\s*\d+\s+\d+\s+\1 /tmp/ls2')
    con.cmd('umount /mnt; fsck /dev/tu0', r'')
    con.cmd('mkfs /dev/tu1; mount /dev/tu1 /mnt2; echo second > /mnt2/g; sync; cat /mnt2/g; umount /mnt2', r'second')
    con.cmd('mount /dev/tu0 /mnt; mount /dev/tu1 /mnt2; mount; umount /mnt; umount /mnt2',
            r'(?s)/dev/tu0 on /mnt,.*/dev/tu1 on /mnt2,')

# the drive on the other side of ttyS3: tu58fs, from the TU58FS environment variable
tu58fs = os.environ.get('TU58FS') or shutil.which('tu58fs') or os.path.expanduser('~/Source/tu58fs/bin-linux-x86_64/tu58fs')
if not os.path.exists(tu58fs) or not shutil.which('socat'):
    sys.exit('needs tu58fs (set TU58FS) and socat')
port = freeport()
base = open('sim/boot.ini').read().replace('run/disk.img', disk).replace(':2311', f':{port}')

# ---- boot 1: image files ----
con = Console(base)
con.login()
con.cmd('tu58d -f /tmp/t0 /tmp/t1')
con.cmd('ls /dev/tu0 /dev/tu1 /dev/tuctl', r'(?s)/dev/tu0\r*\n.*/dev/tu1\r*\n.*/dev/tuctl\r*\n$')
tapework(con, 'files')
con.cmd('tu58d -f /tmp/t0', r'/dev/tuctl: ')                    # one daemon at a time
# leave the next boot a ttys without ttyS3, the line the drive is on
con.cmd('echo console > /etc/ttys; echo tty0 >> /etc/ttys', None)
con.halt()

# ---- boot 2: RSP over ttyS3 ----
ini = base.replace(f':{port}', f':{port};notelnet')	# the drive is on the last DZ11 line
con = Console(ini)
for _ in range(100):                    # wait for simh to listen, then take DZ11 lines 0-6
    try:
        idle = [socket.create_connection(('127.0.0.1', port)) for _ in range(7)]
        break
    except ConnectionRefusedError:
        time.sleep(0.2)
bridge = subprocess.Popen(['socat', f'PTY,link={tmp}/tty,raw,echo=0', f'TCP:127.0.0.1:{port}'])
while not os.path.exists(f'{tmp}/tty'):
    time.sleep(0.1)
emu = subprocess.Popen(['stdbuf', '-o0', '-e0', tu58fs] + (['-dbg', '-v'] if verbose else []) + ['-p', f'{tmp}/tty', '-b', '38400', '-bk', '--api', '8081', '-d', '0', 'w', f'{tmp}/tape0.img',
                        '-d', '1', 'w', f'{tmp}/tape1.img'],
                       stdout=open(os.environ.get('TU58LOG', os.devnull), 'w'), stderr=subprocess.STDOUT)
con.login()
con.cmd('tu58d %s-b 38400 -l /dev/tty7' % ('-t ' if verbose else ''), None)
con.cmd('mkdir /mnt /mnt2', None)
con.cmd('ls /dev/tty7', r'tty7')
tapework(con, "rsp")
emu.kill()
bridge.kill()
con.halt()
print(f'{passed} passed')
shutil.rmtree(tmp)
