#!/usr/bin/env python3
"""TCP through netd, measured: a disk image boots in simh (an 11/70 with a
DELUA, on simh's NAT, not idling), makes a file of about 1.7 MB, and sends it
to this machine with nc, then takes as much back; each REPS times.

For each direction it reports the rate, the Ethernet frames each way (from
ifconfig) with the data they carried a frame, and the context switches the
transfer cost (from mem, on a system that counts them).  Under simh the rate
is set more by simh than by the guest; the frames and the switches are what
a change to the network code moves.

usage: tests/netbench.py simh [disk.img] [reps]"""
import os, pty, re, socket, subprocess, sys, tempfile, time

simh = os.path.abspath(sys.argv[1])
img = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else 'build/disk.img')
reps = int(sys.argv[3]) if len(sys.argv) > 3 else 2
tmp = tempfile.mkdtemp(prefix='netbench-')
subprocess.run(['cp', '--sparse=always', img, f'{tmp}/disk.img'], check=True)

def freeport():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]
ptx, prx = freeport(), freeport()
open(f'{tmp}/boot.ini', 'w').write(f'''set cpu 11/70 4M
set cpu noidle
set rp0 rp06
attach -f rp0 SIMH {tmp}/disk.img
set dz disabled
set xu enabled
set xu mac=08:00:2B:01:02:03
attach xu nat:tcp={ptx}:10.0.2.15:5001,tcp={prx}:10.0.2.15:5002
set noasynch
boot rp0
''')

fd, slave = pty.openpty()           # simh wants a terminal for its console
sim = subprocess.Popen([simh, f'{tmp}/boot.ini'], stdin=slave, stdout=slave, stderr=slave,
                       start_new_session=True)
os.close(slave)
os.set_blocking(fd, False)
buf = b''

def expect(pat, timeout=120):
    global buf
    end = time.time() + timeout
    while True:
        m = re.search(pat, buf)
        if m:
            out, buf = buf[:m.start()], buf[m.end():]
            return out
        if time.time() > end:
            raise SystemExit(f'netbench: no {pat!r}; got ...{buf[-400:]!r}')
        try:
            buf += os.read(fd, 4096)
        except OSError:
            time.sleep(0.02)

def cmd(c, timeout=120):
    os.write(fd, (c + '\r').encode())
    expect(re.escape(c.encode()) + rb'\r*\n')
    return expect(rb'(?:^|(?<=\n))# $', timeout).decode()

def counts():
    """Frames received and sent, and context switches (None if not counted)."""
    m = re.search(r'(\d+) received, (\d+) sent', cmd('ifconfig'))
    w = re.search(r'context switches (\d+)', cmd('mem'))
    return int(m.group(1)), int(m.group(2)), int(w.group(1)) if w else None

def run(direction, size):
    """One transfer; its seconds and the counts it moved."""
    c0 = counts()
    if direction == 'send':         # the guest sends: read to the end
        cmd('nc -l 5001 < /tmp/big > /dev/null &')
        time.sleep(1)
        s = socket.create_connection(('127.0.0.1', ptx))
        t0, got = time.time(), 0
        while (d := s.recv(65536)):
            got += len(d)
        t = time.time() - t0
        if got != size:
            raise SystemExit(f'netbench: {got} bytes of {size}')
    else:                           # the guest receives: it ends when we do
        cmd('sleep 1000 | nc -l 5002 > /dev/null &')
        time.sleep(1)
        s = socket.create_connection(('127.0.0.1', prx))
        data = os.urandom(size)
        t0 = time.time()
        s.sendall(data)
        s.shutdown(socket.SHUT_WR)
        while s.recv(65536):
            pass
        t = time.time() - t0
    s.close()
    time.sleep(1)
    c1 = counts()
    return t, c1[0] - c0[0], c1[1] - c0[1], None if c0[2] is None else c1[2] - c0[2]

try:
    expect(rb'login: ')
    os.write(fd, b'root\r')
    expect(rb'Password: ')
    os.write(fd, b'root\r')
    expect(rb'# $')
    cmd('modload /lib/xu.mod && netd')
    cmd('cp /bin/netd /tmp/a; cat /tmp/a /tmp/a /tmp/a /tmp/a > /tmp/b; '
        'cat /tmp/b /tmp/b /tmp/b /tmp/b > /tmp/big; rm /tmp/a /tmp/b')
    size = int(cmd('wc /tmp/big').split()[2])
    cmd('ping -c 1 10.0.2.2', 30)   # ARP done, the NAT awake
    print(f'netbench: {os.path.basename(img)}, {size} bytes each way, {reps} times')
    for direction, label in (('send', 'guest sends'), ('recv', 'guest receives')):
        r = [run(direction, size) for _ in range(reps)]
        data = [(fo if direction == 'send' else fi) for t, fi, fo, sw in r]
        print(f'{label:15} ' + '  '.join(f'{size / t / 1024:6.1f}' for t, *_ in r) + ' KB/s')
        print(f'{"  frames in/out":15} ' + '  '.join(f'{fi}/{fo}' for t, fi, fo, sw in r) +
              '   data a frame: ' + '  '.join(f'{size / n:.0f}' for n in data))
        if r[0][3] is not None:
            print(f'{"  switches":15} ' + '  '.join(f'{sw}' for *_, sw in r) +
                  '   a KB: ' + '  '.join(f'{sw / (size / 1024):.2f}' for *_, sw in r))
finally:
    sim.kill()
    subprocess.run(['rm', '-rf', tmp])
