#!/usr/bin/env python3
"""nice(2) and nice(1): the default, an increment, the 0..7 limits, and that
only the super-user may lower the value."""
import os, pty, re, socket, subprocess, sys, tempfile, time

simh = os.path.abspath(sys.argv[1])
verbose = '-v' in sys.argv
tmp = tempfile.mkdtemp(prefix='pdp11os-sched-')
disk = f'{tmp}/disk.img'
subprocess.run(['cp', '--sparse=always', 'build/disk.img', disk], check=True)
with socket.socket() as s:
    s.bind(('127.0.0.1', 0))
    port = s.getsockname()[1]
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
    def cmd(self, c, pat=None, timeout=60):
        self.send(c + '\r')
        self.expect(re.escape(c.encode()) + rb'\r*\n')
        out = self.expect(rb'(?s)(.*?)(?:^|(?<=\n))[$#] $', timeout).group(1).decode()
        if pat is not None:
            check(c, re.search(pat, out), out)
        return out

con = Console(open('sim/boot.ini').read().replace('run/disk.img', disk).replace(':2311', f':{port}'))
con.expect(rb'login: ')
con.send('root\r')
con.expect(rb'Password: ')
con.send('root\r')
con.expect(rb'# $')
con.cmd('sysinfo', r'cpu +11/70, split I/D')
con.cmd('nice', r'nice: 0')
con.cmd('nice -n 3 nice', r'nice: 3')
con.cmd('nice nice', r'nice: 4')                                # the default increment
con.cmd('nice -n 20 nice', r'nice: 7')                          # clamped
con.cmd('nice -n 5 nice -n -2 nice', r'nice: 3')                # root may lower it
con.cmd('nice -n 3 sh -c "nice; nice -n 2 nice"', r'(?s)nice: 3.*nice: 5')   # inherited, adds up
out = con.cmd('cd /tmp; nohup sh -c "echo hi; ps | grep -c nohup" ; cat nohup.out')
check('nohup: output goes to nohup.out', 'hi' in out, out)
con.cmd('nohup nosuchcmd; cat nohup.out', r'nosuchcmd')
out = con.cmd('nohup sleep 30 & sleep 1; ps | grep sleep')
check('nohup: detached from the terminal', re.search(r'root\s+-\s+S.*sleep', out), out)
con.cmd('kill $!', None)
con.cmd('rm -f nohup.out; cd /')
con.cmd('su guest', None)
out = con.cmd('nice -n 5 nice -n -1 nice')
check('guest cannot lower nice', 'nice: 4' not in out and 'nice: 5' not in out, out)
con.cmd('exit', None)
con.send('halt\r')
con.expect(rb'system halted')
time.sleep(0.5)
con.p.kill()
con.p.wait()
print(f'scheduler test: all {passed} checks passed')
