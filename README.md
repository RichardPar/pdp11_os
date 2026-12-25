<p align="center">
  <img src="docs/images/logo.svg" width="640" alt="pdp11_os">
</p>

# pdp11_os

A Unix-style multi-user operating system for the PDP-11, written from scratch.
It began as a system for a PDP-11/70 on an FPGA (PDP2011). The same kernel now
also runs on the other CPU models in simh: the 11/44, 11/53, 11/73, 11/83,
11/84, 11/93 and 11/94, Unibus or Q-bus. At boot it finds out which machine it
is on and what is fitted. It needs split I/D and 22-bit addressing, so not the
11/45 or anything smaller.

- **Disks:** it boots from an RP04/05/06 (RH70 or RH11), an RL01/RL02, or an
  MSCP disk (a UDA50, UD33, KDA50 or RQDX3); RK05 and TU58 are there too.
- **Terminals:** the console, 8 DZ11 lines (or two DZV11s on Q-bus) and up to 3
  extra KL11s.
- **Network:** TCP/IP with telnet logins and a small web server, and DECnet
  Phase IV, on a DEUNA/DELUA (Unibus) or DEQNA/DELQA (Q-bus) Ethernet card.
  HTTPS and TLS 1.2 for clients are a package ([below](#https-and-tls)).
- **Cluster:** `clusterd` finds the other machines on the network by broadcast, and `cluster`
  lists them; `crun` runs a program on one, and `cpar` spreads many jobs over all of them
  (the least loaded first, run again elsewhere if a machine is lost). A shared key in
  `/etc/cluster` signs it all. See [the cluster](docs/commands.md#the-cluster).
- **Archives:** `tar`, `gzip`, `zip` and `lha` files, made and read, to and from other systems
- **Other filesystems:** a disk can be divided (`make part`, `part`), with the
  system's own filesystem in partition 1. An ext2, ext3 or ext4 one elsewhere is
  mounted, served by a process of its own rather than the kernel: ext2, ext3
  and ext4 read and written, names whole to 255 characters, ext3's and
  ext4's journal written and replayed after a crash.
- **X programs:** a desktop among them, drawing on another machine's screen
  over DECnet.
- **Pets:** `pet`, talking pets everyone shares, which hatch, grow, learn
  words and wander onto the terminals of those who welcome them, carrying
  notes.
- **Packages:** `pkg`, in the way of apt-get: `pkg install name` fetches a package
  (and what it needs) from a repository on a web server, a DECnet node or a
  mounted directory, or installs a `.pkg` file; an ndbm data base keeps what is
  installed and which package owns each file. `tools/mkpkg.py` makes them.
  `pkg install pascal` is Berkeley Pascal (`pi`, `px`, `pix`; `make pascal-pkg`).
  `pkg install bearssl` is TLS 1.2 for clients: `tget https://...` and `tls.h`
  ([HTTPS and TLS](#https-and-tls); `make bearssl-pkg`).
- **Programming:** 2.11BSD's C compiler on the system itself, with `yacc` and `make`,
  and 2.11BSD's `ndbm` and `dbm` hashed key data bases (`cc prog.c -ldbm`);
  programs of more than 64 KB of code in overlays (`cc -Z`); BASIC.

**Real hardware is not available to the author.** Only the 11/70 setup has run
on anything but simh, on the PDP2011 FPGA. Every other model, bus and
controller here was tried in simh alone, and may behave differently on real
machines; reports from real ones are welcome.

**It's just for fun.**

This project is an AI-assisted creation.

The [table of tested combinations](#tested-combinations) says what ran where.
On Q-bus the disks are RLV12 (or an RH70-compatible controller for RP) and
MSCP, the serial lines DZV11, and an RK05 is used only with 256 KB or less.

## Using the cluster

On every machine: a cluster name and the same key in `/etc/cluster` (or the Cluster page of
`config`), a name of its own in `/etc/hostname`, and `clusterd` after `netd` in `/etc/rc`.

    # /etc/cluster (mode 0600)           # /etc/hostname
    name lab                             lab1
    key  a-long-secret

`cluster` then lists who is there. Ordinary programs need no changes: `crun` and `cpar` start
them on another machine as you, with your input and output, and give back their exit status.

    cluster                                  # who is up, how much memory and room each has
    crun -n lab2 ps                          # a command on a named machine
    crun -r sort < names > sorted            # on the machine with most room, not this one
    crun -r gzip -c < big.txt > big.txt.gz   # compress elsewhere: the data goes through stdin/stdout
    crun -r sh -c 'echo $USER; cat /etc/hostname'

Many jobs at once: each line of the input is one job, put where `{}` is (or at the end), and
they are spread over the machines, each run on the least busy. The output of each comes out
whole, in the order of the lines.

    ls /mnt/files/*.txt | cpar -j 6 gzip {}   # six at a time over the whole cluster
    cpar -r -j 2 sh /lib/job.sh {}           # a script of yours, at that path on each machine: only on the others

Two things to know. The program runs on the other machine, in your home directory there, with
`PATH=/bin`, and sees that machine's files: use full paths, and for files give each machine the
same directory, such as an NFS export mounted on the same name on each (`nfsmount`, or a
line in `/etc/mounts`). Or pass the data through standard input and output, as `sort` and
`gzip` do above. And it only helps for work that takes a good while: a job of a few seconds
is dominated by starting it somewhere else, so give `cpar` jobs that each run for ten seconds or
more.

From C, `rexec()` in `<cluster.h>` starts a program on another machine and gives back a
process to wait for; see the cluster pages of [docs/commands.md](docs/commands.md#the-cluster).

## Tested combinations

All of this was run in simh, with the same kernel build throughout. Only the
11/70 setup has also run on PDP2011. None of it has been tried on DEC hardware.
"yes" means it was tested; a blank means it was not.

| Model | Bus    | RP06 boot | RL02 boot | RL01 boot | MSCP boot | RK05 | DZ  | KL11 | Ethernet | TU58 |
|-------|--------|-----------|-----------|-----------|-----------|------|-----|------|----------|------|
| 11/70 | Unibus | yes       | yes       | yes       | yes       | yes  | yes | yes  | DELUA    |      |
| 11/44 | Unibus | yes       | yes       |           |           |      |     |      |          |      |
| 11/84 | Unibus | yes       | yes       |           |           |      | yes |      |          |      |
| 11/94 | Unibus | yes       | yes       |           |           |      |     |      |          |      |
| 11/53 | Q-bus  | yes       | yes       |           |           |      |     |      |          |      |
| 11/73 | Q-bus  | yes       | yes       |           | yes       |      | yes |      | DELQA    |      |
| 11/83 | Q-bus  | yes       | yes       |           |           |      |     |      |          |      |
| 11/93 | Q-bus  | yes       | yes       |           |           |      |     |      |          |      |

- "MSCP boot" is an RA81 behind a UDA50 in simh (an RQDX3 on the 11/73).
  The 11/70 and 11/73 also mounted RA81 and RA92 packs. A real UDA50, UD33 or Sabre 850 has never been tried.
- "RP06 boot" and "RL02 boot" only mean it reached the login prompt. The 11/70
  and 11/73 also ran the whole test suite, and the 11/84 the main test and the
  extra RP drives.
- A real 11/44 has an RH11 disk controller. simh gives it the 11/70's kind, so
  the RH11 code was tested on the 11/84.
- Ethernet: a DEUNA/DELUA (`xu.mod`) on Unibus, a DEQNA/DELQA (`xq.mod`) on
  Q-bus. The column names the card that was tested. Both ran TCP/IP, telnet,
  the web server and DECnet in the tests. The 11/73's card was also set to a
  DEQNA and pinged.
- On Q-bus, RP06 needs a controller like the 11/70's RH70, DZ is two DZV11s,
  and an RK05 works only with 256 KB or less.
- It will not run on machines without split I/D, or on the 18-bit 11/45.

Every command and its options are in the **[command reference](docs/commands.md)**.

![Booting pdp11_os in simh](docs/images/boot.png)

<p align="center">
  <img src="docs/images/xfract.png" width="640" alt="The Mandelbrot set, drawn by xfract on the PDP-11"><br>
  <em>The Mandelbrot set, computed on the PDP-11 by <code>xfract</code>, with or without an FPU</em>
</p>

    tools/build-toolchain.sh   # once; downloads, patches and builds pdp11-aout gcc
                               # (again if tools/patches or tools/libgcc change)
    make                       # build/disk.img
    make run                   # boot run/disk.img in simh; console on this terminal
    telnet localhost 2311      # in other terminals: serial lines tty0-tty7
    make check                 # full test: boots scratch copies of the image, as an
                               # 11/70 and, for part of it, an 11/73 and 11/84
    make upgrade               # new kernel and programs into run/disk.img, keeping
                               # accounts and files; the old image is kept too
    make fresh                 # replace run/disk.img with the new build (ERASES it)
    make bridge                # with the Ethernet card on a TAP in a bridge (see below)

## Download

The [latest release](https://github.com/RichardPar/pdp11_os/releases/latest)
is the whole system on one RL01 pack (5 MB), ready to boot in simh with no
toolchain to build. Unpack the image, then:

    gunzip pdp11os-rl01.img.gz
    pdp11 pdp11os-rl01.ini

Log in as `root`, password `root`, and change it with `passwd`.

## The X desktop

![The desktop](docs/images/xdesk.png)

The programs run on the PDP-11 and their windows open on a Linux screen. The X
protocol goes over DECnet, and [PathNoWorks](https://github.com/RichardPar/PathNoWorks)'s
`pnw-x11` hands it to the local X server. There is no X server, and no window
manager, on the PDP-11: your own desktop moves the windows.

    pnw-x11 serve --allow PDPOS                           # on the Linux machine
    modload /lib/xu.mod && dnetd && xdesk -d PNW::0 &     # on the PDP-11, as root

Here `PNW` is the Linux machine's DECnet node, known to the router or
named in `/etc/dnnodes`, with its `decnetd` on the same network as the PDP-11 (`make bridge` or `make lan`;
simh's NAT carries only IP). Anyone `--allow` lets in can read that screen and
keyboard.

| | |
|---|---|
| ![xfilemanager](docs/images/xfilemanager.png) | ![xedit](docs/images/xedit.png) |
| `xfilemanager`: browse, open, rename, delete | `xedit`, a text editor |
| ![xviewer](docs/images/xviewer.png) | ![xterm](docs/images/xterm.png) |
| `xviewer`: text with search, or hex | `xterm`, a shell in a window (root) |
| ![xclock](docs/images/xclock.png) | ![xfract](docs/images/xfract.png) |
| `xclock` | `xfract`: fractals, with or without an FPU |

The [command reference](docs/commands.md#x-programs) has each one's options.
They share a small X library of their own, `lib/xlib`; there is no Xlib.

`make check` does not yet cover the X programs.

## Screenshots

| | |
|---|---|
| ![sysinfo, df, ps and mem](docs/images/system.png) | ![The shell](docs/images/shell.png) |
| The machine and the system: `sysinfo`, `df`, `ps -l`, `mem` | The shell: Tab completion, pipelines, loops |
| ![The editor](docs/images/edit.png) | ![TCP/IP](docs/images/network.png) |
| `edit`, the full-screen editor | TCP/IP: `ifconfig`, `ping`, and a telnet login |

| | |
|---|---|
| ![Making, mounting and checking a disk](docs/images/disks.png) | ![A shell script and text tools](docs/images/text.png) |
| Disks: `mkfs`, `mount`, `df`, `fsck` | A shell script, and the text tools in pipelines |
| ![httpd's welcome page](docs/images/web-welcome.png) | ![httpd's status page](docs/images/web-status.png) |
| `httpd`'s welcome page, served by the PDP-11 | `/status`, made for each request |

| ![config: TCP/IP](docs/images/config-tcpip.png) | ![config: DECnet](docs/images/config-decnet.png) |
|---|---|
| `config`: the Ethernet driver, dhcp or a static address, and the network programs | `config`: DECnet's address and name, and `dnetd` |
| ![config: serial lines](docs/images/config-serial.png) | |
| `config`: a login, nothing or the TU58 on each serial line | |

| ![The BBS's welcome](docs/images/bbs-welcome.png) | ![bbsadm](docs/images/bbs-nodes.png) |
|---|---|
| The BBS, over telnet ([more](apps/bbs/README.md)) | `bbsadm`, the sysop's side of it |

![DECnet](docs/images/decnet.png)

DECnet: `ncp`, a loop test, and files listed, read and copied on a cppdecnet
node.

![Another node's files, mounted](docs/images/mount.png)

`mount 'NODE::' /mnt`: ordinary commands on another node's files.

![A sethost session](docs/images/sethost.png)

`sethost`: a CTERM session, here with the test program
`tests/ctermhost.py` on the cppdecnet node.

The terminal pictures show the real console, drawn by `tools/screenshots.py`,
which boots `build/disk.img` in simh and runs each session; the web pictures are
what `httpd` served, rendered by headless Chromium, and the X pictures are the
windows themselves. Run it again after a change.

## simh configurations

| Command | Config | Machine |
|---------|--------|---------|
| `make run` | `sim/boot.ini` | RP06 root, DZ11 on `telnet localhost 2311` |
| `make net` | `sim/net.ini` | as `run`, plus a DELUA on simh's NAT; `telnet localhost 2323` logs in |
| `make rl02` | `sim/rl02.ini` | as `run`, plus RL02 packs `run/rl0.img`, `run/rl1.img` |
| `make full` | `sim/full.ini` | everything: a second RP06 (`run/rp1.img`), two RL02s, two RK05s (`run/rk0.img`, `run/rk1.img`), the DZ11 and the DELUA |
| `make bridge` | `sim/bridge.ini` | as `full`, but the DELUA is on `tap2` in a bridge with a wired port (see below) |
| `make lan` | `sim/lan.ini` | as `full`, but the DELUA is on `tap0`: the PDP-11 on your LAN (see below) |
| `make run-rl` | `sim/rlboot.ini` | root on an RL02, no RP06 |
| `make run-rl01` | `sim/rl01boot.ini` | root on an RL01 (5 MB), no RP06 |
| `make run-ra` | `sim/raboot.ini` | root on an MSCP disk (an RA81 behind a UDA50), no RP06 |
| `make run INI=sim/pdp2011.ini` | `sim/pdp2011.ini` | KL11s instead of the DZ11, as on PDP2011 |

`make full` and `make rl02` create blank packs the first time. `net` and
`full` need a simh built with Ethernet support (see below). With `make full`,
port 2325 on this machine also reaches port 5000 on the PDP-11.

### Trying it out with `make full`

Log in on the console as `root`, then:

    sysinfo                         # CPU, FP11, memory, disks found, network
    mkfs /dev/rp1                   # once: a filesystem on the second RP06
    mount /dev/rp1 /mnt; df         # also /dev/rl0, /dev/rk0, /dev/ra0 ...
    umount /mnt                     # before quitting simh
    modload /lib/xu.mod && netd && telnetd
    ifconfig                        # 10.0.2.15 on simh's NAT
    ping 10.0.2.2                   # the NAT's gateway
    host example.com                # by way of the NAT's DNS server
    ntpdate pool.ntp.org            # sets the clock, if the host is online
    ncp show executor               # DECnet, once dnetd runs (see DECnet below)
    nc -l 5000                      # then on the host: echo hi | nc localhost 2325

and from another terminal on the host, `telnet localhost 2323` for a login
over TCP/IP (as many at once as you like), or `telnet localhost 2311` for a
DZ11 line. To start the network at every boot, add the `modload` line to
`/etc/rc`.

Initial accounts are in `etc/initial-passwords`: `root`/`root`, `guest`/`guest`.
Change them with `passwd`. As root, `halt` shuts down cleanly; then type `quit`
(or press Ctrl-E first) at the simh prompt. The simulator path is `SIMH` in
`config.mk`; override it in `config.local.mk`.

## Setting up the machine with `config`

`config` (root) is a full-screen editor for the three things most machines need set:
TCP/IP (the Ethernet driver, dhcp or a static address, and whether `netd`, `telnetd`,
`httpd` and `ftpd` start), DECnet (`dnetd`, this node's address and name) and the serial lines (a
login, nothing, or the TU58 on each). Tab changes page, Enter changes a setting (a list of
choices, or a field to type in), space steps to the next choice, F2 saves, Alt-X quits and
F10 opens the menu. It is written with the `tui` library. It edits `/etc/net`, `/etc/decnet`, `/etc/ttys` and a marked block of
`/etc/rc` in place, so comments and lines you wrote yourself are kept, and you can still
edit the files by hand. Changes take effect at the next boot. See the
[command reference](docs/commands.md#config).

## Serial lines

The kernel finds its serial hardware at boot, and works out the floating
vectors by making each device interrupt. `init` skips lines that are not fitted.

| Lines | Hardware | Address |
|---|---|---|
| `console` | KL11 | 17777560 |
| `tty0`-`tty7` | DZ11 | 17760100 |
| `ttyS1`-`ttyS3` | KL11 units 1-3 | 17776500, 17776510, 17776520 |

`make run INI=sim/pdp2011.ini` models PDP2011 (the FPGA PDP-11): no DZ11, and
the KL11s on `telnet localhost 2312`; press Return for a prompt. On PDP2011
itself set `have_kl11 => 4`. It runs on PDP2011 with its root on an RL02, with
logins on `ttyS1`-`ttyS3`, a TU58 on `ttyS1` at 19200 baud, and the network.
KL11s have no modem control, so a dropped connection does **not** log you out:
type `exit` first.

## Disk packs: RP04/RP05/RP06, RL01/RL02, RK05, MSCP

Besides the root disk, these can be formatted and mounted:

| Disks | Controller | Devices |
|-------|------------|---------|
| RP06 (170 MB), RP04/RP05 (85 MB) | RH70 or RH11 units 0-7, Massbus | `/dev/rp0`-`/dev/rp7` |
| RL01 (5 MB), RL02 (10 MB) | RL11 at 17774400, vector 160 | `/dev/rl0`-`/dev/rl3` |
| RK05 (2.4 MB) | RK11 at 17777400, vector 220 | `/dev/rk0`-`/dev/rk7` |
| MSCP disks: RA81, RA92, RD54 and the like, and so a UDA50, UD33 or KDA50 with its drives | one controller at 17772150, vector 154, units 0-7 | `/dev/ra0`-`/dev/ra7` |

In simh, add a drive with, for example, `set rp1 rp06` and `attach -n -f rp1
SIMH rp1.dsk` before `boot`. `-f SIMH` still makes a plain image, but without
it simh takes the file as RAW, which it opens to write every 512-byte block
through to the host's disk: writes then take about 5 s a MB, not 0.2.
`set noasynch` (as in `sim/*.ini`) stops simh's I/O thread making disk times
erratic while the CPU idles. `make rl02` boots with blank packs `run/rl0.img` and
`run/rl1.img` in RL drives 0 and 1. As root:

    mkfs /dev/rp1                 # first time only; -f to erase an old filesystem
    mkfs /dev/rl0
    mount /dev/rl0 /mnt           # give the directory's full path
    mount                         # what is mounted
    umount /mnt                   # ALWAYS before removing the pack

On an RL drive, a pack changed while mounted is refused, never overwritten;
unmount and mount again. The RK and RP drivers do not notice a change, so
always unmount first. There is no bad-sector handling. A pack that was not unmounted cleanly is
refused until `fsck -p /dev/rl0` (or `fsck -y`) has checked and repaired it.
This protection has been tested in simh only. PDP2011 always reports its drives
as ready and never reports a changed pack, so there it does not work.

### Booting from an RL02

`make run-rl` boots the whole system from an RL02 pack, `run/rlroot.img`, with no
RP06 in the machine. `make fresh-rl` (ERASES it) and `make upgrade-rl` work like
their RP06 counterparts. The pack can be in any drive: the disk booted from
becomes the root. With the root on an RL pack, all eight RP drives can be
mounted; booted from RP unit 0, `/dev/rp0` is the root and reports busy.
`build/rlroot.img` is a plain 10 MB pack image.

The system also fits an RL01: `make run-rl01`, `make fresh-rl01` (ERASES it) and
`make upgrade-rl01` use `run/rl01root.img`, built from `build/rl01root.img`, a
5 MB pack image with about 3.3 MB free.

### Booting from an MSCP disk

`make run-ra` boots the whole system from an MSCP disk, `run/raroot.img`: the
size of an RA81 (456 MB, a sparse file), with a UDA50 as simh's `rq`. `make
fresh-ra` (ERASES it) and `make upgrade-ra` work like their RP06 counterparts.
The boot block starts the controller, brings the unit online and reads the
loader, as DEC's boot ROMs do; the console ROM must give it the unit in r0.
The kernel and the loader find the unit's size from the controller, so any size
of drive works: an RA92 (1.5 GB) was formatted, written to and checked in simh. One
drive is one filesystem unless it is divided (see [below](#dividing-a-disk-ext2-ext3-ext4)),
and a file is at most 1 GB.
The image is sized for an RA81, but the first time it boots on a bigger drive,
`init` runs `resizefs`, which grows the filesystem to the whole drive (see the
[command reference](docs/commands.md#resizefs)); only a filesystem made on an
MSCP disk can grow. A drive that is write protected, empty or missing is refused with a message
("write protected", "drive not ready"). Up to 8 disks can be mounted at once,
whatever their kind. The driver keeps up to 4 commands in flight, within the credits
the controller grants, and the interrupt handler starts the next ones itself. A
`read` or `write` of whole blocks on `/dev/ra0`-`/dev/ra7` (from a block boundary,
an even address, up to 30 KB) is one command for the whole request, direct to or
from the program's memory; in simh a 2 MB read took a tenth of the time of
512-byte reads. Filesystem I/O still goes a block at a time through the cache.
This is meant for the Emulex UD33 with CDC Sabre 850 drives of a PDP-11/70,
but it has run only against simh's model of a UDA50 (and, on the 11/73, of an
RQDX3, the Q-bus controller), never on the real thing.

### Dividing a disk: ext2, ext3, ext4

A disk can hold this system's filesystem in partition 1 and an ext2, ext3 or
ext4 filesystem (Linux's) in partition 2. The table is the PC's (MBR), so Linux
sees the partitions of the image too (`losetup -P`, `fdisk -l`). The root disk
is divided on the host, with the simulator stopped:

    make part MB=20                        # partition 1 20 MB; 2 the rest, empty
    make part MB=20 EXTFS=ext4 EXT=dir     # and partition 2 an ext4 copy of dir
    python3 tools/part.py run/raroot.img 20 --ext4 dir   # any image, MSCP too

The system's filesystem must already fit in partition 1. Then, on the PDP-11:

    mkdir /mnt/ext4
    mount /dev/rootp2 /mnt/ext4            # or a line in /etc/mounts:
                                           # /dev/rootp2 /mnt/ext4

A partition is named as its disk with `p1`-`p4` after it (`/dev/rootp2`,
`/dev/rl1p2`, `/dev/ra1p2`); `part` lists or divides a pack that is not the
root. An ext filesystem, on a partition or a whole pack, is served by
`/lib/extmount`, a process of its own, not by the kernel: read and written,
names whole to 255 characters, ext3's and ext4's journal written as Linux's
`data=ordered` and replayed after a crash. Writing a MB takes about half a
second in simh, twice the time of the system's own filesystem. `make upgrade`
keeps the table and partition 2. `resizefs` grows the system's filesystem only
to the end of partition 1. Details are in the
[command reference](docs/commands.md#mount).

## TU58 cartridges

`/dev/tu0` and `/dev/tu1` are the two drives of a TU58 (DECtape II): 512 blocks of 512
bytes each, on a serial line, by default `ttyS3`. `tu58d` talks to the drive in RSP, the
TU58's serial protocol, and the kernel gets its blocks from it through `/dev/tuctl`. `mkfs`,
`mount`, `umount`, `fsck` and `df` work on them as on any disk. Take `ttyS3` out of
`/etc/ttys` (or `init` starts a `getty` on it) and put `tu58d &` in `/etc/rc` (or let [`config`](#setting-up-the-machine-with-config) do both); nothing starts it
for you and nothing restarts it if it dies:

    # tu58d -b 38400
    # mkfs /dev/tu0; mkdir /mnt; mount /dev/tu0 /mnt

All 512 blocks are readable as they are on the tape, so a cartridge from another system
(RT-11, XXDP...) can be copied whole with `cp /dev/tu0 image`; a file system made here
begins at block 0. **`-b` does not set the line speed.** That is set by the drive's switch and the
interface's jumpers or switches (or simh); the KL11 has no speed register and the kernel does
not program a DZ11's. `-b` (default 38400) only sets how long `tu58d` waits for
the drive. A real drive needs a KL11/DL11 line (a DZ11 stops at 19200 baud). simh's KL11 receives
only about 60 characters a second, so under simh a DZ11 line is the practical one for testing:
`tu58d -l /dev/tty7`. `tu58d -f image0 image1` serves image files instead. `tests/tu58.py` tests both,
the second against [tu58fs](https://github.com/RichardPar/tu58fs) (`TU58FS=path`, and
`socat`) joined to a DZ11 line of simh (`attach dz HOST:PORT;notelnet`). It has also been
run on PDP2011, on a KL11 line at 19200 baud against tu58fs.

## Network driver module

Network drivers are loadable modules, not part of the kernel. There are two:
`xu.mod` for the Unibus DEUNA/DELUA (17774510, vector 120) and `xq.mod` for the
Q-bus DEQNA/DELQA (17774440, vector 120). The examples here use `xu.mod`; on a
Q-bus machine load `xq.mod` instead. As root, or in `/etc/rc`:

    modload /lib/xu.mod           # lsmod shows it, modunload removes it
    ether                         # station address and counters
    ether listen                  # show frames as they arrive
    ether send 02:00:00:00:00:01 hello

`/dev/eth0` carries raw Ethernet frames: one per `read` or `write`. Up to four
programs may have it open; each gets its own copy of every frame received. One module can be loaded at a time.

`make net` (or `make full`) starts simh with the card. simh must have been built
with Ethernet support (its makefile does that if `libpcap-dev` is installed);
`show version` says `no Ethernet` if not.

To write another driver, add `sys/mod/NAME.c` defining `const struct module
module` (see `sys/kern/kernel.h`, and `xu.c` or `xq.c`; `ether.h` has what
Ethernet drivers share); it is installed as
`/lib/NAME.mod`. Vector 120 is the only one passed to modules so far. A module may call any
global kernel function. It is linked for one kernel and refused by any other;
`make upgrade` installs both together. Limits: 8 KB text, 3 KB data.

## TCP/IP and telnet logins

`/etc/net` holds this machine's address, netmask and gateway, one to a line,
and optionally a DNS server; the defaults suit simh's NAT network, whose DNS
server is 10.0.2.3. `make upgrade` keeps your copy: if it has no fourth line,
add `10.0.2.3` for `host` and name lookups to work. Then, as root or in `/etc/rc`:

    modload /lib/xu.mod && netd && telnetd
    ping 10.0.2.2

The tools, all written to the standard calls:

    ifconfig [eth0 [address] [netmask m] [gw g] [dns d] [up|down|dhcp]]
    ping [-c count] host          # ICMP echo through a raw socket
    ntpdate [-q] server[:port]    # set the clock by NTP
    nc [-u] host port             # connect; nc -l [-u] port waits for one
    host name...                  # DNS lookup by way of netd

Put `dhcp` as the address in `/etc/net` to take the address, gateway and DNS
server from a DHCP server.

`netd` is the TCP/IP stack (lwIP 2.2.1, in `lib/lwip`). Programs reach it
through the usual calls: `socket`, `bind`, `listen`, `accept`, `connect`,
`send`/`recv`, `sendto`/`recvfrom`, `poll`, `select`, `getaddrinfo`,
`gethostbyname` and the rest, with the standard headers, so ordinary POSIX
network code compiles unchanged within the limits below.

`telnetd` takes connections on port 23. Each gets a free pseudo-terminal
(`ttyp0` and up, from `/dev/ptmx`) and a login on it. There are as many as
memory and the process table allow: a pty's queues are allocated when it is
first used. Logging out closes the connection, and losing the connection
hangs up the session. `sim/net.ini` and `sim/full.ini` forward port 2323
on the host to it: `telnet localhost 2323`.

`httpd` is a small web server: the files under `/www` (set in `/etc/httpd`)
and `/status`, a page made for each request with the system's state, from
memory and disks to who is logged in and what is running. The welcome page
links to it. `tests/login.py --net --nat --web` fetches both through simh's
NAT, along with the errors, a directory listing and a second server on
another root.

`ftpd` lets users of the PDP-11 copy files to and from it, and `ftp` fetches from
and sends to other machines. `sim/net.ini` forwards only telnet; for FTP from the
host add `tcp=2121:10.0.2.15:21,tcp=2100:10.0.2.15:2100,tcp=2101:10.0.2.15:2101`
to its `attach xu` line and start `ftpd -P 2100-2101`; then `ftp -p localhost 2121`.

### On your LAN, from a wired host

If the host's wired Ethernet port is in a bridge (say `br0`), the PDP-11 can
join it as a machine of its own, with its own MAC address (08:00:2b:11:70:02)
and an address from your router by DHCP. Make `tap2`, owned by you, once:

    sudo cp sim/tap2.netdev /etc/systemd/network/32-tap2.netdev   # set User, Group
    sudo cp sim/tap2.network /etc/systemd/network/42-tap2.network
    sudo networkctl reload

Then `make bridge`, and on the PDP-11, as root:

    modload /lib/xu.mod && netd && telnetd
    ifconfig eth0 dhcp

To do that at every boot, put `dhcp` in `/etc/net` and take the `#` off the
`modload` line in `/etc/rc`. Any machine on the LAN can then `telnet` to the
address `ifconfig` shows; reserve it for the MAC address in your router to keep
it. Several simulators can share the bridge, each on its own TAP with its own
MAC address. This is tested on an aarch64 Armbian board with systemd-networkd.

### On your LAN, from a Wi-Fi host

simh's NAT hides the PDP-11 behind this machine, and does not forward ping to
other hosts unless `net.ipv4.ping_group_range` allows it. To give the PDP-11
an address of its own on your LAN instead:

    sudo tools/lan-tap.sh up 192.168.10.211   # a free address, outside DHCP's range
    make lan

The script prints the `ifconfig` line to type on the PDP-11, and how to keep
it in `/etc/net`. Then any machine on the LAN can `ping` or `telnet` the
PDP-11, and it can reach them. `sudo tools/lan-tap.sh down` undoes it all.

It works over Wi-Fi, where bridging cannot (an access point drops frames from
any MAC address but its client's own). This machine routes instead: it answers
ARP for the PDP-11's address on the LAN (proxy ARP) and forwards its packets to
`tap0`. It turns on IP forwarding and, if `ufw` is active, allows routing
through `tap0`. The address must be set by hand on the PDP-11, because the
router's DHCP cannot reach it. A firewall on this machine still applies to the
PDP-11's connections to this machine itself.

Network programs' limits: IPv4 only; `int` is 16 bits; a program has 64 KB of code and 56 KB
of data; no threads, `MSG_PEEK` or close-on-exec; `printf` has no floating
point. Telnet sends passwords in clear.

## HTTPS and TLS

TLS 1.2, as a client, is a package, not part of the disk images: `pkg install bearssl`. It is
[BearSSL](https://bearssl.org) (MIT licence), built for the PDP-11 from its own sources.

    # tget https://example.org/
    # tget -c /tmp/my-ca.pem -s intranet.example https://10.0.0.5:8443/status

- `tget` fetches an `https://` page to standard output. It checks that the server's certificate
  leads to a CA in `/etc/ssl/ca.pem` (a few common roots come with the package; add your own, but
  keep the file short: all of it is held in memory), that it is for the name asked for and not
  expired, so the clock must be right (`ntpdate`). `-k` believes any certificate, which is no
  protection at all; `-s name` is the name to check when the address is used to connect.
- A program of your own opens a socket as usual and hands it to `tls_open(fd, "name", 0)`
  (`#include <tls.h>`, `cc prog.c -ltls`; the old C of the native `cc` will do), then
  `tls_read` and `tls_write`. The TLS itself is done by `/bin/tlsd`, a process of its own, which
  is why the program stays small.
- What it speaks: TLS 1.2, ECDHE key exchange with ChaCha20-Poly1305 or AES-128-GCM, certificates
  signed with RSA or ECDSA (P-256, P-384, P-521) and SHA-256 or SHA-384. No TLS 1.3, client
  certificates or session resumption, so some servers will not talk to it. A handshake and a
  small page take about 12 seconds in simh; a real 11/70 has not been timed.
- In kek on the Luckfox, which has a crypto accelerator (`cry`, `/dev/crypto`, root only), `tlsd` run
  by root uses it for the records and for the public key arithmetic of the handshake: a handshake and
  a 20 KB page take about two seconds. Without it, the same in kek takes about 24 seconds, from
  assembler inner loops, tables for P-256 and an ECDSA check done in one pass; before that it did not
  finish in minutes. A real PDP-11 has no accelerator and would take a minute and a half or more.
  `TLSNODEV=r` or `p` in the environment turns the accelerator off for records or for the arithmetic.
- `tlsd` holds 73 KB of code, so it is linked in two overlays; the details are in
  `lib/bearssl/README`, with what had to be done for 16-bit `int`: two routines of BearSSL that
  gcc gets wrong for the PDP-11 are replaced by others, and `tlskat` checks every piece against
  known answers.

The random numbers come from `/dev/urandom` (and `/dev/random`, the same): ChaCha20 keyed from a
pool that every clock tick, keystroke, disk transfer and received frame stirs. `/etc/rc` runs
`seed`, which feeds the pool what was saved at the last boot or halt and saves a new seed;
`seed -t` tests the generator. It has only timing to stir with, and a simulator's is coarse:
a new system should run a while before it makes keys that matter. `docs/commands.md` has the details.

## DECnet

`dnetd` makes the system a DECnet Phase IV endnode on the Ethernet, beside
TCP/IP on the same DELUA. Its address and name are in `/etc/decnet`
(`63.152 PDPOS`: set your own, since only routers in the same area are used).
Start it before
`netd`, since it gives the card the DECnet address AA-00-04-00-98-74 and `netd`
then uses it as well:

    modload /lib/xu.mod && dnetd && netd

or take the `#` off the `dnetd` line in `/etc/rc`. It finds the designated
router from its hellos and sends it everything, except to nodes it hears directly.

    ncp show executor             this node, its router, counters
    ncp show known nodes          the nodes on the network, and their names
    ncp show known links          logical links
    ncp show known circuits
    ncp define node 63.160 name NEWBIE     (root) a local name, in /etc/dnnodes
    ncp purge node NEWBIE
    loop cppnod count 10 length 300        through the other node's MIRROR
    dndir cppnod::                          files on another node, by its FAL
    dntype cppnod::notes.txt
    dncopy 'cppnod::*.txt' /tmp             or: dncopy report.txt 'VAXXY"me pw"::[ME]'
    dndel cppnod::old.txt                   and dnrename

`ncp show known nodes` needs no list of nodes. `dnetd` notes every node that
says hello on the Ethernet, and `ncp` asks the designated router, over network
management (object 19), which other nodes in the area it can reach; those not
on the Ethernet show as `reachable through the router`. Names come from
`/etc/dnnodes` if the node is there, then from the router, then from the node
itself. A node that has only just started may take a minute to appear, and one
that no one can name shows by number alone.

    Node      Name
    63.152    PDPOS    executor
    63.150    CPPNOD   designated router, heard 8s ago
    63.157    VAXXY    adjacent, heard 14s ago
    63.151    PNW      reachable through the router

Commands that take a node's name, as in `loop cppnod` or `dndir cppnod::`, look
in `/etc/dnnodes` first and then ask the designated router, so the file can stay
empty. A name that only the node itself knows is shown by `ncp` but cannot be
used this way until it is defined (`ncp define node`); an address such as
`63.150` always works.

To be another node, change `/etc/decnet` to your own address and name; the
card's address follows from it. `dnetd` has MIRROR (object 25) built in, so
other nodes can loop test this one.

### The address from a server: AUTO

Put `AUTO` where the address goes in `/etc/decnet` (`AUTO PDPOS`, or just
`AUTO`), and `dnetd` asks for one by MOP load before it starts: cppdecnet's MOP
AUTOCONFIG (built with `make MOPAUTO=yes`, `--mop` on its Ethernet circuit, and
turned on with an address range on its web MOP tab). A name in `/etc/decnet`
wins over one the server gives. The answer is kept in `/etc/dnauto`:

- At the next start `dnetd` asks to renew that address, and the server keeps
  the node where it was.
- While running it renews the lease, at least every five minutes. If the server
  gives another address, `dnetd` restarts with it, which drops open links.
- With no server to be heard it keeps the address in `/etc/dnauto` until that
  expires. With none, `dnetd` goes into the background and asks every half
  minute; DECnet starts when it is answered.

The expiry is compared with this machine's clock, so set it (`date`, or
`ntpdate`) if leases are short.

For simh, the DELUA must be on a network with DECnet on it: a bridge (`make
bridge`), a TAP, or simh's UDP transport to another simulator or a router such
as PyDECnet or cppdecnet. simh's NAT carries only IP.

Programs use sockets, as on Linux: `socket(AF_DECnet, SOCK_SEQPACKET,
DNPROTO_NSP)`, a `struct sockaddr_dn` naming an object by number or name, and
`SOL_DECNET` options for access control (`DSO_CONACCESS`), connect data,
deferred acceptance and disconnect reasons. `<netdnet/dn.h>` also has
`dnet_conn()`, which takes VMS-style `node"user password"`, and `dnet_addr()`
and `getnodebyname()`. `SOCK_SEQPACKET` keeps each message whole; `SOCK_STREAM`
does not.

`tests/login.py --net --decnet` runs against cppdecnet's `decnetd` as the
router (set `CPPDECNET` to the directory holding it, or it is skipped), loop
testing it and having its `dnping` loop test this node.

`dndir`, `dntype`, `dncopy`, `dndel` and `dnrename` speak DAP to the other
node's file access listener (object 17); the test runs them against
cppdecnet's `dnfal`, checking every byte both ways.

`mount 'NODE::dir' /mnt` mounts a directory on another node, so that every
program works on its files; `umount /mnt` ends it. It is tested against
cppdecnet's `dnfal` and has been tried read-only against VMS.

`sethost NODE` logs in to another node as `SET HOST` does, over CTERM
(object 42); Ctrl-] q leaves. It is tested against cppdecnet's `chost` gate,
and VMS's login prompt has been reached with it.

`ctermd` takes logins the other way: `SET HOST PDPOS` from VMS or
PathNoWorks gets a login here on a pseudo terminal. The test logs in with
PathNoWorks's `pnw-sethost` through cppdecnet; VMS has logged in too.

`fald` serves this node's files to the others over DAP (object 17): `DIR`,
`TYPE`, `COPY`, `DELETE` and `RENAME` from VMS with `PDPOS"user password"::`,
each connection running as that user. The test drives it with PathNoWorks's
NFT tools through cppdecnet, copying text and binary files both ways.

`nmld`, which `dnetd` starts, answers network management questions about this
node (object 19), so `TELL PDPOS SHOW EXECUTOR` works. More importantly, it
answers routers that ask their neighbours' names: cppdecnet with `node
@neighbours` learns `PDPOS` without being told. Phase IV has no other way to
spread a name. A node that does not ask still needs `63.152 PDPOS` in its own
database (VMS: `NCP DEFINE NODE 63.152 NAME PDPOS`). The test router has
only `@neighbours`, and must learn it.

Phase IV only, as an endnode: no routing, and no Phase V.

## A bulletin board

`apps/bbs` is a BBS for several callers at once, with message areas, mail, file areas
(XMODEM and YMODEM), chat, and the games as doors. `bbsadm -i`, as root, sets it up and asks
for the sysop's name and password; until then it is off. Callers come by

- **telnet**, to port 2323, with `telnetd -b -u bbs -l /bin/bbs 2323` (`config` can put that
  in `/etc/rc`);
- **DECnet**, with `SET HOST` to this node while `ctermd` runs, and **serial lines**: they
  log in as `bbs`, which then needs no password.

`bbsadm` is the sysop's full-screen program: who is on, callers, areas, uploads, doors, texts,
settings and the log. See the [command reference](docs/commands.md#the-bbs).

## Looking at the system

See the [command reference](docs/commands.md) for these and every other command.

    sysinfo                       # the CPU, FP11, memory, devices and uptime
    ps [-l] [-u user] [-t line]   # processes by pid; -l adds group and sizes
    mem                           # memory, disk cache and kernel tables
    who                           # who is logged in
    df                            # free space on the root and mounted disks
    more [file...]                # a screen at a time: Space, Return, q
    rm [-rf] file...              # -r never removes files on a disk mounted inside

## Typing at the shell

At a prompt the shell edits the line itself:

| Keys | |
|------|-|
| Backspace or Delete (^H, ^?) | rub out the character before the cursor |
| Del (`ESC [3~`) | delete the character under the cursor |
| Left, Right (^B, ^F) | move along the line |
| Home, End (^A, ^E) | start, end of the line |
| Up, Down (^P, ^N) | the last 16 lines typed |
| ^U, ^K | erase before, after the cursor |
| ^C | start again; ^D on an empty line logs out |
| Tab | complete a command (first word) or file name; lists the choices if there are several |
| ^L | show the line again |

On simh's own console, ^E stops the simulator: use End there. Programs the
shell runs get the usual terminal: Backspace, ^U, ^C and ^\ work, but not
the arrows.

## Shell variables

`NAME=value` sets a variable, `$NAME` or `${NAME}` uses it, `export NAME` (or
`export NAME=value`) passes it to programs, and `NAME=value command` sets it for
one command. `env` prints the environment, `set` all variables; `unset` removes
them. Unquoted values are split into words; write `"$x"` to keep one whole. Login sets `HOME`, `USER`, `SHELL`,
`PATH` and `TERM`, and the login shell then reads `~/.profile`; `. file` reads
any other. `su` starts with a clean environment, so a user's `PATH` never
reaches root.

## Text tools

`grep [-vinclq]` (patterns `. [a-z] [^a-z] * ^ $ \c`), `sort [-rnu] [-k field]`,
`uniq [-cdu]`, `head`/`tail [-n N]`, `cut -c|-f list [-d c]`, `tr [-ds]`, `wc` and
`find [path] [-name pattern] [-type f|d|c]`. `sort` uses `/tmp` for input beyond
24 KB, to about 240 KB; `tail` sees the last 30,000 bytes. Lines over 999
characters are split, except by `head`, `tail` and `tr`.

## Checking disks

    fsck /dev/rl0        # report only; /dev/root is the system's own disk
    fsck -y /dev/rl0     # repair (the pack must not be mounted)
    fsck -p /dev/rl0     # repair only if it was not unmounted cleanly

The superblock records whether a disk was shut down cleanly. If the root disk
was not, `init` repairs it at boot, before anything else runs; that is the only
time it can be repaired. Files and directories that lost their names go to
`/lost+found` as `#inode`. A block claimed by two files stays with the first. A
damaged superblock or root directory cannot be repaired. Checking a disk in use
can report deleted files that are still open.

`halt` kills every other process and then marks the disks clean.
`tools/fsck.py run/disk.img` is an independent check on the host, read only.

## Shell scripts

    if cmd; then ...; elif cmd; then ...; else ...; fi
    while cmd; do ...; done            # or until
    for x in a b *.c; do ...; done     # without `in`: the script's arguments
    while read a b; do ...; done < file
    case $x in a|b) ...;; *.c) ...;; *) ...;; esac
    i=$(expr $i + 1)                   # or `expr $i + 1`

Also `break [n]`, `continue [n]`, `shift`, `exit n`, `true`, `false`, `:`, and
`test` or `[ ]` (`-e -f -d -s -r -w -x -n -z = != -eq -ne -lt -le -gt -ge ! -a -o`).
Arguments are `$0`-`$9`, `$#`, `$*` and `"$@"`. Loops, `if` and `case` can be
redirected, piped or run with `&`; they then run in a child, so variables set
there are lost. `expr` does 32-bit arithmetic (quote `*`, `<`, `>`, `|`, `(`).
Not supported: functions, `( )` subshells, `$(( ))`, `[a-z]` patterns, `2>` and
here-documents. One construct may be up to about 5000 characters, one word 590,
and one command's words 4000 together.

`/etc/rc` runs at boot as root, before any login; ^C on the console stops it.

## Users and editing

    user list                     # accounts; root also sees their state
    user add alice Alice Example  # root: creates the account, home and password
    user lock alice               # root: refuse logins; `user unlock` undoes it
    user del [-r] alice           # root: -r removes /home/alice too
    passwd [name]                 # change a password
    edit file                     # full-screen editor, 24x80 VT100, up to 40000 bytes

`/etc/issue` is printed above each login prompt (`\l` becomes the line name) and
`/etc/motd` after login.

Editor keys: arrows, Home/End, ^Y/^V or PgUp/PgDn, ^O save, ^X exit, ^W find,
^K cut line (repeat to collect several), ^U paste, ^L redraw. There is no undo.

## Upgrading

`make upgrade` (with the simulator stopped) keeps `/etc/passwd`, `/etc/shadow`,
`/etc/motd`, `/etc/issue`, `/etc/rc` and every file the build does not supply. Files the
build does supply, such as `/bin/*`, are replaced, so your own changes to them are lost.
`/etc/ttys` keeps your edits and gains new lines; comment a line out with `#`
rather than deleting it (its old `ttyp` lines are dropped: telnetd starts those
logins now). An `/etc/net` never edited is replaced by the new one. Or start
again with `make fresh`, which ERASES `run/disk.img` and its accounts. The previous image is kept as `run/disk-DATE-TIME.img`:
copy it back over `run/disk.img` to undo, and delete it when you no longer need it.

It refuses while a simulator has the image open. A simh with file capabilities
(given so it can use a TAP) hides its open files even from its owner, so then it
reads the `.ini` named on that simh's command line. If it cannot find the
`.ini`, it refuses to be safe: `make upgrade FORCE=--force` goes ahead when you
know that simulator is using another image.

A divided disk keeps its partition table and every partition after the first.
Another machine's image is upgraded the same way, with the simulator on that
machine stopped and the image copied here and back:
`python3 tools/upgrade.py IMAGE build/disk.img` for an RP06 image (the build's
`rlroot.img` or `raroot.img` for the others).

## Layout

| Path | Contents |
|---|---|
| `boot/` | RP06, RL and MSCP boot blocks, second-stage loader |
| `sys/machine/low.s` | vectors, MMU start-up, traps, context switch |
| `sys/kern/` | processes, memory, system calls, buffer cache, filesystem |
| `sys/dev/` | KL11 (console), DZ11/DZV11, RH70 or RH11/RP, RL11/RLV12, RK11, MSCP (`ra.c`), device discovery, terminal line discipline and pseudo-terminals |
| `sys/mod/` | loadable modules: DEUNA/DELUA (`xu`) and DEQNA/DELQA (`xq`) Ethernet |
| `sys/kern/sock.c` | sockets, passed to a server process: `netd` for TCP/IP, `dnetd` for DECnet |
| `sys/kern/rfs.c` | mounts served by a process: inode operations passed to `/lib/dnmount` (a DECnet node's files), `/lib/nfsmount` (NFS), `/lib/ftpmount` (FTP) or `/lib/extmount` (ext2/3/4) |
| `apps/` | applications: the BBS (`apps/bbs`) |
| `lib/`, `include/`, `cmd/` | C library, headers, programs |
| `lib/xlib/` | the X protocol, and the widgets the X programs share |
| `lib/arc/` | what `gzip`, `zip`, `lha` and `tar` share: deflate, inflate, LZH, checks, file names |
| `lib/lwip/` | lwIP 2.2.1, the TCP/IP stack in `netd` |
| `etc/` | `manifest` (what goes in the root filesystem), passwd, ttys, motd, net, decnet, dnnodes |
| `lib/basic/` | the `basic` interpreter |
| `lib/bsdcc/` | the native C compiler (from 2.11BSD) and our as, ld, cc; its headers and examples |
| `lib/bsdmake/` | `make`, from 2.11BSD |
| `lib/bsdpascal/` | Berkeley Pascal (`pi`, `px`, `pix`) from 2.11BSD, as a package |
| `lib/bearssl/` | BearSSL, with `tlsd`, `libtls` and `tget`, as a package |
| `lib/libc/ndbm.c`, `lib/libdbm/` | 2.11BSD's `ndbm` (in libc) and the old `dbm` calls (`-ldbm`) |
| `tools/` | toolchain script, GCC patch and floating point, mkfs, mkdisk, fsck |
| `tests/` | host tests and the multi-line login test |
| `tools/screenshots.py` | boots the system and draws the screenshots in `docs/images` |
| `docs/` | the command reference, and the screenshots |

## Design

- Kernel: split I/D, 22-bit mapping. D pages 0-3 data, 4-5 copy windows,
  6 the current process's 4 KB kernel stack, with its open file table and FP11
  registers at the bottom, 7 the I/O page.
- One kernel for all machines: at boot it probes for a Unibus map, the 11/70's
  memory size register and the disk controllers' extended address registers,
  and does without whichever is missing.
- Processes: shared read-only text (64 KB, or more in up to 15 overlays,
  2.11BSD's format: `ld -Z`), up to 56 KB data, 8 KB stack; all in memory,
  no swapping. Limit 64 processes. Not preemptive in the kernel.
- Disk: block 0 boot (and an MBR partition table, if divided), 1-255 kernel,
  256 on filesystem (superblock, bitmap, inodes, data; 14-character names;
  1 GB maximum file), ending with partition 1 on a divided disk. Other
  filesystems (ext, NFS, FTP, a DECnet node's) are served by processes through
  `rfs.c`, with names up to 255 characters.
- Passwords: salted, iterated SHA-256 in `/etc/shadow` (mode 0600).

## Limits

- No FPU is needed: programs are built soft-float, and `xfract` and `basic` use
  the FP11 only when the kernel found one. Keep it that way; any FPU support
  must be optional.
- No swapping or job control.
- Delayed writes are flushed every 30 s; use `halt`, not a simulator kill, or
  the last files written may be lost.
- The clock restarts from the image's build time; set it with `date`.
- Kernel text must stay under 58 KB (I pages 0-6 and 2 KB of 7) and its data
  under 29 KB; the rest is the module's (6 KB of text).
- Booting: the ROM reads block 0, which reads the loader (blocks 1-14). The
  loader moves itself to 192 KB, reads the kernel (block 16 on) to 0, checks
  it against the checksum in block 15 and starts it. If it stops with
  `boot: disk error`, `boot: no kernel` or `boot...: bad kernel checksum`,
  `make upgrade` reinstalls all of these.

## BASIC

`basic` is a BASIC in the style of DEC's BASIC-PLUS, the BASIC of RSTS/E, meant to run RSTS/E
programs as they are listed. Type `basic` for the `Ready` prompt (a line with a number is kept in
the program, any other line runs at once), or `basic file` to run a program, or start a program
that begins `#!/bin/basic` as a command.

- Statements: `LET PRINT` (`PRINT USING`) `INPUT LINPUT IF FOR WHILE UNTIL GOTO GOSUB ON DIM READ DATA
  DEF` (one line or `FNEND`), `OPEN CLOSE` (sequential and record files, `FIELD GET PUT`), `MAT`,
  `ON ERROR RESUME`, `CHAIN KILL NAME SLEEP CHANGE`, and the statement modifiers
  (`PRINT I IF I > 2 FOR I = 1 TO 9`). `GO TO`, `&` continuation, `REMARK`, `><` and the other
  BASIC-PLUS spellings are accepted.
- Functions: the usual numeric and string ones, `SEG$ EDIT$ DATE$ TIME$ ERT$ RAD$ SWAP%`, and others.
- Numbers are 32-bit (about 7 digits), on the FP11 if there is one and in software otherwise, with the
  same results. Names ending `%` are 16-bit integers.
- Not there: virtual arrays, real `SYS` calls, 64-bit numbers.
- `/lib/basic` holds examples and games (`hamurabi lander bagels nim trek`), and `check.bas` and
  `plus.bas`, which test the interpreter.

See [docs/commands.md](docs/commands.md#basic) for the whole language, and
[docs/commands.md](docs/commands.md#games) for the games written in C (`snake`, `g2048`, `life`,
`blackjack`, `hangman`, `wump`). `cc` compiles old (K&R) C on the machine itself; see
[docs/commands.md](docs/commands.md#compiling-c).

## GCC patch

GCC 14.3's pdp11 backend miscompiles long comparisons, byte and variable
right shifts, and 16x16->32 multiplies.
`tools/patches/gcc-14.3.0-pdp11-codegen.patch` fixes these; an unpatched
compiler will not produce a working system. `cmd/cctest.c` checks for them.

GCC's own software floating point does not work in the PDP-11's formats.
`tools/libgcc/decfp.c` replaces it (the toolchain script puts it into libgcc);
`make check-host` tests it against exact arithmetic.
