#!/usr/bin/env python3
"""Boot a copy of build/disk.img in simh; log in on the console and several
DZ11 lines at once; exercise the system; halt; check the filesystem."""
import os, pty, re, shutil, socket, subprocess, sys, tempfile, time

simh = os.path.abspath(sys.argv[1])
verbose = '-v' in sys.argv
tmp = tempfile.mkdtemp(prefix='pdp11os-')
disk = f'{tmp}/disk.img'
rlroot = '--rlroot' in sys.argv or '--rlboot3' in sys.argv
built = 'build/big.img' if '--big' in sys.argv else 'build/rlroot.img' if rlroot else 'build/disk.img'
subprocess.run(['cp', '--sparse=always', built, disk], check=True)
with socket.socket() as s:
    s.bind(('127.0.0.1', 0))
    port = s.getsockname()[1]
with socket.socket() as s:
    s.bind(('127.0.0.1', 0))
    klport = s.getsockname()[1]
kl, both = '--kl' in sys.argv, '--both' in sys.argv
ini = open('sim/pdp2011.ini' if kl else 'sim/rlboot.ini' if rlroot else 'sim/boot.ini').read().replace('run/disk.img', disk).replace('run/rlroot.img', disk).replace(':2311', f':{port}')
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
open(f'{tmp}/boot.ini', 'w').write(ini)
sim = None
passed = 0

class Line:
    def __init__(self, name):
        self.name, self.buf, self.log = name, b'', b''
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
            time.sleep(0.01)
    def cmd(self, c, pat=None, timeout=60):
        """Run a command; return its output up to the next prompt."""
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

class Console(Line):
    def __init__(self):
        super().__init__('console')
        self.fd, slave = pty.openpty()  # simh wants a terminal for console input
        self.p = subprocess.Popen([simh, f'{tmp}/boot.ini'], stdin=slave, stdout=slave,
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

    a.cmd('id', r'uid=10\(guest\) gid=10 euid=10')
    a.cmd('whoami', r'^guest\r*\n$')
    con.cmd('whoami', r'^root\r*\n$')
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
    con.cmd('ls /home; grep alice /etc/passwd /etc/shadow; ls /etc', r'^guest\r*\n(?![^$]*alice)(?![^$]*\.(new|old))')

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
    up = [sys.executable, 'tools/upgrade.py', disk, built]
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
    con.cmd('cat /bin/* > /tmp/x; cat /tmp/x /tmp/x /tmp/x > /mnt/big', '^$')
    con.cmd('cp /mnt/big /mnt1/big', '^$')
    con.cmd('mkdir /mnt1/w; cd /mnt1/w; stress; cd /', 'all passed', 180)
    # both packs and the RP06 at once, from three processes
    con.cmd('cp /mnt/big /mnt1/c & cp /mnt1/big /mnt/c & cat /mnt/big > /tmp/y; sleep 20', None, 120)
    sums = [con.cmd(f'wc {f}').split()[:3] for f in ('/tmp/y', '/mnt/big', '/mnt1/big', '/mnt/c', '/mnt1/c')]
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
    check('df sees files', 100 < used < 1000, used)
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
    con.cmd('mem', r'processes')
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

try:
    script() if '--script' in sys.argv else tools() if '--tools' in sys.argv else rlboot3() if '--rlboot3' in sys.argv else badboot() if '--badboot' in sys.argv else rl() if '--rl' in sys.argv else upgrade() if '--upgrade' in sys.argv else serial() if kl or both else main()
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
