# The BBS

`bbs` is the caller's program, one process for each caller; `bbsadm` is the sysop's; `bbsxfer`
does XMODEM, YMODEM and ZMODEM. How to set it up and use it: `docs/commands.md`, "The BBS".

![The welcome](../../docs/images/bbs-welcome.png)

## Starting it

First, once, as root: `bbsadm -i`. It asks for the sysop's name and password, adds the user `bbs`
and makes `/bbs`.

**From the command line**, as root:

    modload /lib/xu.mod && netd             # Q-bus: /lib/xq.mod; skip if netd runs
    telnetd -b -u bbs -l /bin/bbs 2323      # callers: telnet to port 2323
    dnetd && ctermd                         # for SET HOST; after modload, see /etc/decnet

`telnetd` goes into the background and serves the BBS until the next shutdown; `kill` it to stop.
It can be started on another port, or alongside the ordinary `telnetd` on port 23. To try the BBS
on the terminal you are at, `su bbs` from root, or log in as `bbs` on any line. Do not run
`/bin/bbs` from root's shell: what it writes in `/bbs` is then root's, and callers can no longer
change it.

**At boot**: run `config` and on its TCP/IP page set the Ethernet driver, `netd` on and
`BBS (port 2323)` on, then `s`. It puts the line in `/etc/rc`:

    # --- config
    modload /lib/xu.mod && netd && telnetd -b -u bbs -l /bin/bbs 2323
    # --- config

It refuses the setting until `bbsadm -i` has been run. Serial lines need nothing more: set the
line to `getty` on the Serial lines page and callers log in as `bbs`. For DECnet, set `dnetd` on
the DECnet page and add `ctermd` to `/etc/rc` yourself, below the block. Add the upkeep to
`/etc/crontab` too:

    30 4 * * * root bbsadm -m

## What callers see

| | |
|---|---|
| ![The main menu](../../docs/images/bbs-main.png) | ![The message menu](../../docs/images/bbs-messages.png) |
| The main menu | Message areas |
| ![Reading a message](../../docs/images/bbs-read.png) | ![The file menu and a list](../../docs/images/bbs-files.png) |
| Reading a message | File areas, with downloads and uploads |
| ![The chat room](../../docs/images/bbs-chat.png) | ![The goodbye](../../docs/images/bbs-goodbye.png) |
| The chat room, with two callers in it | Goodbye |

## What the sysop sees

`bbsadm`, from the console or from the BBS's main menu:

| | |
|---|---|
| ![Who is on](../../docs/images/bbs-nodes.png) | ![The users](../../docs/images/bbs-users.png) |
| Who is on and what they are doing | The users, their levels and calls |
| ![The doors](../../docs/images/bbs-doors.png) | ![The settings](../../docs/images/bbs-settings.png) |
| The doors, with levels and time limits | The settings |

The pictures are of the BBS running in simh, as a terminal with the PC's characters shows it.
`python3 tools/screenshots.py SIMH bbs` takes them again.

## The source

| File | |
|---|---|
| `bbs.h` | the records on the disk, and what the programs share |
| `store.c` | locks, records, users, messages, nodes, files |
| `term.c` | keys, lines of input, colour, text a screenful at a time |
| `bbs.c` | login, the node's record, time limits, doors, the main menu |
| `msg.c`, `files.c`, `chat.c` | messages and mail, file areas, the chat room |
| `bbsadm.c`, `bbsadm.h` | the sysop's screen: the pages, the menu bar, the keys; built with `libtui` (`docs/tui.md`) |
| `adpages.c`, `adfiles.c`, `adsetup.c` | what `bbsadm` does for each page, for the file areas, and `-i` and `-m`: overlays, so that the program has room to grow |
| `art/mkart.py` | draws the pictures, `data/*.ans` |
| `data/` | the texts as shipped, in `/lib/bbs`; the sysop's own are in `/bbs/text` |

## Pictures

A `.ans` file beside a text of the same name is shown to terminals that know ANSI: where the text
has a line `@PICTURE@`, the picture is put in, and what is above that line is left out. Others get
the text above it instead. The files are as ANSI editors save them, in the PC's character set
(CP437), and at most 79 columns wide, with a new line at the end of each. One may begin by
clearing the screen (`ESC [2J ESC [H`), as TheDraw's and Moebius's often do, or move the cursor
about; the pager counts lines from where the cursor is left. `detect()` in `term.c`
finds out when a caller connects whether the terminal has UTF-8 (the picture is translated), the
PC's characters, as SyncTERM has (sent as it is), or neither, as on DEC terminals (no picture,
unless it says it has colour; then plain characters take the place of the blocks).

## How it works

The callers' processes share nothing but the files in `/bbs`. The system has no file locks or
shared memory, so:

- A **lock** is `lock/NAME`, made with `link()` from a file holding the owner's pid. It is held for
  a few file operations and never while waiting for a person. One whose owner is dead is broken.
- **Records** have fixed sizes and are rewritten in place. A session re-reads its user's record
  before writing it and changes only what is its own; the level, limits and lock are the sysop's.
- **Messages:** `msg/NN.idx` has a header and one record for each message, in order of number;
  `msg/NN.tG` has the text. A purge writes both anew with the next G and then replaces the index,
  so a crash leaves the old pair or the new.
- **Files:** `files/NN.fl` has a 144-byte record for each file of area NN (a name of 63 characters),
  and `files/NN.ab` what FILES.BBS says of it at more length. (They were `NN.dat` and `NN.txt`, with
  names of 14, until 2026-12-24: `store.c` makes those over, once, and leaves `files/v2`.)
- **Uploads** arrive as `hold/upPID.K` and wait as `hold/NN/NAME` (a name over 14 characters, as
  `hold/NN/hHASH`, for this disk cuts them), with an entry in area NN's list
  that only the sysop sees. Approving one links or copies it to the area's directory.
- **Nodes:** `nodes.dat` has a record for each. Others set flags in it (disconnect, page, chat),
  which the node sees within a second, as it looks whenever it waits for a key. A node is free if
  its process is gone.

Anything a caller writes has its control characters removed before others see it. Output goes
through `out()`: colour codes count in its format, never in what `%s` brings in.

The test is `python3 tests/login.py SIMH --net --nat --bbs`.
