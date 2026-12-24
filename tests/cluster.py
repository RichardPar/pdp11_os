#!/usr/bin/env python3
"""The cluster: two simh 11/70s joined by a UDP-tunnelled Ethernet (no privilege
needed), each with a copy of build/disk.img.  They find each other with
clusterd; crun and cpar start programs on each other, as root and as a user;
a wrong key is refused; and one is halted while it has a job, which is run
again on the other.

	tests/cluster.py [simh]

Run from the top of the tree after make.  About four minutes."""
import os, re, socket, subprocess, sys, tempfile, time

simh = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else None
if not simh:
    simh = subprocess.run(['make', '-s', '-f', 'config.mk', '-f', '-'], input='TOP := .\nprint: ; @echo $(SIMH)\n',
                          capture_output=True, text=True).stdout.strip()
tmp = tempfile.mkdtemp(prefix='pdp11os-cluster-')
fails = 0

def port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]

def check(what, ok, got=''):
    global fails
    print(('ok    ' if ok else 'FAIL  ') + what, flush=True)
    if not ok:
        fails += 1
        print('      got: ' + repr(got[-300:]))

class Node:
    def __init__(self, n, dz, mine, theirs):
        disk = f'{tmp}/disk{n}.img'
        subprocess.run(['cp', '--sparse=always', 'build/disk.img', disk], check=True)
        ini = (f'set cpu 11/70 4M\nset cpu idle\nset rp0 rp06\nattach -f rp0 SIMH {disk}\nset dz lines=8\n'
               f'attach dz 127.0.0.1:{dz}\nset xu enabled\nset xu mac=08:00:2B:01:02:0{n}\n'
               f'attach xu udp:{mine}:127.0.0.1:{theirs}\nset noasynch\nboot rp0\n')
        open(f'{tmp}/n{n}.ini', 'w').write(ini)
        self.p = subprocess.Popen([simh, f'{tmp}/n{n}.ini'], stdin=subprocess.PIPE,
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.dz = dz
        self.s = None
        for _ in range(100):
            try:
                self.s = socket.create_connection(('127.0.0.1', dz))
                break
            except OSError:
                time.sleep(0.3)
        self.s.settimeout(0.2)
        self.buf = b''
        self.prompt = r'# $'

    def expect(self, rx, t=60):
        end = time.time() + t
        while time.time() < end:
            m = re.search(rx.encode(), self.buf)
            if m:
                out, self.buf = self.buf[:m.end()], self.buf[m.end():]
                return out.decode(errors='replace')
            try:
                d = self.s.recv(4096)
                if d:
                    self.buf += d.replace(b'\r', b'')
            except socket.timeout:
                pass
        raise TimeoutError(f'waiting for {rx!r}; have {self.buf[-200:]!r}')

    def login(self, user='root', pw='root', prompt=r'# $'):
        self.s.sendall(b'\r')
        self.expect('login: ', 120)
        self.s.sendall(user.encode() + b'\r')
        self.expect('assword: ')
        self.s.sendall(pw.encode() + b'\r')
        self.prompt = prompt
        self.expect(prompt)

    def run(self, c, t=120):
        self.s.sendall(c.encode() + b'\r')
        return self.expect(r'\n[^\n]*' + self.prompt, t)

    def kill(self):
        self.p.kill()

dz = [port(), port()]
udp = [port(), port()]
nodes = [Node(1, dz[0], udp[0], udp[1]), Node(2, dz[1], udp[1], udp[0])]
a, b = nodes
try:
    for n, c in enumerate(nodes, 1):
        c.login()
        c.run(f'echo 10.0.0.{n} > /etc/net; echo 255.255.255.0 >> /etc/net; echo 10.0.0.254 >> /etc/net; echo 10.0.0.254 >> /etc/net')
        c.run(f'echo node{n} > /etc/hostname')
        c.run('echo name lab > /etc/cluster; echo key s3cret >> /etc/cluster; echo root yes >> /etc/cluster; chmod 600 /etc/cluster')
        c.run('modload /lib/xu.mod')
        c.run('netd')
        c.run('clusterd')
    time.sleep(20)
    for n, c in enumerate(nodes, 1):
        o = c.run('cluster')
        check(f'node{n} sees both machines', re.search(r'node1 .*(self|up)', o) and re.search(r'node2 .*(self|up)', o) is not None, o)
    o = a.run('crun -n node2 cat /etc/hostname; echo status $?')
    check('crun runs a program on the other machine', re.search(r'node2\nstatus 0', o) is not None, o)
    o = a.run('echo hello | crun -n node2 cat; echo status $?')
    check('crun carries standard input', 'hello\nstatus 0' in o, o)
    o = a.run('crun -n node2 test -f /nonexistent; echo status $?')
    check("crun gives the program's exit status", 'status 1' in o, o)
    o = a.run('crun -n node2 cat /nonexistent; echo status $?')
    check('crun carries standard error', 'no such file' in o and 'status 1' in o, o)
    a.run('echo /etc/hostname > /tmp/j; echo /etc/hostname >> /tmp/j; echo /etc/hostname >> /tmp/j; echo /etc/hostname >> /tmp/j')
    o = a.run('cpar -j 4 cat {} < /tmp/j; echo status $?')
    check('cpar spreads jobs over both machines', 'node1' in o and 'node2' in o and 'status 0' in o, o)
    o = a.run('cpar -r -j 2 cat {} < /tmp/j; echo status $?')
    check('cpar -r keeps them off this one', 'node1' not in o and o.count('node2') >= 4 and 'status 0' in o, o)
    a.run('echo name lab > /etc/cluster; echo key wrong >> /etc/cluster')
    o = a.run('crun -n node2 id; echo status $?')
    check('a wrong key is refused', 'permission denied' in o and 'status 255' in o, o)
    a.run('echo name lab > /etc/cluster; echo key s3cret >> /etc/cluster; echo root yes >> /etc/cluster')
    g = Node.__new__(Node)
    g.__dict__.update(a.__dict__)
    g.s = socket.create_connection(('127.0.0.1', dz[0]))
    g.s.settimeout(0.2)
    g.buf = b''
    g.login('guest', 'guest', r'\$ $')
    o = g.run('crun -n node2 id; echo status $?')
    check('a user runs as that user there', 'uid=10(guest)' in o and 'status 0' in o, o)
    o = g.run('cat /etc/cluster')
    check('the key is for root alone', 'permission denied' in o, o)
    a.run('echo 30 > /tmp/k; echo 30 >> /tmp/k')
    a.s.sendall(b'cpar -j 2 sleep {} < /tmp/k; echo status $?\r')
    time.sleep(12)
    b.kill()
    o = a.expect(r'status \d+\n', 300)
    check('a job on a machine that is lost is run again elsewhere', 'status 0' in o, o)
    time.sleep(5)
    o = a.run('cluster')
    check('the lost machine is shown down', re.search(r'node2 .* down', o) is not None, o)
finally:
    for c in nodes:
        c.kill()
print('cluster:', 'all passed' if not fails else f'{fails} failed')
sys.exit(1 if fails else 0)
