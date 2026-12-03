# pdp11_os

A Unix-style multi-user operating system for a PDP-11/70 with 4 MB, written
from scratch. It boots from an RP06 and takes logins on the console and on
8 DZ11 serial lines.

    tools/build-toolchain.sh   # once; downloads, patches and builds pdp11-aout gcc
    make                       # build/disk.img
    make run                   # boot run/disk.img in simh; console on this terminal
    telnet localhost 2311      # in other terminals: serial lines tty0-tty7
    make check                 # full test: boots a scratch copy of the image
    make fresh                 # replace run/disk.img with the new build (ERASES it)

Initial accounts are in `etc/initial-passwords`: `root`/`root`, `guest`/`guest`.
Change them with `passwd`. As root, `halt` shuts down cleanly; then type `quit`
(or press Ctrl-E first) at the simh prompt. The simulator path is `SIMH` in
`config.mk`; override it in `config.local.mk`.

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

## Layout

| Path | Contents |
|---|---|
| `boot/` | RP06 boot block |
| `sys/machine/low.s` | vectors, MMU start-up, traps, context switch |
| `sys/kern/` | processes, memory, system calls, buffer cache, filesystem |
| `sys/dev/` | console, DZ11, RP06, terminal line discipline |
| `lib/`, `include/`, `cmd/` | C library, headers, programs |
| `etc/` | `manifest` (what goes in the root filesystem), passwd, ttys, motd |
| `tools/` | toolchain script, GCC patch, mkfs, mkdisk, fsck |
| `tests/` | host tests and the multi-line login test |

## Design

- Kernel: split I/D, 22-bit mapping. D pages 0-3 data, 4-5 copy windows,
  6 the current process's 4 KB kernel stack, 7 the I/O page.
- Processes: shared read-only text (30 KB), up to 56 KB data, 8 KB stack; all
  in memory, no swapping. Limit 64 processes. Not preemptive in the kernel.
- Disk: block 0 boot, 1-255 kernel, 256 on filesystem (superblock, bitmap,
  inodes, data; 14-character names; 8 MB maximum file).
- Passwords: salted, iterated SHA-256 in `/etc/shadow` (mode 0600).

## Limits

- No swapping, mount, floating point in user programs (FPP registers are not
  saved), job control or environment variables.
- Delayed writes are flushed every 30 s; use `halt`, not a simulator kill.
  `tools/fsck.py run/disk.img` checks an image but does not repair it.
- The clock restarts from the image's build time; set it with `date`.
- The kernel image must stay under 56 KB, and its data under 32 KB.

## GCC patch

GCC 14.3's pdp11 backend miscompiles long comparisons, byte and variable
right shifts, and 16x16->32 multiplies.
`tools/patches/gcc-14.3.0-pdp11-codegen.patch` fixes these; an unpatched
compiler will not produce a working system. `cmd/cctest.c` checks for them.
