#!/usr/bin/env python3
"""Build the programmer's manual: doc/man/*.N are written by hand;
docs/commands.md is turned into the pages of sections 1 and 8.  The result is
one troff source (-man macros) with a cover, a table of contents and an index.

    tools/mkman.py OUT.tr [DATE]
"""
import glob, os, re, sys

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = sys.argv[1]
DATE = sys.argv[2] if len(sys.argv) > 2 else ''

# Commands that belong to the maintainer's section.
ADMIN = set('''cron mount umount mkfs fsck init getty login netd telnetd httpd ftpd dnetd nmld ctermd
fald bbsadm modload modunload lsmod ether ifconfig halt reboot user dnmount nfsmount ftpmount extmount
part resizefs pkg clusterd'''.split())
TITLES = {0: 'Introduction', 1: 'Commands', 2: 'System calls', 3: 'Library',
          4: 'Special files', 5: 'File formats', 6: 'Games', 8: 'System maintenance'}
GAMES = set('blackjack g2048 hangman life snake wump pet'.split())


def esc(s):
    return s.replace('\\', '\\e')


def inline(s):
    """Markdown inline text -> troff."""
    s = re.sub(r'!\[[^\]]*\]\([^)]*\)', '', s)
    s = re.sub(r'\[([^\]]+)\]\([^)]*\)', r'\1', s)
    out, parts = [], re.split(r'(`[^`]*`)', s)
    for p in parts:
        if p.startswith('`') and p.endswith('`') and len(p) > 1:
            out.append('\\fB' + esc(p[1:-1]).replace('-', '\\-') + '\\fP')
        else:
            p = esc(p)
            p = re.sub(r'\*\*(.+?)\*\*', r'\\fB\1\\fP', p)
            p = re.sub(r'(?<![\w*])\*([^*\s][^*]*?)\*(?![\w*])', r'\\fI\1\\fP', p)
            out.append(p)
    t = ''.join(out)
    t = t.replace('\u2014', '\\(em').replace('\u2013', '\\(en').replace('\u00a0', '\\ ')
    return t


def safe(line):
    """A text line must not start a request."""
    return '\\&' + line if line[:1] in ".'" else line


def table_rows(lines):
    rows = []
    for l in lines:
        cells = [c.strip() for c in l.strip().strip('|').split('|')]
        if all(re.fullmatch(r':?-+:?', c) or not c for c in cells) and any(cells):
            continue
        rows.append(cells)
    if rows and not any(rows[0]):
        rows = rows[1:]
    return rows


SYN = re.compile(r'^(`[^`]+`(\s*\*\([^)]*\)\*)?(, | or |,| )?)+$')


def convert(body):
    """The body of a page (list of lines) -> (synopsis lines, troff lines)."""
    syn, out = [], []
    i, n = 0, len(body)
    while i < n and not body[i].strip():
        i += 1
    # leading synopsis: lines made only of code spans
    while i < n and body[i].startswith('`') and SYN.match(body[i].strip()):
        syn.append(inline(body[i].strip()))
        i += 1
    para = []

    def flush():
        if para:
            out.append('.PP')
            out.extend(safe(inline(x)) for x in para)
            para.clear()
    first_code = not syn
    while i < n:
        l = body[i]
        if not l.strip():
            flush()
            i += 1
        elif l.startswith('    ') or (l.startswith('\t')):
            flush()
            block = []
            while i < n and (not body[i].strip() or body[i].startswith('    ')):
                block.append(body[i])
                i += 1
            while block and not block[-1].strip():
                block.pop()
            if first_code and not out and not syn:
                syn_block = [b[4:] for b in block]
                syn = ['.nf'] + [safe('\\fB' + esc(b).replace('-', '\\-') + '\\fP') for b in syn_block] + ['.fi']
                syn = ['@raw'] + syn
                first_code = False
                continue
            out += ['.PP', '.RS', '.nf']
            for b in block:
                b = b[4:] if b.startswith('    ') else b
                out.append(safe(esc(b).replace('-', '\\-')))
            out += ['.fi', '.RE']
        elif l.startswith('|'):
            flush()
            tab = []
            while i < n and body[i].startswith('|'):
                tab.append(body[i])
                i += 1
            for cells in table_rows(tab):
                first, rest = cells[0], [c for c in cells[1:] if c]
                if first and rest:
                    out += ['.TP 12', safe(inline(first)), safe(inline(' \u2014 '.join(rest)))]
                elif first:
                    out += ['.TP 12', safe(inline(first))]
                elif rest:
                    out += ['.IP', safe(inline(' '.join(rest)))]
        elif re.match(r'^- ', l):
            flush()
            item = [l[2:]]
            i += 1
            while i < n and body[i].strip() and body[i].startswith('  ') and not body[i].startswith('    '):
                item.append(body[i].strip())
                i += 1
            out += ['.IP \\(bu 3', safe(inline(' '.join(item)))]
        elif re.match(r'^!\[', l):
            i += 1
        else:
            para.append(l.strip())
            i += 1
    flush()
    return syn, out


def firstsentence(lines):
    txt = ' '.join(x.strip() for x in lines if x.strip() and not x.startswith(('|', '    ', '-', '!')))
    txt = re.sub(r'`([^`]*)`', r'\1', txt)
    txt = re.sub(r'\[([^\]]+)\]\([^)]*\)', r'\1', txt)
    m = re.match(r'(.+?[.:])(\s|$)', txt)
    s = (m.group(1) if m else txt).strip().rstrip('.:')
    if SYN.match(s) or not s:
        return ''
    return s[0].lower() + s[1:]


pages = []   # (section, name, names, desc, troff lines)


def page(section, names, desc, syn, text):
    name = names[0]
    L = ['.TH %s %s "%s" "PDP-11 OS"' % (name.upper().replace('-', '\\-'), section, DATE),
         '.SH NAME',
         ', '.join(n.replace('-', '\\-') for n in names) + ' \\- ' + esc(desc)]
    if syn:
        L.append('.SH SYNOPSIS')
        if syn[0] == '@raw':
            L += syn[1:]
        else:
            L.append('.nf')
            L += [safe(s) for s in syn]
            L.append('.fi')
    L.append('.SH DESCRIPTION')
    L += text
    pages.append((section, name, names, desc, L))


# ---- docs/commands.md ----
md = open(os.path.join(TOP, 'docs/commands.md')).read().split('\n')
groups = []     # (title, intro lines, [(heading, lines)])
cur_g = None
cur_h = None
for line in md[md.index('---') + 1:]:
    if line.startswith('## '):
        cur_g = [line[3:].strip(), [], []]
        groups.append(cur_g)
        cur_h = None
    elif line.startswith('### ') and cur_g:
        cur_h = [line[4:].strip(), []]
        cur_g[2].append(cur_h)
    elif cur_h is not None:
        cur_h[1].append(line)
    elif cur_g:
        cur_g[1].append(line)

SLUG = {'Network hardware': ('nethw', 1), 'TCP/IP': ('tcpip', 1), 'DECnet': ('decnet', 1),
        'X programs': ('x', 1), 'Test programs': ('test-programs', 1), 'Disks': ('disks', 8)}
DESC = {
    'cat': 'concatenate and print files', 'cc': 'C compiler, assembler, linker, parser generator',
    'chmod': 'change the mode of files', 'chown': 'change the owner of files',
    'cp': 'copy or move files', 'cut': 'select columns or fields of lines',
    'date': 'show or set the date', 'decnet': 'the DECnet commands',
    'df': 'show free disk space', 'dncopy': 'copy files to and from a DECnet node',
    'dndel': 'delete a file on a DECnet node', 'dndir': 'list a directory on a DECnet node',
    'dnrename': 'rename a file on a DECnet node', 'dntype': 'print a file on a DECnet node',
    'echo': 'print the arguments', 'edit': 'full-screen text editor',
    'env': 'print the environment', 'expr': 'evaluate arguments as an expression',
    'find': 'find files', 'ftp': 'file transfer client', 'grep': 'search files for a pattern',
    'head': 'print the first or last lines of files', 'host': 'look up a name in the DNS',
    'kill': 'send a signal to a process', 'ln': 'make a link to a file',
    'loop': 'test a DECnet node with the loop object', 'ls': 'list directories',
    'mem': 'show memory and table use', 'mkdir': 'make or remove directories',
    'more': 'show a file a screen at a time', 'nc': 'connect to a TCP or UDP port',
    'ncp': 'DECnet network control', 'ntpdate': 'set the date from an NTP server',
    'passwd': 'change a password', 'ping': 'send ICMP echo requests',
    'reboot': 'stop the system and start it again', 'ps': 'show process status', 'pwd': 'print the working directory',
    'rm': 'remove files', 'sethost': 'log in to another DECnet node over CTERM',
    'sh': 'command interpreter', 'sleep': 'suspend execution for an interval',
    'sort': 'sort lines', 'su': 'become another user', 'sync': 'write the disk buffers',
    'sysinfo': 'describe the machine and the system', 'test': 'test a condition',
    'tr': 'translate characters', 'uniq': 'report repeated lines',
    'wc': 'count lines, words and bytes', 'who': 'show who is logged in',
    'whoami': 'print the user name and ids', 'x': 'the X programs',
    'xclock': 'an analogue clock', 'xdesk': 'the desktop', 'xedit': 'a text editor',
    'xfilemanager': 'a file manager', 'xfract': 'a fractal viewer', 'xterm': 'a shell in a window',
    'xviewer': 'a text and hex viewer', 'test-programs': 'programs that test the system',
    'tcpip': 'the TCP/IP commands', 'nethw': 'the network hardware commands',
    'disks': 'the disk commands', 'remote': 'files on another DECnet node',
    'basic': 'the BASIC interpreter and its programs', 'games': 'the games',
    'ctermd': 'CTERM terminal server', 'dnetd': 'DECnet daemon',
    'ether': 'try the Ethernet driver', 'fald': 'DECnet file access server',
    'fsck': 'check and repair a file system', 'part': 'list or make a disk\'s partition table',
    'resizefs': 'grow a file system to fill its disk', 'halt': 'stop the system',
    'cron': 'run commands at set times', 'httpd': 'web server', 'ftpd': 'file transfer server', 'ifconfig': 'configure the network interface',
    'init': 'process control initialization, login', 'mkfs': 'make a file system',
    'modload': 'load and unload a kernel module', 'mount': 'mount a file system',
    'netd': 'TCP/IP stack', 'nmld': 'DECnet network management listener',
    'telnetd': 'telnet server', 'umount': 'unmount a file system', 'user': 'manage user accounts',
}
for title, intro, heads in groups:
    if title == 'The shell':
        syn, text = convert(intro)
        page(1, ['sh'], 'command language', ['sh [file [argument...]]'], text)
        continue
    for h, body in heads:
        h = re.sub(r'\s*\*\(root\)\*', '', h)
        if h == 'Remote files':
            page(1, ['remote'], DESC['remote'], *convert(body))
            continue
        names = [x.strip() for x in h.split(',')]
        names = [x for x in names if re.fullmatch(r'[\w\[]+', x)]
        if not names:
            continue
        syn, text = convert(body)
        desc = DESC.get(names[0]) or firstsentence([x for x in body if not (x.startswith('`') and SYN.match(x.strip()))
                                                    and not x.startswith('    ')]) or names[0]
        sec = 6 if names[0] in GAMES else 8 if names[0] in ADMIN else 1
        page(sec, names, desc, syn, text)
    # the group's own text: a page of its own if it has some length, else notes
    # on the first command
    gi = [x for x in intro if x.strip() and not x.startswith('!')]
    if not gi:
        continue
    _, text = convert(intro)
    slug, sec = SLUG.get(title, (re.sub(r'\W+', '', title.split()[0].lower()), 1))
    if title == 'Compiling C':
        page(1, ['cc', 'as', 'ld', 'yacc'], DESC['cc'], [], text)
    elif title == 'Games':
        page(6, ['games'], DESC['games'], [], text)
    elif sum(len(x) for x in gi) < 200 and heads:
        for p in pages:
            if p[1] == re.sub(r'\s*\*\(root\)\*', '', heads[0][0]).split(',')[0].strip():
                p[4].extend(['.SH NOTES'] + text)
                break
    else:
        page(sec, [slug], DESC.get(slug, 'about: ' + title.lower()), [], text)

def fixtbl(lines):
    """Let the last column of each table wrap: tbl needs T{ T} blocks for that."""
    out, i = [], 0
    while i < len(lines):
        out.append(lines[i])
        if lines[i] == '.TS':
            i += 1
            while not lines[i].endswith('.') or lines[i].startswith(('box', 'center')) and lines[i].endswith(';'):
                out.append(lines[i]); i += 1
            fmt = lines[i].rstrip('.').split()
            width = '3.0i' if len(fmt) == 2 else '1.9i'
            out.append(' '.join(fmt[:-1] + ['lw(%s)' % width]) + '.')
            i += 1
            while lines[i] != '.TE':
                row = lines[i]
                if '\t' in row and not row.startswith(('_', '=')) and len(row.split('\t')) == len(fmt):
                    cells = row.split('\t')
                    out.append('\t'.join(cells[:-1]) + '\tT{')
                    out.append(cells[-1])
                    out.append('T}')
                else:
                    out.append(row)
                i += 1
            out.append('.TE')
        i += 1
    return out


# ---- the pages written by hand ----
for f in sorted(glob.glob(os.path.join(TOP, 'doc/man/*.[0-9]'))):
    src = open(f).read().split('\n')
    m = re.match(r'\.TH (\S+) (\d)', src[0])
    sec = int(m.group(2))
    nm = re.search(r'^\.SH NAME\n(.*)$', '\n'.join(src), re.M)
    names_line = nm.group(1) if nm else m.group(1).lower()
    names = [x.strip().replace('\\-', '-') for x in names_line.split('\\-')[0].split(',')]
    desc = names_line.split('\\-', 1)[1].strip() if '\\-' in names_line else ''
    src[0] = '.TH %s %d "%s" "PDP-11 OS"' % (m.group(1), sec, DATE)
    src = fixtbl(src)
    pages.append((sec, names[0], names, desc, src))

order = lambda p: (p[0] if p[0] != 6 else 6, p[1].lower())
pages.sort(key=lambda p: (p[0], 0 if p[1] in ('intro',) else 1, p[1].lower()))

o = []
o.append('''.\\" generated by tools/mkman.py; do not edit
.nr PO 0.9i
.nr LL 6.2i
.nr PD 0.5v
.de CV
.sp |2.2i
.ce 99
.ps 26
.vs 32
\\fBPDP-11 OS\\fP
.sp 0.4i
.ps 18
.vs 22
Programmer\\(cqs Manual
.ps 11
.vs 14
.sp 1.2i
for a PDP-11/70 with split instruction and data space
.sp 0.2i
and other 22-bit PDP-11s
.sp 2.2i
\\*(DT
.ce 0
..
.ds CQ \\(cq
.ds DT %s
.CV
.bp
''' % DATE)

# contents
o.append('.TH CONTENTS 0 "%s" "PDP-11 OS"\n.SH NAME\ncontents \\- table of contents' % DATE)
cur = None
for sec, name, names, desc, _ in pages:
    if sec != cur:
        cur = sec
        o.append('.SH "SECTION %d: %s"' % (sec, TITLES.get(sec, '').upper()))
    o.append('.TP 14\n\\fB%s\\fP(%d)\n%s' % (', '.join(n.replace('-', '\\-') for n in names), sec, esc(desc)))
o.append('.bp')

for sec, name, names, desc, L in pages:
    o.append('\n'.join(L))

# index
idx = {}
for sec, name, names, desc, _ in pages:
    for n in names:
        idx.setdefault(n, []).append((sec, name))
o.append('.TH INDEX 0 "%s" "PDP-11 OS"\n.SH NAME\nindex \\- every name in the manual' % DATE)
o.append('.nf')
for n in sorted(idx, key=str.lower):
    for sec, name in idx[n]:
        o.append('\\fB%s\\fP(%d)%s' % (n.replace('-', '\\-'), sec, '' if n == name else '   (see %s)' % name.replace('-', '\\-')))
o.append('.fi')
open(OUT, 'w').write('\n'.join(o) + '\n')
print('%d pages' % len(pages), file=sys.stderr)
