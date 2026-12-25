# Command reference

Every program on the system, with its options. Programs are in `/bin` unless
noted. Unless stated otherwise, the exit status is 0 for success and 1 for
failure. Commands marked *(root)* refuse other users or need root's files.

| | |
|---|---|
| [The shell](#the-shell) | `sh` and its builtins |
| [Files and directories](#files-and-directories) | `ls cat cp mv ln rm mkdir rmdir chmod chown pwd find more` |
| [Archives](#archives) | `tar gzip gunzip zcat zip unzip lha` |
| [Text](#text) | `echo grep sort uniq head tail cut tr wc expr test [` |
| [Processes and the system](#processes-and-the-system) | `ps kill nice nohup sleep cron date sysinfo mem who whoami id env sync halt reboot` |
| [Users and logins](#users-and-logins) | `user passwd su edit config login getty init` |
| [Disks](#disks) | `mount umount df dd mkfs fsck resizefs part tu58d` |
| [Network hardware](#network-hardware) | `modload modunload lsmod ether` |
| [TCP/IP](#tcpip) | `netd telnetd httpd ftpd ftp ifconfig ping host ntpdate nc` |
| [The cluster](#the-cluster) | `clusterd cluster crun cpar` |
| [DECnet](#decnet) | `dnetd nmld ncp loop dndir dntype dncopy dndel dnrename sethost ctermd fald` |
| [The BBS](#the-bbs) | `bbs bbsadm bbsxfer` |
| [X programs](#x-programs) | `xclock xdesk xedit xfilemanager xfract xterm xviewer` |
| [BASIC](#basic) | `basic`, and the BASIC programs in `/lib/basic` |
| [Compiling C](#compiling-c) | `cc`, with its assembler and linker |
| [Pascal](#pascal) | `pi px pix`, from the package `pascal` |
| [HTTPS and TLS](#https-and-tls) | `tget`, `tls.h`, from the package `bearssl` |
| [Games](#games) | `snake g2048 life blackjack hangman wump` |
| [Test programs](#test-programs) | `stress cctest serseq` |

Alphabetically: [`[`](#test), [`basic`](#basic), [`bbs`](#bbs), [`bbsadm`](#bbsadm), [`bbsxfer`](#bbsxfer), [`cat`](#cat), [`cctest`](#test-programs),
[`chmod`](#chmod), [`cluster`](#cluster), [`clusterd`](#clusterd), [`cpar`](#cpar), [`crun`](#crun), [`chown`](#chown), [`config`](#config), [`cp`](#cp-mv), [`cron`](#cron), [`cut`](#cut),
[`date`](#date), [`dd`](#dd), [`df`](#df), [`dncopy`](#dncopy), [`dndel`](#dndel), [`dndir`](#dndir), [`dnetd`](#dnetd),
[`ctermd`](#ctermd), [`dnrename`](#dnrename), [`fald`](#fald), [`nmld`](#nmld), [`dntype`](#dntype), [`echo`](#echo),
[`edit`](#edit), [`env`](#env), [`ether`](#ether), [`expr`](#expr),
[`find`](#find), [`fsck`](#fsck), [`getty`](#init-getty-login),
[`grep`](#grep), [`gzip`, `gunzip`](#gzip-gunzip-zcat), [`halt`](#halt), [`head`](#head-tail), [`host`](#host),
[`id`](#whoami-id), [`ifconfig`](#ifconfig), [`init`](#init-getty-login),
[`kill`](#kill), [`lha`](#lha), [`ln`](#ln), [`login`](#init-getty-login), [`loop`](#loop),
[`ls`](#ls), [`lsmod`](#modload-modunload-lsmod), [`mem`](#mem),
[`mkdir`](#mkdir-rmdir), [`mkfs`](#mkfs),
[`modload`](#modload-modunload-lsmod),
[`modunload`](#modload-modunload-lsmod), [`more`](#more),
[`mount`](#mount), [`mv`](#cp-mv), [`nc`](#nc), [`ncp`](#ncp),
[`netd`](#netd), [`nice`](#nice), [`nohup`](#nohup), [`ntpdate`](#ntpdate), [`part`](#part), [`passwd`](#passwd), [`pi`](#pascal), [`ping`](#ping), [`pix`](#pascal), [`px`](#pascal),
[`ps`](#ps), [`pwd`](#pwd), [`reboot`](#reboot), [`resizefs`](#resizefs), [`rm`](#rm), [`rmdir`](#mkdir-rmdir),
[`seed`](#seed), [`serseq`](#test-programs), [`sethost`](#sethost), [`sh`](#the-shell), [`sleep`](#sleep), [`sort`](#sort),
[`stress`](#test-programs), [`su`](#su), [`sync`](#sync),
[`sysinfo`](#sysinfo), [`tail`](#head-tail), [`tar`](#tar), [`telnetd`](#telnetd), [`httpd`](#httpd), [`ftp`](#ftp), [`ftpd`](#ftpd),
[`test`](#test), [`tr`](#tr), [`tu58d`](#tu58d), [`umount`](#umount), [`uniq`](#uniq),
[`unzip`](#zip-unzip), [`user`](#user), [`wc`](#wc), [`who`](#who), [`whoami`](#whoami-id), [`zcat`](#gzip-gunzip-zcat), [`zip`](#zip-unzip), and the
X programs and [games](#games).

---

## The shell

![The shell](images/shell.png)

`sh` is the login shell and runs scripts: `sh file [args]`, or a file
that is executable.

An executable file that begins `#!/path [argument]` (63 characters at most)
is run by that program, whatever starts it.

**Syntax:** pipelines `a | b`; redirection `< file`, `> file`, `>> file`;
`;`, `&` (background), `&&`, `||`; `'single'` and `"double"` quotes and `\`;
`*` and `?` file name patterns; `#` comments; command substitution `` `cmd` ``
and `$(cmd)`.

**Variables:** `NAME=value`, `$NAME`, `${NAME}`; `$?` (last status), `$$`
(the shell's pid), `$0`-`$9`, `$#`, `$*`, `"$@"`. `NAME=value command` sets a
variable for one command. Unquoted expansions are split into words.

**Control:**

    if cmd; then ...; elif cmd; then ...; else ...; fi
    while cmd; do ...; done              # until cmd; do ...; done
    for x in a b *.c; do ...; done       # without `in`: the arguments
    case $x in a|b) ...;; *.c) ...;; *) ...;; esac

**Builtins:**

| Builtin | |
|---|---|
| `cd [dir]` | change directory; `$HOME` without an argument |
| `exit [n]` | leave the shell, with status `n` |
| `exec cmd [args]` | replace the shell with `cmd` |
| `umask [octal]` | show or set the file creation mask |
| `wait` | wait for all background commands |
| `export NAME[=value]` | pass a variable to programs |
| `unset NAME...` | remove variables |
| `set` | list all variables |
| `. file` | read commands from `file` in this shell |
| `read NAME...` | read a line; split it into the variables, the last takes the rest |
| `shift [n]` | drop the first `n` arguments (default 1) |
| `break [n]`, `continue [n]` | leave, or go round again, `n` enclosing loops |
| `true`, `false`, `:` | status 0, 1, 0 |

At a prompt the shell edits the line itself: arrows, Home/End, ^A ^E ^B ^F,
Up/Down (or ^P ^N) for the last 16 lines, ^U and ^K to erase, ^L to redraw,
Tab to complete a command or file name. ^D on an empty line logs out.

Not supported: functions, `( )` subshells, `$(( ))`, `[a-z]` patterns, `2>`,
here-documents and job control. A login shell reads `~/.profile`.

## Files and directories

### ls
`ls [-lad] [file...]`
List directories, or name files. `-l` long form (mode, links, owner, size,
time), `-a` include names starting with `.`, `-d` list a directory itself, not
its contents. Several arguments are each headed with their name.

### cat
`cat [file...]`
Copy the files, or standard input, to standard output.

### cp, mv
`cp [-v] from to`, `cp [-v] from... directory`
`mv [-v] from to`, `mv [-v] from... directory`
Copy or move files (not directories). The target is replaced. With several
sources the last argument must be a directory. `mv` renames within a disk and
copies and removes across disks. `-v` prints `from -> to` for each file done.

### ln
`ln existing new`
Make a hard link. There are no symbolic links.

### rm
`rm [-rf] file...`
Remove files. `-r` removes directories and everything in them, but never
files on a disk mounted inside them. `-f` says nothing about missing files.

### mkdir, rmdir
`mkdir dir...`, `rmdir dir...`
Make directories (mode 0777 less the umask), or remove empty ones.

### chmod
`chmod octal-mode file...`
Set the mode, in octal only, for example `chmod 755 script`. Set-uid (4000),
set-gid (2000) and sticky (1000) bits are allowed.

### chown
`chown user file...` *(root)*
Give files to `user`.

### pwd
`pwd`
Print the current directory.

### find
`find [path...] [-name pattern] [-type f|d|c]`
Print every path under the given paths (default `.`) that matches. Patterns
use `*` and `?`; quote them. `-type` is file, directory or character device.

### more
`more [file...]`
Show text a screen at a time: Space for the next screen, Return for the next
line, `q` or ^C to stop. Keys are read from the terminal, so it works at the
end of a pipeline.

## Archives

Names on this system have at most 14 characters, and a longer one is cut (an
ext, NFS or FTP mount holds 255, and cuts nothing). These programs will not let two files
become one that way: the second is reported and
left out. Nothing is ever extracted outside the current directory (a leading `/`
is dropped, and a name with `..` refused), and there are no symbolic links.
Files get back their modes and times.

### tar
`tar c[vz][f archive] [-C directory] file...`
`tar r[v]f archive file...`
`tar t[vz][f archive] [file...]`
`tar x[opvz][f archive] [-C directory] [file...]`
Create an archive (`c`), add to the end of one (`r`), list it (`t`) or extract
from it (`x`). Directories go in with everything in them. `f` names the archive,
which may be a disk without a file system, such as `/dev/rl1`; without it, or as
`-`, it is standard input or output. `z` passes it through `gzip`; a file that is
compressed is recognised without it. `v` names each file, or lists as `ls -l`
does. Files named are extracted alone; a directory's name is all that is in it,
and `*` and `?` match, if quoted.

For root, owners and the whole mode are restored, unless `o` is given. Others
get the mode less the umask, unless `p` is given. Existing files are replaced.
Archives are in the POSIX (ustar) form; GNU's and POSIX's long names are read.

    tar czf /tmp/home.tgz /home
    tar xzf /tmp/home.tgz -C /mnt

### gzip, gunzip, zcat
`gzip [-cdfkntv] [-1 to -9] [file...]`
`gunzip [-cfktv] [file...]`, `zcat [file...]`
Compress each file to `file.gz`, or expand `file.gz` to `file` (and `file.tgz` to
`file.tar`), and remove the first. With no file, or `-`, standard input goes to
standard output. `-c` writes to standard output and keeps the file, `-k` keeps it,
`-f` replaces without asking, `-t` only tests, `-v` reports the sizes, `-n` leaves
out the name and time, `-d` expands. `-1` is the quickest, `-9` the smallest; `-6`
is usual. `gzip` refuses a file whose name with `.gz` would be over 14 characters
(except on an ext mount): use `gzip -c file > short.gz`.

### zip, unzip
`zip [-jqr] [-0 to -9] archive file...`, `zip -d archive member...`
`unzip [-lnopqt] archive [member...] [-d directory]`
`zip` puts files in an archive, replacing those of the same names, or deletes
some (`-d`). `-r` takes directories with all that is in them, `-j` leaves the
directories out of the names, `-0` only stores, `-q` is quiet. `.zip` is added to
a name without a dot. `unzip` extracts, or lists (`-l`), tests (`-t`) or prints
(`-p`). It asks before replacing a file, unless told always to (`-o`) or never
(`-n`). Encrypted and zip64 archives cannot be read.

### lha
`lha {a|c|d}[jq] archive file...`
`lha {l|x|t|p}[fq] archive [member...]`
LHA and LHarc archives, `.lzh` or `.lha`. `a` adds files, and directories with all
that is in them, replacing those of the same names; `c` creates the archive anew;
`d` deletes members. `l` lists, `x` extracts, `t` tests and `p` prints. `j` leaves
directories out of the names, `q` is quiet, and `f` replaces files without
asking. It writes `-lh5-`, and reads `-lh4-`, `-lh5-`, `-lh6-` and what is only
stored; the older `-lh1-` and the larger `-lh7-` cannot be read.

## Text

![A shell script and text tools](images/text.png)

Lines longer than 999 characters are split, except by `head`, `tail` and `tr`.

### echo
`echo [word...]`
Print the words, separated by spaces. There are no options.

### grep
`grep [-vinclq] pattern [file...]`
Print lines that match. Patterns: `.` any character, `[a-z]` and `[^a-z]`,
`*` repeat, `^` and `$` anchors, `\c` a literal character. `-v` lines that
don't match, `-i` ignore case, `-n` line numbers, `-c` count only, `-l` names
of matching files only, `-q` no output. Status 0 if any line matched, 1 if
none, 2 on error.

### sort
`sort [-rnu] [-k field] [file...]`
Sort lines. `-r` reverse, `-n` by number, `-k N` from the Nth blank-separated
field on, `-u` keep one of each set of equal lines. Input beyond 24 KB is
sorted in runs in `/tmp` and merged, up to about 240 KB.

### uniq
`uniq [-cdu] [file]`
Drop adjacent repeated lines. `-c` count each, `-d` repeated lines only,
`-u` unrepeated lines only.

### head, tail
`head [-n N | -N] [file...]`, `tail [-n N | -N] [file...]`
The first or last N lines (default 10). `tail` keeps the last 30,000 bytes.

### cut
`cut -c list [file...]`, `cut -f list [-d char] [file...]`
Characters, or fields separated by tabs (or `char`). A list is like
`1,3-5,7-`.

### tr
`tr [-ds] set1 [set2]`
Translate characters of `set1` to those of `set2`, which is padded with its
last character. `-d` deletes characters in `set1`, `-s` squeezes repeats. Sets
may have ranges `a-z` and `\n`, `\t`, `\\`, `\ooo`.

### wc
`wc [file...]`
Lines, words and bytes.

### expr
`expr arg op arg ...`
32-bit integer and string expressions, one operator or operand per argument:
`|` `&` `=` `!=` `<` `<=` `>` `>=` `+` `-` `*` `/` `%` `(` `)`. Quote `*`,
`<`, `>`, `|`, `&`, `(` and `)` from the shell. Status 0, or 1 if the result
is empty or zero, 2 on error.

    i=$(expr $i + 1)

### test
`test expression`, `[ expression ]`
Status 0 if true, 1 if false. Files: `-e` exists, `-f` file, `-d` directory,
`-s` not empty, `-r` `-w` `-x` readable, writable, executable. Strings: `-n`,
`-z`, `=`, `!=`. Numbers: `-eq -ne -lt -le -gt -ge`. Combine with `!`, `-a`,
`-o` and `( )`.

## Processes and the system

### ps
`ps [-l] [-u user] [-t line]`
Processes in pid order: pid, parent, user, terminal, state, memory in KB, CPU
time and command. States: R running, S sleeping, Z exited but not yet waited
for, N starting. `-l` adds the process group and the text, data and stack
sizes. `-u` and `-t` choose one user's or one terminal's processes. Text is
shared, so the KB column summed overstates memory use.

### kill
`kill [-signo] pid...`
Send a signal, by number (default 15, SIGTERM). `kill -9 pid` cannot be
caught. A negative pid signals a whole process group. A user may signal only
their own processes.

### nice
`nice [-n inc] command [arg ...]`, `nice`
Run a command at a lower priority: `inc` (default 4) is added to the process's
nice value, which runs from 0 (normal) to 7. A process with a higher value
only runs when nothing with a lower one wants the CPU. Only root may give a
negative `inc`. With no command, print the current value. See nice(2).

### nohup
`nohup command [arg ...]`
Run a command detached from the terminal, so that it stays alive when the
session that started it ends. It gets a session of its own (no controlling
terminal), ignores hangup, reads from `/dev/null`, and writes to `nohup.out` in
the current directory if its output was a terminal. It does not wait: write
`nohup xdesk -d PNW::0 &` to get the prompt back. Stop it with `kill`.

### sleep
`sleep seconds`

### cron
`cron [-f]` *(root)*, `cron -t [file]`
Run commands at set times, from `/etc/crontab`. `/etc/rc` starts it at boot;
an `/etc/rc` kept from before that needs the line `cron` added. `-f` stays in the foreground. `-t` only checks the table, or another file, and
says what is wrong with it.

Each line of the table is five time fields, a user, and a command, which `sh` runs as that user
in the user's home directory. Lines beginning `#` are comments.

    # minute hour day-of-month month day-of-week user command
    0 3 * * * root df >> /root/disks
    */15 8-18 * * mon-fri guest date >> /tmp/times

A field is `*`, a number, a range `1-5`, a range with a step `*/15` or `0-30/10`, or a list of
these separated by commas. Months and days of the week may be names (`jan`, `mon`); Sunday is 0
or 7. If both days are given, neither beginning `*`, the command runs on either. Times are UTC, as `date`
shows them. There may be 40 commands, of up to 159 characters each.

What a command writes goes to the console unless it is redirected, and so do `cron`'s own
messages. `cron` sees within a minute that the table has changed; it ignores a table that does
not belong to root or that others may write. When the clock is set by more than 5 minutes the
times passed over are not made up.

### date
`date`, `date YYYYMMDDhhmm[ss]` *(root to set)*
Show or set the time, in UTC. The clock restarts from the image's build time
at each boot; set it with `date` or [`ntpdate`](#ntpdate).

### sysinfo
`sysinfo`
The CPU model (11/44, 11/53, 11/70, 11/73, 11/84, 11/93 or 11/94, worked out at
boot from the registers the machine has; a Q-bus KDJ11-B is an 11/83 or an
11/73B and nothing tells those apart, so it is shown only as "PDP-11"), the J-11 board and
whether the bus is Unibus or Q-bus, the floating-point unit if fitted, memory,
the disks and terminals found at boot, the network module, the time and the
uptime. The same model name is on the web status page and in `xdesk`.

### mem
`mem`
Memory in use and free, the disk cache, how full the kernel's process,
file and inode tables are, and the context switches since boot.

### who
`who`
Who is logged in, on which line, since when.

### whoami, id
`whoami` prints your user name; `id` the real and effective user ids and the
group id.

### env
`env`
Print the environment.

### sync
`sync`
Write delayed disk writes now. The system also does it every 30 seconds.

### halt
`halt` *(root)*
Stop every other process, flush and mark the disks clean, and halt the CPU.
In simh, then type `quit`. Always halt before stopping the simulator.

### reboot
`reboot` *(root)*
Shut down as `halt` does, then load the system again from the disk it booted
from. No boot ROM or console command is needed.

### pkg
    pkg update                 # fetch the index of each repository
    pkg install name|file.pkg...   # fetch and install, with what they need
    pkg remove name...         # delete a package's files
    pkg upgrade                # install what the index has newer
    pkg search [text]          # available packages (* marks installed ones)
    pkg show name              # what the index says; whether installed
    pkg list                   # installed packages
    pkg owns /path             # the package a file came from
    pkg sources                # the repositories read from /etc/pkg
    pkg clean                  # empty the cache of downloaded packages
    pkg -f ...                 # go on past a clash, a need, a bad checksum
A package manager in the way of apt-get. A package is a `tar` archive (gzipped
or not) whose first member, `+CONTROL`, says `Package:`, `Version:`,
`Depends:` (names, separated by commas) and `Description:`; then, if it has
them, `+INSTALL` and `+REMOVE`, shell scripts; the rest are files as they go
under `/`. `pkg install file.pkg` installs one from a file (what it
needs is fetched); `pkg install name` takes it from a repository.

`+INSTALL` is run, as `sh +INSTALL install|upgrade name version` with `/` the
current directory, after the files are in; its failure is reported, and the
package stays installed. `+REMOVE` (kept in `/lib/pkg/list`) is run as
`sh +REMOVE remove name version` before `remove` deletes the files; if it fails
the package stays, unless `-f`. A needed package is always installed before
one that needs it.

Repositories are listed in `/etc/pkg/sources.list`, as `/etc/apt/sources.list`
lists them: a line each, `#` starts a comment, and what follows the address
is a label (the word `repo` or `deb` before it is allowed). More may be put in
`*.list` files in `/etc/pkg/sources.list.d`. They are tried in order, and when
more than one has a package the newest version is used. `pkg sources` shows
what was read.

    http://192.168.10.151:8080/pdp11   local
    cppnod::pkg

Each holds the packages and an index, `Packages`: the `+CONTROL` of each, with
`Filename:`, `Size:` and `CRC:` (CRC-32C, in hex) added, divided by blank
lines. It may be on a web server (HTTP), on a DECnet node (fetched with
`dncopy`) or in a directory, such as one `mount` has made from an FTP or NFS
server or a disk. A download is checked against its `Size` and `CRC` before it
is installed. `tools/mkpkg.py` makes packages and the index on the build
machine.

Two ndbm data bases in `/lib/pkg` keep it quick: `avail` (the index, made by
`update`) and `status` (what is installed, and each file's owner). A file that
belongs to another package stops an install, found by one lookup, and `owns`
answers at once. A package's file list is `/lib/pkg/list/name`. `remove` and
an upgrade delete files by it, and directories left empty. `remove` refuses a
package another needs. `install`, `remove`, `update`, `upgrade` and `clean`
are for root.

## Users and logins

### user
    user list                      # accounts; root also sees their state
    user add name [full name]      # (root) create the account, home and password
    user del [-r] name             # (root) -r removes the home directory too
    user lock name                 # (root) refuse logins
    user unlock name               # (root)

### passwd
`passwd [name]`
Change your password, asking for the old one first. Root may change anyone's
without it. Passwords are salted, iterated SHA-256 in `/etc/shadow`.

### su
`su [user]`
Start a shell as `user` (default root), after their password unless you are
root. It starts with a clean environment and `PATH`.

### edit
`edit file`
A full-screen editor for a 24x80 VT100, for files up to 40,000 bytes.

| Keys | |
|---|---|
| arrows, Home, End | move |
| ^Y / ^V, PgUp / PgDn | a screen up, down |
| ^O | save |
| ^X | exit |
| ^W | find |
| ^K | cut the line; repeat to collect several |
| ^U | paste |
| ^L | redraw |

There is no undo.

![edit](images/edit.png)

### config
A full-screen editor for the machine's setup, root only, drawn with the [tui](tui.md)
library. Five pages (Tab, or left and right, change page; F3 to F7 go to one;
up and down pick a setting; Enter changes it, by a list of the choices or a field to type
in, and space steps to the next choice; F2 or `s` saves, Alt-X or `q` quits, asking first if
there is something unsaved; F10 opens the menu bar):

- **TCP/IP:** the Ethernet driver (`xu` for a Unibus DELUA/DEUNA, `xq` for a Q-bus
  DEQNA/DELQA, or none), dhcp or a static address, netmask, gateway and name server
  (`/etc/net`), and whether `netd`, `telnetd`, `httpd`, the [BBS](#the-bbs)
  and `ftpd` start at boot.
- **DECnet:** whether `dnetd` starts, and this node's `area.node` address and name
  (`/etc/decnet`).
- **Serial lines:** for each of `console`, `tty0`-`tty7` and `ttyS1`-`ttyS3`, `getty` (a
  login, in `/etc/ttys`), `off`, or `tu58` (the TU58 drive: `tu58d -l /dev/ttyS3 -b 38400`
  in `/etc/rc`). Only one line can have the TU58; the console always has a login.
- **Mounts:** up to four remote directories to mount at boot, each a source
  (`host:/path` for NFS, `ftp://host/path` for FTP, `NODE"user password"::dir` for
  DECnet), the directory to mount it on, and NFS or FTP options. They go in `/etc/mounts`, which only root can read,
  and `mount -a &` in `/etc/rc`.
- **Cluster:** whether `clusterd` starts (it needs `netd`), this machine's host name
  (`/etc/hostname`), and the cluster's name, key and whether root may be run as, which are
  `name`, `key` and `root` in `/etc/cluster` (mode 0600; other lines of it, such as `allow`, are
  kept). Without a key the machines only see each other; running as root needs one.

The files are edited where they stand, and each is read again just before it is written,
so comments and lines you have added by hand are kept. `/etc/rc` gets a block between two
`# --- config` marker lines, which `config` rewrites; a line holding only commands it
writes (`modload /lib/xu.mod && netd && dnetd`, `tu58d ...`) is taken over by that block.
Settings that cannot work together (a service with no Ethernet driver, `dnetd` without a
name, two TU58 lines) are refused with the reason. Changes take effect at the next boot.

![config, TCP/IP](images/config-tcpip.png)
![config, DECnet](images/config-decnet.png)
![config, serial lines](images/config-serial.png)

### init, getty, login
`/etc/init` is process 1. It runs `/etc/rc` at boot, starts `/etc/getty` on
each line in `/etc/ttys` whose hardware is fitted, and starts it again when
the user logs out. `getty` prints `/etc/issue` (`\l` becomes the line name)
and reads a name; `login` asks for the password, prints `/etc/motd`, sets
`HOME`, `USER`, `SHELL`, `PATH` and `TERM`, and starts the shell. These are
not run by hand.

## Disks

![mkfs, mount, df and fsck](images/disks.png)

Up to 8 disks can be mounted at once. Devices: `/dev/rp0`-`/dev/rp7` (RP04/05/06; `rp0` only if it is not the root), `/dev/rl0`-`/dev/rl3`
(RL01/02), `/dev/rk0`-`/dev/rk7` (RK05), `/dev/ra0`-`/dev/ra7` (MSCP disks:
UDA50, UD33, RQDX3 and the like). `/dev/root` is the disk the system booted
from. A disk divided by [`part`](#part) names its partitions with `p1`-`p4`
after the disk: `/dev/rootp2`, `/dev/rl1p2`.

### mount
    mount                                  # what is mounted
    mount device directory                 # (root) a disk
    mount -a                               # (root) everything in /etc/mounts
    mount [-t] 'NODE::dir' directory       # (root) another DECnet node's files
    mount [-t] [-o opts] host:/path dir    # (root) a directory exported by NFS
    mount [-t] [-o opts] ftp://host/path dir  # (root) a directory on an FTP server
    mount [-t] [-r] device[p1-4] directory # (root) an ext2, ext3 or ext4 filesystem
List what is mounted, or mount a disk on a directory, given by its full path.

A source with `::` mounts a directory on another node, through its file
server (FAL), with `NODE"user password"::dir` where the node wants an
account; see [Remote files](#remote-files). Every program then works on
those files as on local ones. `/lib/dnmount` serves the mount until it is
unmounted:

- A directory is listed when it is looked in, and again after 30 seconds,
  to see what changed there.
- A file is fetched whole when it is first read or written. If it was
  written, it is sent back whole when the last program using it closes it.
- Text files (records) arrive as lines and go back as records, as with
  `dncopy`. `rm` deletes on the node and `mv` renames there.
- Directories cannot be made or removed. Names longer than 14 characters
  are shortened, keeping the extension, with `~2` and so on where two would
  be the same.
- `-t` writes what the server does to `/tmp/dnmount.log`.

      mkdir /vax
      mount 'VAXXY"me secret"::[ME]' /vax
      edit /vax/login.com

![Another node's files, mounted](images/mount.png)

`mount -a` mounts each line of `/etc/mounts`: `source directory [options]`,
making the directory if it is not there and leaving what is mounted already.
What cannot be mounted yet, because the network is still coming up at boot, is
tried again every 10 seconds for five minutes. `config`'s Mounts page writes the
file.

A source `host:/path` mounts a directory another machine exports by NFS
(version 3, over TCP), served by `/lib/nfsmount` until it is unmounted:

- Reads and writes go to the server as they come, and a write is on its
  disk before it returns. If the connection is lost, a call is sent again
  until the server answers, for ten minutes; the mount itself fails at once
  if the server does not answer. Directories can be made and removed; `mv` links and
  unlinks, or renames where the server cannot link.
- A directory is listed when it is looked in, and again after 30 seconds.
  Names are the server's, whole, up to 255 characters, as on an ext mount
  (below). Room for them is shared: a directory of very many very long
  names may not all be shown at once.
- Files belong to root here, with the permissions the server gives, so
  other users may only read them; `-o owner=NAME` gives them to that user
  instead (as `owner=bbs` for a BBS file area). The server decides what may
  be done.
- `-o` takes, separated by commas: `uid=N,gid=N`, who to be on the server
  (0 if not given, which servers usually take for nobody); `port=N` and
  `mountport=N`, where the server has no portmapper to say.
- A Linux server needs `insecure` in the export for a client through NAT,
  as simh's is. `-t` writes what is done to `/tmp/nfsmount.log`.

      mkdir /mnt/pub
      mount -o uid=1000,gid=1000 192.168.10.151:/srv/pub /mnt/pub

A source `ftp://[user[:password]@]host[:port]/path` mounts a directory on an
FTP server, served by `/lib/ftpmount` until it is unmounted:

- Directories are listed (MLSD where the server has it, else a Unix `LIST`) when
  first looked in, and again whenever you list
  them (`ls`), never by themselves, so a file made on the server meanwhile
  shows after the next `ls`; names are the server's, whole, up to
  255 characters. They can be made and removed, and `mv` renames. A connection
  the server drops, as they do when idle, is made again.
- A file is read from where the reads begin, and the stream kept open for those
  that follow. One is written as the writes come, one after another, and is
  complete on the server when it is closed (so a file is written whole, from
  its start, or added to with `>>`; it cannot be changed in the middle). `>`
  empties a file. `chmod` is `SITE CHMOD`, if the server has it.
- Files belong to root here, or to `-o owner=NAME`. The server decides what may
  be done.
- `-o` takes, separated by commas: `user=NAME,pass=WORD` (anonymous if not
  given; the same may be written in the address), `port=N`, `owner=NAME`.
  `-t` writes what is done to `/tmp/ftpmount.log`.

      mkdir /mnt/ftp
      mount -o user=me,pass=secret ftp://192.168.10.151/pub /mnt/ftp

A device holding an ext2, ext3 or ext4 filesystem (Linux's), a whole pack or a
partition such as `/dev/rootp2`, is served by `/lib/extmount` until it is
unmounted. The kernel keeps only its own filesystem; the ext one is handled
by that process, in its own memory:

- ext2, ext3 and ext4 can be written: files made, written, truncated,
  linked and removed, directories made and removed, modes, owners and
  times. ext4 as `mke2fs` makes it: extents, 64-bit descriptors, flex_bg,
  and metadata checksums, made right on everything written. A directory's
  htree index is dropped when a name is added (Linux reads it without one;
  `e2fsck -D` makes it again).
- ext3's and ext4's journal is written, as Linux does with `data=ordered`:
  a change to the metadata is kept until it is committed, a second after
  the last request (or sooner, when the cache fills), into the journal and
  only then where it belongs; a file's data is written first. If the system
  stops (a crash, or `halt` without `umount`), the next mount replays the
  journal, here or on Linux, and the filesystem is as it was at the last
  commit, not half way through a change. While mounted it is marked
  needs_recovery, as Linux marks it. ext2 has no journal: while mounted it
  is marked not clean, and `umount` marks it clean.
- It is mounted read-only, saying why, with `-r` (or `-o ro` in
  `/etc/mounts`), on a write-protected pack, for features not written here
  (bigalloc, quotas, MMP, inline data), for a journal that cannot be
  replayed, and for a filesystem not unmounted cleanly or with errors
  (`e2fsck` it on Linux first).
- Checksums are not checked when reading. Inline data, encryption and
  meta_bg are refused, as is anything past 2^32 blocks.
- A filesystem whose system stopped without unmounting it has transactions
  left in its journal: they are replayed at mount, as Linux does
  ("journal replayed, 3 blocks"), ext3 or ext4, its checksums kept right.
  Then files left on the orphan list (removed while open, or being cut
  short) are finished, where it can be written. With `-r`, or a
  write-protected pack, nothing is replayed: it says so, and what was
  written last may be missing.
- Names are whole, up to 255 characters, for every program that reads
  directories (`ls`, `find`, the shell's `*` and Tab, `xfilemanager`,
  `ftpd`, `httpd`, the archivers). A path can have 511 characters.
  `fald` leaves out names over 14 characters, and `xfilemanager` shows the
  first 13 of one, then `>`.
- A symbolic link reads as a small file holding where it points. Devices,
  fifos and sockets are not shown, and none can be made. Set-user-ID bits
  are not shown. Creating a file where it cannot be written says "disk full".
- Inode numbers above 64511 get numbers of their own, up to 1024 of them;
  make big filesystems with `mke2fs -N` to keep under that.
- `-t` writes what is done to `/tmp/extmount.log`.

      mkdir /mnt
      mount /dev/rootp2 /mnt
      cp /mnt/notes.txt /home/guest

### umount
`umount device`, `umount directory`, `umount NODE::dir`, `umount host:/path` *(root)*
Unmount a disk. Always do this before removing a pack or stopping the
simulator.

### df
`df`
Size, used and free space, in KB, of the root and each mounted disk.

### dd
`dd [if=file] [of=file] [bs=n] [count=n] [skip=n] [seek=n] [conv=notrunc]`
Copy a file, a disk (`/dev/rl0`, `/dev/ra0` and so on, in whole 512-byte
blocks) or standard input to another, in blocks of `bs` bytes (default 512, at
most 30720). A number may end in `b` (512), `k` (1024) or `m` (1048576).
`skip` and `seek` count blocks of `bs` on the input and the output, `count`
limits the blocks copied. The output file is emptied first unless `seek` or
`conv=notrunc` is given. The totals go to the error output. A file offset is a
signed 32-bit number, so `skip` and `seek` stop at 2 GB. For example
`dd if=/dev/zero of=/tmp/big bs=1k count=100`.

The devices `/dev/null` (reads end at once, writes are discarded), `/dev/zero`
(reads give zero bytes, writes are discarded) and `/dev/urandom` and `/dev/random`
(the same: random bytes, never waiting) are in `/dev`. The random bytes come from
ChaCha20 keyed from a pool that every clock tick (and where the CPU was), every
character typed, every disk transfer and every frame received stirs, so what they
hold depends on how long the machine has run and what it was doing; a write to the
device stirs the pool with what is written. See [seed](#seed).

### cry
`cry [-t]` *(root)*

The crypto accelerator that kek (the emulator on the Luckfox) has and nothing else does. With no argument it says
whether it is there and which algorithms it has; `-t` hashes and encrypts the FIPS test vectors with it and compares
SHA-256 of 8 KB with the library's own. The driver is in libc (`lib/libc/cry.c`: `crysha256()`, `cryaes()`, `cryaead()` for
AES-GCM and ChaCha20-Poly1305 records, `crymodexp()`, `cryec()` and `cryecdsa()` for RSA, elliptic curves and ECDSA checks,
which `tlsd` uses; `tlsrec` checks them); the
kernel only gives it the registers, as `/dev/crypto` (root only, `sys/dev/cry.c`), and turns addresses into physical
ones. On simh `cry` says there is none.

### seed
`seed [-s | -t]` *(root)*

Keeps the random number generator's state across a boot: `/etc/rc` runs `seed`,
which writes the 32 bytes of `/etc/random-seed` into the generator and then
replaces them with 32 new ones (so a crash does not reuse a seed); `halt` and
`reboot` save one too. `-s` saves one only. `-t` tests: ChaCha20, built as the kernel
is, against the RFC 8439 test vector; that two reads differ; that 4096 bytes are
spread evenly. A machine with no seed file, and no one typing or on the network,
has little to stir with for a while: a simulator's timing is coarse, so give a new
system a minute of use (or `seed` after a login) before it makes keys that matter.

### mkfs
`mkfs [-f] device` *(root)*
Make an empty filesystem on a pack. It refuses a pack that already has one
unless given `-f`, which erases it. On an MSCP disk (`/dev/ra0`-`/dev/ra7`) it
fills the whole drive as one filesystem, whatever its size; a write-protected or
empty drive is refused ("write protected", "drive not ready"). On a divided
disk (see [`part`](#part)) it fills partition 1 only.

### resizefs
`resizefs [-p] device` *(root)*
Grow a filesystem to fill its disk. It works only on a new filesystem made with
room to grow: the MSCP image, or `mkfs` on `/dev/ra0`-`/dev/ra7`, which keep a
reserve in the bitmap (enough for 8 GB) and 49152 inodes. Others, and a
filesystem that already fills its disk, are left alone. The disk must be
unused: an unmounted pack, or the root at boot, when only `init` and
`resizefs` run. `init` runs `resizefs -p /dev/root` at every boot, so the MSCP
image grows to fit its drive the first time it starts (a Sabre 850 is twice an
RA81); `-p` says nothing unless it grows something. Nothing moves, so it takes
a second. It cannot shrink a filesystem or add inodes. On a divided disk it
grows only to the end of partition 1.

### part
    part device                            # list a disk's partitions
    part -n device MB                      # (root) divide a pack
List or make a disk's partition table. `-n` makes partition 1 the first MB
megabytes, for this system's filesystem (and the boot block and kernel), and
partition 2 the rest, for an ext2, ext3 or ext4 filesystem made elsewhere. The
table is the PC's (MBR), so Linux sees the partitions too. The pack must be
unused, and a filesystem on it must already fit in MB megabytes.

The root disk is divided before it boots, on the host: `make part` (or
`make part MB=20 EXT=dir`, which also fills partition 2 with an ext3 copy of
`dir`; `EXTFS=ext4` for ext4) runs `tools/part.py` on `run/disk.img`. It cuts the filesystem down to
partition 1, which needs every block in use to lie inside it. `make upgrade`
keeps the table and partition 2 as they are.

### fsck
`fsck [-y | -p] device` *(root)*
Check a filesystem. Without options it only reports. `-y` repairs it; `-p`
repairs it only if it was not unmounted or shut down cleanly. The pack must
not be mounted. `/dev/root` can be checked while running but is repaired only
at boot, by `init`. Lost files go to `/lost+found`. Status 0 no problems left,
1 problems left, 2 could not check.

### tu58d
`tu58d [-n] [-b baud] [-l line] [-t] [-f image0 [image1]]` *(root)*
Serve the TU58 cartridges `/dev/tu0` and `/dev/tu1` (512 blocks of 512 bytes each). It reads the
kernel's transfer requests from `/dev/tuctl` and carries them out on a TU58 drive over a serial
line, in RSP, the drive's own protocol; the line is `/dev/ttyS3` unless `-l` names another. With
`-f` it keeps the cartridges in image files instead. Take the line out of `/etc/ttys` first (or
let [`config`](#config) do it and start `tu58d` from `/etc/rc`): nothing starts it for you and
nothing restarts it if it dies. It goes into the background unless `-n`; `-t` traces the packets.

`-b` (default 38400) does **not** set the speed of the line: that is set by the drive's switch and
the interface's jumpers (the KL11 has no speed register and the kernel does not program a DZ11's).
It only says how long `tu58d` waits for the drive. A real drive needs a KL11/DL11 line, since a
DZ11 stops at 19200 baud; simh's KL11 receives only about 60 characters a second, so under simh use
a DZ11 line: `tu58d -l /dev/tty7`. `mkfs`, `mount`, `umount`, `fsck` and `df` work on `/dev/tu0` and
`/dev/tu1`; all 512 blocks can be read as they are on the tape, so a cartridge from another system
can be copied with `cp /dev/tu0 image`, and a filesystem made here starts at block 0.

## Network hardware

### modload, modunload, lsmod
`modload file` *(root)*, `modunload` *(root)*, `lsmod`
Load a driver module into the kernel, remove it, or show the loaded one with
its size. There are two modules: `/lib/xu.mod`, for the DEUNA/DELUA Ethernet
card of Unibus machines, and `/lib/xq.mod`, for the DEQNA/DELQA of Q-bus
machines. One module can be loaded at a time. A module fits only the kernel it
was built with.

### ether
    ether                      # station address and counters
    ether listen [count]       # show frames as they arrive
    ether send address text    # send one frame, Ethernet type 88b5
Try out the network driver directly, through `/dev/eth0`. *(root)*

## TCP/IP

Load the card's module first: `modload /lib/xu.mod && netd && telnetd`,
as root or in `/etc/rc`.  On a Q-bus machine it is `/lib/xq.mod`.

### netd
`netd [-f]` *(root)*
The TCP/IP stack (lwIP). It runs every program's sockets, and answers ping
itself. It reads `/etc/net`: the address (or `dhcp`), netmask, gateway and
optionally a DNS server, one to a line. `-f` stays in the foreground.

### telnetd
`telnetd [-f] [-b] [-u user] [-l program] [port]` *(root)*
Telnet logins, on port 23 by default. Each connection gets a free
pseudo-terminal (`ttyp0` and up) and a login. Logging out closes the
connection; losing the connection hangs up the session.

`-l` runs a program on each terminal in place of the login, and `-u` runs it as that user.
`-b` offers the client binary transmission both ways, which file transfers need. The
[BBS](#the-bbs) uses all three.

### httpd
`httpd [-f] [-c config] [-p port] [-r root]` *(root)*
A web server: HTTP/1.0 `GET` and `HEAD` only. Start it after `netd`. It
serves the files under its document root, `/www` by default, and `/status`,
a page made for each request that shows the system, memory, disks, network,
logged-in users and processes. That page reloads every 30 seconds.
`/etc/httpd` holds the settings, one a line: `port 80`, `root /www` and
`user guest`, the user whose permissions it reads files with once it has
the port. `-p` and `-r` override the first two; `-c` names another settings
file. A directory gives its `index.html`, or a list of its files. No path
may contain `..`. `-f` stays in the foreground and logs each request.
`/www` holds a welcome page and `style.css`, which the status page uses too.

    httpd                       # port 80, /www
    httpd -p 8080 -r /home/guest/site

| | |
|---|---|
| ![The welcome page](images/web-welcome.png) | ![The status page](images/web-status.png) |
| `/` | `/status` |

### ftpd
`ftpd [-f] [-P low-high] [port]` *(root)*
File transfer for users of this system, on port 21 by default. Start it after `netd`. Callers log in
with their name and password, start in their home directory and have their own permissions there.
`/etc/ftpusers` lists the names that are not let in, one a line; it starts with `root`. A name with no
password cannot be used. FTP sends passwords and files as plain text, as telnet does: keep it to a
network you trust.

A data connection is made only to or from the caller's own address. If `ftpd` is behind a firewall or
NAT, `-P 2100-2103` keeps the ports of passive ones in that range, to be let through too. Each caller
takes two of the system's 16 sockets while a file is moving; one who says nothing for 15 minutes is
cut off. A name longer than 14 characters is refused, as the system would cut it short and could
replace another file; on an ext mount, one of up to 255 is taken. `-f` stays in the foreground and logs each command.

### ftp
`ftp [-Ainv] [host [port]]`
Copy files to and from another machine's FTP server. It connects, asks for a name and password, and
then takes commands; `help` lists them.

| | |
|---|---|
| `ls [name]`, `cd`, `pwd` | look round there; `lcd` changes directory here, `!command` runs one here |
| `get remote [local]` | fetch a file; `get file -` shows it; `reget` goes on with one that is here in part |
| `put local [remote]` | send a file; `append` adds to the end of one |
| `mget *.c`, `mput *.c`, `mdelete *.c` | many files, asking for each unless `prompt` is off |
| `delete`, `rename`, `mkdir`, `rmdir`, `chmod`, `size` | change things there |
| `ascii`, `binary` | change line ends, for text, or copy files as they are (the default) |
| `open`, `user`, `close`, `bye` | connect, log in, disconnect, end |

`^C` gives up a transfer. `-i` does not ask for each file, `-n` does not log in by itself, `-v` shows
the whole talk with the server, and `-A` has the server open the data connections (active mode), for
the few that cannot do it the other way. Commands can come from a file; then the status is 1 if one
failed:

    ftp -n myhost < script      # open with: user name password

### ifconfig
    ifconfig [eth0]                                       # show
    ifconfig eth0 up | down | dhcp                        # (root)
    ifconfig eth0 address [netmask m] [gw g] [dns d]      # (root)
Show or change the interface, through `netd`. Changes last until `netd`
stops; `/etc/net` holds the settings it starts with.

### ping
`ping [-c count] host`
Send ICMP echo requests, one a second (default 4), and report the replies.

### host
`host name...`
Look up names' addresses with the DNS server in `/etc/net`.

### ntpdate
`ntpdate [-q] server[:port]` *(root to set)*
Set the clock from an NTP server. `-q` only shows the difference.

### nc
    nc [-u] host port          # connect
    nc -l [-u] port            # wait for one connection, or the first datagram
Netcat: standard input goes out, and what comes in goes to standard output.
`-u` uses UDP. It ends when both directions are done (with `-u`, at the end of
input or on ^C).

## The cluster

Machines on one network that share a cluster name find each other, and can run
programs for one another. `clusterd` does it; start it after `netd`. It
broadcasts a small beacon every 5 seconds to the network's broadcast address
(UDP port 4711) with this machine's name, uptime, free memory and processes,
and listens for the others'. A machine that is silent for 15 seconds is shown
down, and forgotten after 60. Broadcasts reach only the one subnet.

`/etc/cluster`, read by `clusterd`, `crun` and `cpar`, one setting to a line,
`#` for comments:

    name pdp11          # the cluster: only the same name join (default pdp11)
    key  a-secret       # up to 32 characters, the same on every machine
    allow /bin/         # where programs may be run from (up to 4; default /bin/)
    root no             # yes: root may be run as, from another machine
    port 4711           # UDP, the beacons
    xport 4712          # TCP, programs to run

Without a `key` machines still see each other, but nothing is run: the beacons
are not signed and the TCP port is not opened. With one, every beacon carries an
HMAC-SHA-256 of itself, and a machine starting a program proves it knows the key
by signing a number the other side chose, so a recording cannot be played back.
The file should be mode 0600. Whoever has the key can run any program in the
`allow` directories as any user but root on all of them, as with `rsh`: the
input and output of what is run are not encrypted, so keep it to a network you
trust. Name the machines with `/etc/hostname`: they all call themselves `pdp11`
otherwise.

### clusterd
`clusterd [-f]` *(root)*
Keeps who is there in `/tmp/cluster` and, if there is a key, runs programs for
the others, up to four at a time, each as the user who asked for it, in that
user's home directory with `PATH=/bin`. `-f` stays in the foreground and says
who comes and goes.

### cluster
`cluster [-w]`
Lists the machines, this one first: name, address, state (`self`, `up`, `down`), uptime, free
memory, processes used of the table, and whether it runs programs. `-w` shows it
again every 2 seconds.

### crun
`crun [-n node | -r] command [argument ...]`
Runs a command on another machine, as you, with your input, output and errors. `node` is a
name from `cluster`, an address, or `self`. Without it the machine with most free memory
(`-r`: but not this one). A command with no `/` is taken from `/bin`. Its exit status is the
command's; 255 if the machine was lost. `crun` is set-user-ID root to read the key, and
gives that up before it does anything else.

    crun -n lab2 ps
    crun -r sort < names.txt > sorted.txt

### cpar
`cpar [-j jobs] [-r] command [argument ...]`
Runs many commands at once, spread over the machines. Each line of the input is one job; it
is put where the argument `{}` is, or at the end. Up to `-j` run at a time (default 4, at most 16), each on
the machine with fewest of this `cpar`'s jobs and then most free memory. What each prints
comes out whole, in the order of the lines. A job whose machine is lost is run again on
another, twice at most. The exit status is the number of jobs that failed.

    ls *.txt | cpar -j 6 gzip {}

A program must be on the machine it runs on, at the same path, and reads that machine's
files: the jobs share nothing but their arguments, input and output. A directory mounted on each
(`nfsmount`, `ftpmount`) is one way to give them the same files. From a program, `rexec()` in
`<cluster.h>` is the call under both: `rexec(node, argv, in, out, err)` starts the program and
returns a process to wait for.

## DECnet

Start `dnetd` before `netd`, because it changes the card's address:
`modload /lib/xu.mod && dnetd && netd`. `/etc/decnet` holds this node's address
and name (only routers in the same area are used). `/etc/dnnodes` holds
optional local names for other nodes, one `area.node NAME` a line, and starts
empty. A command given a name looks in these files and then asks the designated
router.

With `AUTO` for the address (`AUTO PDPOS`, or `AUTO`), `dnetd` gets it from a
MOP load server (cppdecnet's MOP AUTOCONFIG), keeps it in `/etc/dnauto` and
renews it while it runs.

The kernel takes the KW11-L line clock to be 60 Hz. `dnetd` times the
designated router's hellos, and if three gaps running show it is 50 Hz (or 60
again), tells the kernel, which says so on the console. `sysinfo` shows the
rate in use. Time lost before then is not made up: set the clock afterwards.

### dnetd
`dnetd [-f]` *(root)*
DECnet Phase IV, as an endnode. It gives the card the address
AA-00-04-00-xx-xx for this node, finds the designated router from its hellos,
notes every node that says hello on the Ethernet, runs the logical links for
every program's DECnet sockets, and answers loop tests itself (MIRROR, object 25). It starts `nmld`. `-f` stays in the foreground.

### nmld
`nmld [-f]` *(root; dnetd starts it)*
Network management (NML, object 19), read only: other nodes can ask this one
what it is called. Phase IV has no name broadcast. A node learns a name from
its own node database, or by asking the node itself, as cppdecnet does for its
neighbours with `node @neighbours` in its configuration. VMS asks with
`TELL 63.152 SHOW EXECUTOR`, `TELL PDPOS SHOW KNOWN NODES` or `SHOW NODE`, and
PathNoWorks with `pnw-ncp tell`. It answers READ NODE for the executor, for
KNOWN, ACTIVE, ADJACENT and SIGNIFICANT NODES, and for one node by address or
name, from `/etc/decnet` and `/etc/dnnodes`. Anything else is an unrecognized
function.

### ncp
    ncp show executor                       # this node, its router, counters
    ncp show known nodes                    # the nodes on the network, and their names
    ncp show node NAME                      # one node, by name or address
    ncp show known links                    # logical links in use
    ncp show known circuits                 # the Ethernet circuit and its router
    ncp define node 63.160 name NEWBIE      # (root) add to /etc/dnnodes
    ncp purge node NEWBIE                   # (root) remove from /etc/dnnodes
    ncp loop node NAME [count N] [length N] # as loop
Network control, after RSX's and VMS's NCP. `list` works for `show`, `set`
for `define` and `clear` for `purge`. Words may be shortened to three
letters: `ncp sho kno nod`.

`show known nodes` lists this node (`executor`); the nodes on its Ethernet
(`designated router`, `router` or `adjacent`, and how long since each was
heard); the nodes in this area that the router says are active but are not on
the Ethernet (`reachable through the router`, up to 64); and any in
`/etc/dnnodes` not among those (`defined, not heard`). A name comes from
`/etc/dnnodes`, then the router, then the node itself. A name only the node
itself gives is shown here, but a command cannot use it until it is defined.

### loop
`loop [node] NAME [count N] [length N]`
Loop test another node through its MIRROR: send `count` messages (default 1)
of `length` bytes (default 40, at most 1023) and check that each comes back
unchanged. If the other node takes less, the length is cut down to fit, and
`loop` says so. It reports the average round trip, or why the connection
failed (unknown node, unreachable, timed out, and so on).

    loop cppnod count 10 length 300

![DECnet commands](images/decnet.png)

### Remote files

These use the other node's file server (FAL, object 17) through DAP, as
VMS's `DIRECTORY`, `TYPE` and `COPY` do. A remote file is written
`NODE::file`, or `NODE"user password"::file` where the node wants an
account. Quote it from the shell, which has its own ideas about `"`, `*`,
`[`, `]` and `;`. The file name is in the other system's own form:
`'VAXXY"me secret"::[ME]LOGIN.COM'` on VMS, `cppnod::sub/notes.txt` on a
Unix-like node. `-t` on any of them traces the DAP messages.

### dndir
`dndir 'NODE::[spec]'`
List remote files, with their size in blocks, date, owner and protection.
Without a spec, the default directory: `dndir cppnod::`.

### dntype
`dntype 'NODE::file'`
Write a remote file to standard output, as text.

### dncopy
    dncopy [-abv] 'NODE::files' local      # a wildcard goes into a directory
    dncopy [-abv] local... 'NODE::dest'    # several go into NODE::[DIR], NODE::dir/ or NODE::
Copy files from or to another node. `-a` copies as text, one record a line;
`-b` as bytes, exactly as stored. Without either, a file sent is text if it
looks like text, and a file received is text if its records imply line ends.
Binary files keep their exact length both ways. A remote name in capitals
becomes lower case here, without its version. `-v` names each file copied.

    dncopy 'cppnod::*.mar' /tmp
    dncopy -v report.txt 'VAXXY"me secret"::[ME]'

### dndel
`dndel 'NODE::spec'`
Delete remote files; wildcards as the other system allows them.

### dnrename
`dnrename 'NODE::file' newname`
Rename a remote file on its own node.

### sethost
`sethost [-t type] [-d tracefile] NODE`
Log in to another node, as VMS's `SET HOST` does, through its command
terminal (CTERM, object 42). The other node runs the session: this end reads
lines as it asks, with its prompt, echo and editing (DEL, ^U, ^W, ^R), and
shows what it writes. ^C, ^Y and ^O do what the other node has set up for
them. `-t` gives the terminal type to report (default VT100); `-d` writes
every CTERM message to a file in hex. **Ctrl-] q** ends the session from this
end; Ctrl-] twice sends a Ctrl-].

    sethost vaxxy

![A sethost session with the test program on a cppdecnet node](images/sethost.png)

### ctermd
`ctermd [-f]` *(root)*
Logins from other nodes: `SET HOST PDPOS` from VMS, `pnw-sethost PDPOS`
from PathNoWorks, `sethost` from another pdp11_os. Start it after `dnetd`:
`modload /lib/xu.mod && dnetd && netd && ctermd`. It listens on object 42
(CTERM), and gives each connection a pseudo terminal with a login, as
`telnetd` does. The terminal sends what is typed a character at a time,
and echo and line editing are done here, so it behaves as a terminal
attached to this system. Logging out returns the user to the other node.
`-f` stays in the foreground. A node that does not know this one by name
can use its address: `SET HOST 63.152`.

### fald
`fald [-f] [-d tracefile] [-g guest]` *(root)*
The file access listener (FAL, object 17), so other nodes can reach this one's
files: `DIRECTORY`, `TYPE`, `COPY`, `DELETE` and `RENAME` from VMS, the
`pnw-dir`/`pnw-copy` tools from PathNoWorks, and `dndir`, `dncopy` and `mount
'PDPOS::dir'` from another pdp11_os. Start it after `dnetd`. A connection
must give an account, `PDPOS"user password"::`, which is checked as `login`
checks it. VMS sends both in capitals, so the name is taken in lower case and
the password either as sent or in lower case. The connection then runs as
that user, from their home directory, so their own permissions apply. Without
an account it is refused, unless `-g` names an account to use.

Names may be Unix paths (`/tmp/a.txt`, or `notes/a.txt` from home) or VMS ones
(`[TMP]A.TXT;1` from `/`, `[.NOTES]` from home). A device and version are
ignored, names match in any case, and `*` and `%` are wildcards. A name
longer than 14 characters keeps its extension and is shortened before it, as
`dncopy` does. VMS gets names back in its own form (`[ETC]`, `MOTD.;1`,
`SUB.DIR;1`), since it parses them. Text files go as a record a line. Other
files go as 512-byte records with the exact size, so they come back byte for
byte. Files that come from VMS are made into Unix ones: variable-length and
VFC records become lines, and the disk blocks VMS COPY sends to a node it takes
for VMS are unpacked. VMS DIFFERENCES finds a VFC text file and an image
unchanged after a round trip. `-f` stays in the foreground and traces; `-d`
traces to a file.

    dndir 'PDPOS"guest guest"::/tmp/*'       # from another pdp11_os
    $ DIRECTORY PDPOS"guest guest"::[TMP]    ! from VMS

## The BBS

A bulletin board for several callers at once, over telnet, DECnet and serial lines, in the
manner of RemoteAccess or Synchronet: message areas, private mail, file areas, a chat room,
pages between nodes, and the games as doors. Callers have accounts of its own, not in
`/etc/passwd`, and never get a shell. The source is in `apps/bbs`.

It does nothing until root sets it up:

    bbsadm -i                       # asks for the sysop's name and password
    modload /lib/xu.mod && netd     # for telnet; or use config
    telnetd -b -u bbs -l /bin/bbs 2323

`bbsadm -i` adds the user `bbs` and makes `/bbs`, where everything is kept. The name `bbs`
then logs in **without a password**, wherever there is a login: a serial line, telnet to port
23, or DECnet's `SET HOST` with [`ctermd`](#ctermd) running. All that name gets is the BBS, which asks for its
own name and password. `user lock bbs` closes that way in and `user unlock bbs` opens it.
[`config`](#config) has a setting that starts the telnet service at boot.

There are 16 sockets in the whole system, so about 11 callers can be on over the network at
once. `SET HOST` has no file transfer: DECnet callers can list files and view text ones.

### bbs
`bbs`
The caller's side. Menus are single keys; `?` shows the menu again. It asks the terminal its
size, and uses colour if it gets an answer.

Messages are written a line at a time, long lines being wrapped. On a line of its own, `/s`
saves, `/a` abandons, `/l` lists, `/e 3` edits line 3, `/d 3` deletes it, `/i 3` inserts before
it, `/q` quotes the message being answered, and `/h` is help. In the chat room `/w` is who is on
and `/q` leaves.

Files go by ZMODEM, XMODEM, XMODEM-1K and YMODEM, and downloads also by YMODEM-g, the fastest,
for connections that lose nothing. ZMODEM streams too, but goes back to where something broke; a
download starts the caller's program by itself, as most terminal programs watch for it. ZMODEM
here uses only 16-bit CRCs. `telnetd` needs `-b` for uploads.

### bbsadm
`bbsadm` *(root, or a sysop from the BBS)*, `bbsadm -i` *(root)*, `bbsadm -m` *(root)*, `bbsadm -a` *(root)*
The sysop's program. With no option it is full screen: Tab, left and right or `1` to `8` change
the page, up and down pick a line, the bottom line lists the keys, `q` quits. Callers of level 200
and up have it at `S` in the main menu.

| | |
|---|---|
| Nodes | who is on and doing what, as it changes; page a caller, call them to the chat room, disconnect them |
| Users | levels, minutes a day, passwords; lock, delete |
| Messages | areas, the levels to read and write them, how many messages they keep; read and delete |
| Files | areas and where they sit in the tree, and the files in them; approve uploads |
| Doors | programs callers may run, their level and time limit |
| Texts | the menus, the welcome and up to five bulletins, in `edit` |
| Settings | the name, new callers, time and idle limits, room to keep on the disk, wrong passwords that lock a name |
| Log | the latest calls, and the day's totals |

**Wrong passwords** lock a name: five of them, over any number of calls, or as many as "Wrong passwords
to lock" in Settings says (0: never). The right password starts the count again. A locked name has an
`L` after its level in Users, where `L` opens it, as does a new password from `P`. A caller who is on
at the time is not cut off. If it is the sysop's own name, run `bbsadm` as root.

A file area is a directory, anywhere on the system that the user `bbs` may read: `S` in its list adds
the files that are there, so a disk of files can be mounted and offered.

Uploads are taken where `bbs` may also write in the area's directory. They wait in a **holding
directory**, `/bbs/hold/NN` for area NN, and are marked `*` in the sysop's list; callers do not see
them. `Y` moves one to the area's directory and into the list, and `D` deletes it. A sysop's own
uploads go straight in. There must be room for them on the disk with `/bbs`.

The file areas form a **tree**: each has an *Under* number, the area it sits in (0: the top), set
when the sysop adds or edits it, so `Pdp11` can hold `Games` and `Utilities`, and `Games` more.
`A` on the Files page asks whether to add a **category**, a heading that holds other areas and has
no files of its own, or a **directory** of files. A category has a *base path*; what is added under
it starts from that path plus its own name, which the sysop may change. Callers see the areas at the top, with `N more` beside the ones that have others in them;
choosing one of those opens it, where `F` is its own files, `U` goes up and Enter leaves; `A` in
the file menu walks the tree from where the caller is. An area is both a folder and a place for
files. Up to 60 areas.

A **`FILE_ID.DIZ`** in an area's directory describes the area: its text, 10 lines at most, is shown
above the list. Those inside archives are not looked for.

Mail has an **address book**, `B` in the mail menu, kept in an ndbm data base (`/bbs/book.dir` and
`.pag`): an alias is a short word for one name or a list of them, like `crew` for `ann,bob,carl`.
Each caller has their own. At `To:` in `W` give a name, an alias, or several with commas; each person gets
a copy, once, up to 20.

A **`FILES.BBS`** there, as on shareware CD-ROMs, describes the files: `S` takes the description of
each file in the list that has none. A line is a file's name and its description; lines starting
with a blank, `|` or `+` go on from it. A count of downloads in brackets, or a size and a date,
before the description are left out. What is longer than the list's last column is shown below the
file, up to 8 lines. `Enter` on a file puts your own words in its place; to have it from
`FILES.BBS` again, make them empty and press `S`.

Where a `FILES.BBS` is, it is the list: `S` adds the files it names (and no others), and callers see
them in its order. Without one, `S` adds every file in the directory.

A file's name may be up to **63 characters**, of letters, digits and `. _ - + # ~ = , @ ( )`, on a disk
that keeps them: an NFS, FTP or ext mount, say, where a library with its long names can be offered
as it is. This system's own disk keeps 14, and cuts a longer name short, so an upload to a directory
there is refused if its name is longer than that and asks for another. A name over 14 characters has
a line of the list to itself, with its size, date and description under it.

Neither file is listed itself, and callers cannot upload them.

In the texts `|00` to `|15` set the colour. These codes are filled in, in the texts and in the pictures:

| Code | Is |
|---|---|
| `@BBS@`, `@SYSOP@` | the BBS's name, and its sysop |
| `@USER@`, `@LEVEL@` | the caller's name and level (`caller` and `0` before they have logged in) |
| `@CALLS@`, `@POSTS@`, `@UPS@`, `@DOWNS@`, `@LAST@` | the caller's calls, messages, uploads, downloads, and last call |
| `@NODE@`, `@ONLINE@`, `@USERS@` | this node's number, callers on now, callers on the BBS |
| `@DATE@`, `@TIME@`, `@LEFT@` | now, the time of day, and the minutes the caller has left |

`@USER:20@` is cut or padded to 20 characters, so that a picture's frame stays square.

Terminals that know ANSI also get **pictures**, in colour: the welcome, the goodbye and a heading for
each menu. To put in your own, save one from any ANSI editor as `/bbs/text/welcome.ans`, or `main`,
`messages`, `mail`, `files`, `goodbye`, `newuser` or `bulletin1` to `bulletin5`; it takes the place
of the line `@PICTURE@` in the text of that name, and of what is above that line. The BBS finds out
what characters the terminal has and translates the picture, for SyncTERM and UTF-8 terminals alike.
Other terminals get the text alone.

**Doors run as the user `bbs`**, which can read and write everything in `/bbs`. Offer games, never
a shell, an editor, or a program that can start one or open any file.

`-m` is the upkeep, for [`cron`](#cron): it deletes the oldest messages past each area's number, shortens
the log, and clears what broken uploads left.

    30 4 * * * root bbsadm -m

`-i` can be run again: it puts back what is missing and changes nothing else.

`-a` makes file areas from a list on the standard input, for a library that is already in directories:
`bbsadm -a < areas`. One area to a line, with `|` between the parts (lines starting with `#` are left out):

    C | Games     | DECUS library | /mnt/lib/games | 0
    D | Adventure | Games         | /mnt/lib/games/advent | 0 | 200

The kind is `C` for a category and `D` for a directory of files; then the name, the category it is
under (one made on an earlier line; blank: the top), the path, the level to see, and for a directory the
level to upload (default 200, the sysops). A directory is read for its files and any `FILES.BBS` in it,
as `S` does on the sysop's files page. Running it again changes the areas of the same name and
adds only the files that are new.

### bbsxfer
`bbsxfer s x|1|y|g file...`, `bbsxfer r x|1|y base kb`
The file transfers, which `bbs` starts. It can also send a file from the shell: `bbsxfer s y file`.

## X programs

These draw in a window on another machine's screen. The X protocol goes over
DECnet to object `X$Xn` of the node, so run `dnetd` first. On a Linux
machine, [PathNoWorks](https://github.com/RichardPar/PathNoWorks)'s
`pnw-x11` takes those connections for the local X server:

    pnw-x11 serve --allow PDPOS        # on the machine with the screen

The router must know the node's name, or it must be in `/etc/dnnodes`. Anyone allowed in can read that screen
and keyboard, so allow only nodes you trust.

### xclock
`xclock [-d NODE::n]`
An analogue clock. The display is `-d`, or else `$DISPLAY`. It follows the
window's size; closing the window ends it.

    modload /lib/xu.mod && dnetd
    xclock -d PNW::0 &

![xclock, run on the PDP-11, in a window on Linux](images/xclock.png)

### xdesk
`xdesk [-d NODE::n]`
The desktop, 640 by 440: a clock, gauges for memory, the root disk and processor load, the
newest processes, who is logged in and the network addresses. The icons down
the side light up under the pointer: Terminal and Clock start `xterm` and
`xclock` on the same display, Files starts `xfilemanager`, and Halt halts the
system when clicked twice (Terminal and Halt for root). Close the window to end
it; programs it started carry on.

    xdesk -d PNW::0 &

![The desktop](images/xdesk.png)

### xfilemanager
`xfilemanager [-d NODE::n] [directory]`
Files in a window. Click to select; double-click to open: a directory is
entered, a file opens in `xviewer`. The buttons are Up, Home, View, Edit
(`xedit`), New folder, Rename (files only) and Delete, which asks for a second
click and removes only files and empty directories. Rename never replaces a
file that is there. The wheel and scroll bar scroll; keys are the arrows, Page
Up/Down, Home, End, Return, Backspace (up) and Delete. Up to 400 names of a
directory are shown.

![xfilemanager](images/xfilemanager.png)

### xviewer
`xviewer [-d NODE::n] file`
Read a file of any size: as text, or in hex if it is not text. `/` or Find
searches text and `n` goes to the next; `h` or Hex changes between the two; the
arrows move up, down and sideways; `q` or Close ends it.

![xviewer showing a program in hex](images/xviewer.png)

### xedit
`xedit [-d NODE::n] [file]`
A text editor. Click to place the cursor. ^S saves, ^F finds and ^G finds
again, ^K cuts a line (again to take more), ^V or ^U pastes, ^Q quits; there
are buttons too. Quitting or closing the window with changes unsaved asks a
second time. It takes whole text files of up to 30,000 bytes and refuses
others, so that saving cannot spoil them. There is no undo.

![xedit](images/xedit.png)

### xfract
`xfract [-d NODE::n] [-f | -i] [-j]`
`xfract -c [-f | -i] [-j] [passes]`

Mandelbrot and Julia sets, with or without an FPU. If the kernel found an
FP11 it computes in double precision (`-f`); otherwise, or with `-i`, in
fixed point using the integer multiply. `-j` starts with a Julia set.

    xfract -d PNW::0 &

Left button zooms in, right zooms out, middle centres. Keys: `j` Julia set
of the centre (again for Mandelbrot), `f` change arithmetic (only with an
FP11), `+` `-` iteration limit, `r` start again, `q` quit. Fixed point stops
at 4096 times; double goes much further. `-c` needs no display: it prints a
sum over a small picture and the time taken.

![xfract](images/xfract.png)

### xterm *(root)*
`xterm [-d NODE::n] [-fn font] [-e program arg...]`
A shell in a window, or with `-e` the program given: an 80 by 24 VT100, enough of one for the shell, `edit`
and `more`. The shell is `$SHELL`. Typing, the arrows, Home, End, Page
Up/Down and Ctrl keys work. The font is a fixed-width X server font, `9x15`
unless `-fn` says otherwise. Closing the window hangs the shell up; the
shell's exit closes the window. The window cannot be resized, and there is no
scrollback, mouse or copy and paste. Only root may run it, because only root
may open a pseudo-terminal.

    xterm -d PNW::0 &

![A shell in xterm](images/xterm.png)

### basic
`basic [-s] [file]`

A BASIC in the style of BASIC-PLUS, the BASIC of DEC's RSTS/E on the PDP-11,
meant to run RSTS/E programs as they are listed. It is written for this system: it
is not DEC's code and does not run every BASIC-PLUS program (see the end of this
section for what is missing). `/lib/basic/plus.bas` checks the BASIC-PLUS words and
forms. With a file, it runs it and exits; without, it takes
commands at `Ready`. A line with a number is added to the program (a number
alone deletes that line); any other line runs at once.

A short session (what you type follows the `Ready` lines; a line with a number is kept, any
other line runs at once):

    $ basic
    Ready
    10 FOR I% = 1% TO 5%
    20 PRINT I%, I%*I% IF I% <> 3%
    30 NEXT I%
    RUN
     1             1
     2             4
     4             16
     5             25
    Ready
    SAVE squares

A program may also be a file started as a command, or run with `basic file`.

It uses the FP11 if the kernel found one and software otherwise, with the same
results; `-s` forces software. Examples are in `/lib/basic`:

    basic /lib/basic/mandel.bas

Games for it, written for this system: `hamurabi` (rule a city for ten years),
`lander` (land a module on the moon), `bagels` (find a three digit number),
`nim` (against a computer that plays well) and `trek` (clear a sector of
Klingons), for example `basic /lib/basic/lander.bas`.

**Commands:** `RUN [file]`, `LIST [10-50]`, `DELETE 10-50`, `NEW`,
`OLD file`, `SAVE [file]`, `REPLACE [file]`, `CONT`, `BYE`; `RUNNH` and `LISTNH` (BASIC-PLUS
prints a header before `RUN` and `LIST`; this does not, so they are the same) and `SCRATCH`
(`NEW`). `.bas` is added
to a file name with no dot. Ctrl-C stops a program.

**Statements:** `LET`, `PRINT` (`,` `;` `TAB()`), `PRINT USING`, `INPUT`,
`INPUT LINE`, `IF`/`THEN`/`ELSE`, `FOR`/`NEXT` (`TO`/`STEP`, or
`WHILE`/`UNTIL`), `WHILE`/`UNTIL`/`NEXT`, `GOTO`, `GOSUB`/`RETURN`,
`ON x GOTO`/`GOSUB`, `DIM`, `READ`/`DATA`/`RESTORE`, `DEF FN`, `RANDOMIZE`,
`STOP`, `END`, `ON ERROR GOTO`/`RESUME`, `REM` and `!`. Statements on a line
are separated by `\` or `:`, and may have the modifiers `IF`, `UNLESS`,
`WHILE`, `UNTIL` and `FOR`: `PRINT I*I FOR I=1 TO 10`.

**BASIC-PLUS forms:** `GO TO`, `GO SUB` and `GO BACK` in two words; `><` for `<>`,
`=<` for `<=`, `=>` for `>=`; `EQV` and `IMP` as well as `AND`, `OR` and `XOR`; a line ending
in `&` goes on in the next line of the file, which has no number; `REMARK` and any other word
that begins with `REM` at the start of a statement is a remark; `ON ERROR GO BACK` (with no
caller to go back to, it is `ON ERROR GOTO 0`). `LINPUT` is `INPUT LINE`.
`KILL "name"`, `NAME "old" AS "new"`, `SLEEP n` and `CHAIN "file"` (the program in that file
runs in place of this one; `LINE n` is ignored and no variables are passed, so `COMMON` does
nothing). `CHANGE A$ TO X%` puts the characters of `A$` in `X%(1)`, `X%(2)`... and their
number in `X%(0)`; `CHANGE X% TO A$` is the other way. `EXTEND`, `MARGIN`, `COMMON` and `MAP`
are accepted and do nothing, as are the options of `OPEN` other than `RECORDSIZE` (`ACCESS`,
`MODE`, `ALLOW`...). A file name may begin with a device (`DK1:`) and a `[project,programmer]`,
which are dropped.

**Functions of more than one line** run from `DEF FNA(X)` to `FNEND`; assign
the result to the function's name, and `FNEXIT` returns early. An error inside
one is retried by `RESUME` from the statement that called it.

**Files:** `OPEN "name" FOR INPUT|OUTPUT AS FILE #n`, `PRINT #n,`,
`INPUT #n,`, `INPUT LINE #n,`, `CLOSE #n` (n from 1 to 8).

**Records:** `OPEN "name" AS FILE #n, RECORDSIZE 64` (512 if not given),
`FIELD #n, 10 AS A$, 2 AS B$`, `LSET`, `RSET`, `GET #n, RECORD r`, `PUT #n`;
without `RECORD` they take the next. `CVT%$ CVT$% CVTF$ CVT$F` put numbers in
strings. `PUT` builds the record from the fielded variables' values.

**Matrices** use rows and columns from 1: `MAT READ`, `MAT PRINT A;` (or `,`),
`MAT INPUT` (`&` ends a line that goes on; `NUM` and `NUM2` say how much came),
`MAT B = A`, `A + B`, `A - B`, `A * B`, `(k) * A`, `ZER`, `CON`, `IDN`,
`TRN(A)`, `INV(A)` (then `DET`).

**PRINT USING** fields: `###.##`, commas, `**` and `$$`, `^^^^`, a trailing
`-`; `!`, `\   \`, and `'LLL` `'RRR` `'CCC` `'E` for strings. Numbers show at
most 6 significant digits; one too big for its field is marked `%`.

**Functions:** `ABS INT FIX SGN SQR SIN COS TAN ATN EXP LOG LOG10 RND PI`,
`LEN LEFT$ RIGHT$ MID$ SEG$ INSTR CHR$ ASCII STR$ NUM$ NUM1$ VAL SPACE$ STRING$ EDIT$`,
`ERR ERL ERT$ DATE$ TIME$ TIME RAD$ SWAP% POS CCPOS BUFSIZ SYS`. `LEFT`, `RIGHT`, `MID`,
`SEG`, `SPACE`, `CHR`, `STR`, `NUM1`, `EDIT` and `ASC` may leave out the `$`.
`EDIT$(a$, n)` applies the bits of `n` that BASIC-PLUS has (1 to 128: parity, spaces and
tabs, control characters, leading and trailing spaces, runs of spaces, upper case, `[` `]`
to `(` `)`); not 256. `DATE$(0%)` is `10-DEC-26` and `TIME$(0%)` `8:32 AM` (UTC); `TIME(0%)`
is the seconds since midnight and `TIME(n)` for other `n` is 0. `ERT$(n)` gives the text of
error `n` of BASIC-PLUS's list. `SYS` returns an empty string whatever it is asked, so
programs that use it only to set the terminal go on; ones that need its answers do not work.

**Numbers** are 32 bits, about 7 digits, printed to 6. Names ending `%` are
16-bit integers (`7%/2%` is 3) and `$` strings.

**Scripts:** a program that begins `#!/bin/basic` and is executable runs as a
command. (`SAVE` does not keep the `#!` line.)

**Different from BASIC-PLUS:** it is a subset; there are no virtual arrays (`DIM #1%`),
real `SYS` calls, `PEEK`, `IF END #n`, `MAT` of strings beyond `READ`, `PRINT` and `INPUT`,
or 64-bit numbers (all floating point is the 32-bit F format), and words must be separated
by spaces (`FORI%=1%` is not understood). A loop
with `FOR ... TO` may have its `NEXT` anywhere, but one that runs no times
needs the `NEXT` below the `FOR`.

## Compiling C

The images carry a C compiler, from 2.11BSD, with our own assembler and
linker. It compiles old (K&R) C: no prototypes.

    $ cat hello.c
    main()
    {
            printf("hello\n");
            return 0;
    }
    $ cc hello.c
    $ ./a.out
    hello

- `cc [-o out] [-c] [-S] [-E] [-O] [-v] [-Dname] [-Uname] [-Idir] file ... [-lname]`:
  `.c`, `.s`, `.o` and `.a` files; `-O` runs the optimiser; `-lname` links
  `/lib/libname.a`.
- Examples are in `/usr/examples`; `check.c` there checks the compiler.
- `as [-o file.o] file.s`, `ld [-o a.out] file.o ... lib.a ...`
- A program of more than 64 KB of code needs no more from you than its files:
  `cc -o big *.o` (or `ld -A`) links the text as one and, if it comes to over
  64 KB, divides it into overlays itself. The libraries and the first
  object (`crt0`) stay in the base; the other object files, which are never
  divided, are packed in the order given into as few overlays as will do,
  each as big as the room above the base allows (so a single source file
  of more than about 48 KB of code must be split). A program that fits is
  linked as ever. `cc` takes up to 250 files, and `ld` links an object of
  any size a block at a time. Calls between overlays cost a system call's
  time, so name files that call each other often next to each other.
- Or place the overlays yourself, which turns that off: `cc -o big main.c -Z
  c.c -Y more.c` (or `ld ... -Z ... -Y ...`). The files after each `-Z` are
  an overlay, up to 15, which take turns at the same addresses; `-Y` goes
  back to the base, where libraries always go. The base and the biggest
  overlay must fit in 64 KB together, from page boundaries (8 KB). A call
  into another overlay goes through a stub that maps it, about a system
  call's time; calls within an overlay or into the base cost nothing more.
  Put functions that call each other often in the same overlay, and
  little-used ones elsewhere. A `static` function of an overlay must not be
  called through a pointer from outside it; the address of a global one, taken
  anywhere, is its stub, so tables of them work. At most 64 calls from one
  overlay into another may be under way at once. Examples:
  `/usr/examples/ovmain.c`, `ova.c`, `ovb.c`.
- `yacc [-d] file.y`
- `make [-f file] [-eiknpqrst] [macro=value ...] [target ...]`: 2.11BSD's make,
  on `makefile` or `Makefile`. Macros, `$@ $* $< $?`, suffix rules (`make -p`
  shows the built in ones: `.c.o`, `.y.c`, `.s.o`, `.c.out`), `.SUFFIXES`,
  `.IGNORE`, `.SILENT`, `.PRECIOUS`, `.DEFAULT`, `::` rules, `*` and `?` in
  dependencies, `VPATH`, `-` and `@` before a command, and `$(MAKE)`. It has
  no `include`, `ifdef`, `:=`, `+=` or `%` rules: those are GNU's and
  4.4BSD's. Commands go to `sh -c`, which does not stop at the first one
  of a line that fails. No `lib(member)` names: there is no `ar`.
  Example: `cp /usr/examples/make/* . && make`; `lib/bsdmake/README`.
- Headers are in `/usr/include`: stdio, stdlib, string, ctype, setjmp,
  signal, errno, fcntl, unistd, and the sockets' (`sock.c` in the examples).
- `ndbm.h`: 2.11BSD's hashed key data base, in the C library:
  `dbm_open`, `dbm_store`, `dbm_fetch`, `dbm_delete`, `dbm_firstkey` and
  `dbm_nextkey`, on a `name.dir` and `name.pag` laid out as 2.11BSD's.
  `dbm.h` has the old calls, one data base at a time (`dbminit`, `fetch`,
  `store`), linked with `-ldbm`. See `ndbm(3)` in the manual; `dbm.c` in
  the examples uses both: `cc -o dbm /usr/examples/dbm.c -ldbm`.
- `printf` cannot print floating point, and floating-point programs need an
  FPU. Other limits: `lib/bsdcc/README`.

## Pascal

Berkeley Pascal, from 2.11BSD, is a package: `pkg install pascal`. It is
not on the disk images. The compiler, `pi`, makes p-code, which `px`, an
interpreter, runs.

    $ cat hello.p
    program hello(output);
    begin
        writeln('Hello')
    end.
    $ pix hello.p
    Execution begins...
    Hello
    Execution terminated
    1 statement executed in 0.01 seconds cpu time

- `pix [options] file.p [args]`: `pi`, then `px` on what it made.
- `pi [-blnpstuw] [-i file ...] file.p`: compiles to `obj` in the current
  directory (`pi` alone says how). Errors are listed with the line, and no
  program is made. `-l` lists the program, `-p` leaves out the run-time
  counts and the "statements executed" line, `-t` the run-time checks, `-w`
  the warnings, `-b` buffers the program's output, `-s` is standard Pascal
  only.
- `obj` can be run by its name, `./obj args`: it is a small program that
  starts `px` on its own file, so it must be run by a path that names it
  (not found through `PATH`). `px obj args` does the same.
- `integer` is 32 bits. Sets, records, variants, pointers, files, `case`,
  nested procedures, `argv(n)`, `clock`, `date` and `time` are as
  Berkeley's. The language and `pi`'s options are in the 2.11BSD *Berkeley
  Pascal User's Manual*; it is not Pascal-2 or any RSX Pascal: the output is
  p-code for `px`, not for another system.
- Reals need an FPU: `px` uses the FP11 for them, and `sin`, `cos`, `exp`,
  `ln`, `sqrt` and `arctan` are done by our own routines. On a machine
  without one, a program that uses a real stops with `Real arithmetic needs
  an FPU`; all the integer programs run, `div` and `mod` too.
- Examples are in `/usr/examples/pascal`. A run-time error says where it
  happened. The sources and the changes made to them are in
  `lib/bsdpascal` and its `README`.

## HTTPS and TLS

TLS 1.2 for the client side, from BearSSL, is a package: `pkg install bearssl`. It is not on the disk
images.

    $ tget https://example.org/
    $ tget -c /tmp/my-ca.pem -s intranet.example https://10.0.0.5:8443/status

- `tget [-k] [-c cafile] [-s name] [-i] https://host[:port]/path`: fetch a page to standard output, without
  its headers (`-i` keeps them). The certificate must lead to one of the CAs in `/etc/ssl/ca.pem` (or
  `-c`'s file) and be for the host's name (or `-s`'s), and the clock must be right (`ntpdate`). `-k`
  believes any certificate, which is no protection. `tlsd` keeps every CA of the
  file in memory: keep it to the CAs you use.
- `#include <tls.h>` and `cc prog.c -ltls`: `tls_open(fd, "name", 0)` on a connected socket, then
  `tls_read` and `tls_write` plain text; `tls_close`. Old C will do. The work is done by a process of its
  own, `/bin/tlsd`, because BearSSL and the socket library do not fit in 64 KB together.
- `tlskat` checks the cipher code against known answers.
- `tlsd` is linked in two overlays (see `cc -Z`), which is how it holds both
  ciphers (ChaCha20-Poly1305 and AES-128-GCM) and SHA-384.
- ECDHE with ChaCha20-Poly1305 or AES-128-GCM, RSA or ECDSA certificates; no TLS 1.3, no client certificates. The
  random numbers come from `/dev/urandom` (see [seed](#seed)): `lib/bearssl/README` says what that is good for.

## Games

Written for this system (more, in BASIC, are under `basic`). All but `wump` draw on a VT100-style terminal (the
console, a serial line or a telnet window) and need no FPU.

| Command | Game |
|---|---|
| `snake` | eat, grow, don't hit the wall or yourself; arrows or `wasd` |
| `g2048` | slide tiles, merge equal ones, reach 2048; arrows or `wasd`, `r` restarts |
| `life` | Conway's Life on a 60 x 20 board; space runs/pauses, `s` steps, `r` random, `g` glider, `c` clear, `+` `-` speed |
| `blackjack` | beat the dealer; `h` hit, `s` stand, `d` double down, you start with $200 |
| `hangman` | guess the word; Esc quits |
| `wump` | Hunt the Wumpus, after Gregory Yob's 1973 game; `m <cave>`, `s`, `q` |

`q` quits (or Ctrl-C) in the screen games.

### pet
    pet                                    # who is about, and how they are
    pet adopt name [kind]                  # an egg of your own: blorb snerk quill mossle
    pet look name                          # a good look, and its diary
    pet feed name [crumb|berry|soup|cake]
    pet play name, pet pat name
    pet teach name word                    # it says the words it knows
    pet note name [-to user] text          # it carries a note to someone
    pet call name                          # it comes to your terminal
    pet welcome, pet shoo                  # let the pets visit your terminal, or not
    pet release name                       # (its owner, or root) back to the wild
Talking pets that everyone on the machine shares. Each user may adopt one; it
starts as an egg, which hatches after five minutes, then grows from baby to
young (two hours), grown (a day) and elder (a week). Pets get hungry, glum
and sleepy whether anyone runs `pet` or not: feed them, play with them, and
let them sleep. One left starving for six hours wanders off into the wild,
and comes back for food (`pet feed`).

A pet says the words it has been taught, a baby stammering them ("he-hello"),
an older one in strings of them. Once a minute `cron` runs `pet tick`, and
an awake pet may wander onto the terminal of someone logged in who has typed
`pet welcome`, at most once in ten minutes each, stay a few minutes and go.
It says something, gives over the note it carries if it is for that user (or
for anyone, but not back to its writer), and may pick up a word from it.
`pet look` shows its diary. A note is 60 printable characters; names and
words are letters, up to 12.

The pets live in `/lib/pets` (an [ndbm](#compiling-c) data base), which
belongs to uid 7; `pet` is set-user-ID to it, so only `pet` changes them. An
`/etc/crontab` kept by `make upgrade` from before needs the line
`* * * * * root /bin/pet tick`.

## Test programs

`stress` exercises the kernel (fork, pipes, files, memory, faults) for the
test suite; `stress files` has five processes hold about 145 files open at
once, `stress inodes` fills the inode table, `stress dnet` sends bursts over
DECnet links from this node to itself (`dnetd` must be running), and `stress big [dir]` makes a file of the
greatest size, mostly holes, in `/tmp` or `dir`. `cctest` checks the compiler for the code-generation bugs that
`tools/patches/` fixes; its output must match the host build's. `ovtest` is
113 KB of code in three overlays (`tests/ov`): it calls between them, through
pointers, with `longjmp` and while signals arrive, and must print what the
host's build of it prints.

`serseq send|recv line count [delay]` tests a serial line for lost characters.
`send` writes `count` bytes running 1, 2, ... 255, 0, 1; `recv` reads them and
reports what is missing, where, and how the reading went in time. Start `recv`
first. `delay` makes it wait that many seconds before reading.
`tools/serseq-linux.c` is the program for a Linux machine at the other end;
there the optional fourth argument is the speed, as in
`serseq send /dev/ttyS1 10000 19200`.
