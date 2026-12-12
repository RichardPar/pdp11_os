/* lha: LHA and LHarc archives.  Writes -lh5- and -lh0- with level 2 headers;
 * reads -lh0-, -lh4-, -lh5-, -lh6- and -lz4- with headers of levels 0 to 2. */
#include "../lib/arc/arc.h"

static struct {
	u32 start, data, packed, size, mtime;
	u16 crc, mode;		/* mode 0: not given */
	char how[6];
	u8 dir;
	char name[2 * MAXPATH];
} m;
static u8 b[1024];
static int fd, quiet, force;
static u32 next;

static const char *bad = "damaged, or not an lha archive";

static void extension(u8 *p, u16 n, char *dir)
{
	u16 k = n - 1, i;
	char *to = p[0] == 1 ? m.name : dir;
	switch (p[0]) {
	case 1:			/* the file's name, or its directory's */
	case 2:
		if (k >= MAXPATH)
			k = MAXPATH - 1;
		for (i = 0; i < k; i++)
			to[i] = p[0] == 2 && p[1 + i] == 0xff ? '/' : p[1 + i];
		to[k] = 0;
		break;
	case 0x50:
		if (k >= 2)
			m.mode = get2(p + 1);
		break;
	case 0x54:
		if (k >= 4)
			m.mtime = get4(p + 1);
		break;
	}
}

/* The header at next, into m: 1; 0 at the end; -1 if it is bad. */
static int header(void)
{
	static char dir[MAXPATH];
	u16 hl, i, n, crc = 0;
	u8 sum = 0, level, *p;
	int got, hascrc = 0;
	char *s;

	lseek(fd, next, 0);
	got = read(fd, b, sizeof b);
	if (got <= 0 || !b[0])
		return got < 0 ? -1 : 0;
	if (got < 22 || b[2] != '-' || b[3] != 'l' || b[6] != '-')
		return -1;
	memset(&m, 0, sizeof m);
	dir[0] = 0;
	m.start = next;
	memcpy(m.how, b + 2, 5);
	m.packed = get4(b + 7);
	m.size = get4(b + 11);
	level = b[20];
	if (level < 2) {
		hl = b[0] + 2;
		if ((u16)got < hl || 24 + b[21] > hl)
			return -1;
		for (i = 2; i < hl; i++)
			sum += b[i];
		if (sum != b[1])
			return -1;
		m.mtime = untime(get4(b + 15));
		n = b[21];
		if (n >= MAXPATH)
			return -1;
		memcpy(m.name, b + 22, n);
		p = b + 22 + n;
		m.crc = get2(p);
		if (!level) {
			if (hl >= 24 + n + 12 && p[2] == 'U') {
				m.mtime = get4(p + 4);
				m.mode = get2(p + 8);
			}
			m.data = next + hl;
		} else {
			n = get2(b + hl - 2);
			m.data = next + hl;
			while (n) {
				if (n < 3 || n > m.packed)
					return -1;
				lseek(fd, m.data, 0);
				i = n < sizeof b ? n : sizeof b;
				if (read(fd, b, i) != (int)i)
					return -1;
				if (n <= sizeof b)
					extension(b, n - 2, dir);
				m.data += n;
				m.packed -= n;
				if (n > sizeof b) {
					lseek(fd, m.data - 2, 0);
					if (read(fd, b, 2) != 2)
						return -1;
					n = get2(b);
				} else
					n = get2(b + n - 2);
			}
		}
	} else if (level == 2) {
		hl = get2(b);
		if (hl < 26 || hl > (u16)got)
			return -1;
		m.mtime = get4(b + 15);
		m.crc = get2(b + 21);
		for (i = 24; (n = get2(b + i)); i += n) {
			if (n < 3 || i + 2 + n > hl)
				return -1;
			if (!b[i + 2] && n >= 5) {
				crc = get2(b + i + 3);
				b[i + 3] = b[i + 4] = 0;
				hascrc = 1;
			}
			extension(b + i + 2, n - 2, dir);
		}
		if (hascrc) {
			crcstart();
			crcupdate(b, hl);
			if (crc_lo != crc)
				return -1;
		}
		m.data = next + hl;
	} else {
		oops("the archive", "a kind of header this cannot read");
		return -1;
	}
	next = m.data + m.packed;
	m.dir = !strcmp(m.how, "-lhd-");
	for (s = m.name; *s; s++)
		if (*s == '\\' || *s == (char)0xff)
			*s = '/';
	if ((n = strlen(dir))) {
		if (dir[n - 1] != '/')
			dir[n++] = '/';
		memmove(m.name + n, m.name, strlen(m.name) + 1);
		memcpy(m.name, dir, n);
	}
	return 1;
}

static void extract(int test, int print)
{
	char *to = cleanname(m.name);
	const char *e = 0;
	unsigned mask;
	u16 mode = m.mode ? m.mode : m.dir ? 0777 : 0666;
	int how = m.how[3] - '0';

	if (!to) {
		oops(m.name, "would go outside this directory: not extracted");
		return;
	}
	mask = umask(0);
	umask(mask);
	mode &= 0777 & ~mask;
	if (m.dir) {
		if (!test && !print)
			outdir(to, mode);
		return;
	}
	if (!strcmp(m.how, "-lz4-"))
		how = 0;
	else if (strncmp(m.how, "-lh", 3) || (how && (how < 4 || how > 6))) {
		oops(to, "compressed in a way this cannot read: not extracted");
		return;
	}
	arc_ofd = print ? 1 : -1;
	if (!test && !print && (arc_ofd = outfile(to, force)) < 0)
		return;
	arc_bad = 0;
	inopen(fd);
	inseek(m.data);
	inlimit(m.packed);
	crcstart();
	if (how)
		e = unlh(how, m.size);
	else
		copyin();
	if (!e && (crc_lo != m.crc || arc_size != m.size))
		e = "its check is wrong: the data is damaged";
	if (!quiet && !print)
		printf("%s%s\n", to, e ? "" : test ? "  OK" : "");
	if (e)
		oops(to, e);
	if (!test && !print)
		outdone(to, arc_ofd, mode, m.mtime);
}

/* ---- making archives ---- */

static int out;
static u32 pos, high;

static u16 ext(u16 at, u8 type, const void *p, u16 n)	/* its size goes in the last one's end */
{
	set2(b + at, n + 3);
	b[at + 2] = type;
	memcpy(b + at + 3, p, n);
	return at + 3 + n;
}

static void add(char *path)
{
	struct stat st;
	const char *s = junkpaths ? basename(path) : cleanname(path), *f;
	char dir[MAXPATH + 2];
	u8 w[4];
	u16 n, crcat, i;
	int isdir;

	if (stat(path, &st) < 0 || (arc_ifd = open(path, O_RDONLY)) < 0) {
		oops(path, 0);
		return;
	}
	if (!s || !strcmp(s, ".")) {
		if (!s)
			oops(path, "name has .. or nothing in it: left out");
		close(arc_ifd);
		return;
	}
	isdir = S_ISDIR(st.st_mode);
	strcpy(dir, s);
	if (isdir) {
		if (dir[strlen(dir) - 1] != '/')
			strcat(dir, "/");
		f = "";
	} else {
		f = strrchr(s, '/');
		f = f ? f + 1 : s;
		dir[f - s] = 0;
	}
	for (i = 0; dir[i]; i++)
		if (dir[i] == '/')
			dir[i] = 0xff;
	memset(b, 0, 64);
	memcpy(b + 2, isdir ? "-lhd-" : "-lh5-", 5);
	set4(b + 15, st.st_mtime);
	b[19] = 0x20;
	b[20] = 2;
	b[23] = 'U';
	memset(w, 0, sizeof w);
	crcat = 27;
	n = ext(24, 0, w, 2);
	if (*f)
		n = ext(n, 1, f, strlen(f));
	if (dir[0])
		n = ext(n, 2, dir, strlen(dir));
	set2(w, st.st_mode);
	n = ext(n, 0x50, w, 2);
	set2(w, st.st_gid);
	set2(w + 2, st.st_uid);
	n = ext(n, 0x51, w, 4);
	set2(b + n, 0);
	n += 2;
	if (!(n & 0xff))		/* a first byte of 0 would be the end */
		b[n++] = 0;
	set2(b, n);
	crcstart();
	arc_packed = 0;
	if (!isdir) {
		lseek(out, pos + n, 0);
		arc_ofd = out;
		putstart();
		lh5();
		if (pos + n + arc_packed > high)
			high = pos + n + arc_packed;
		if (arc_packed >= arc_size) {
			b[5] = '0';
			lseek(arc_ifd, 0, 0);
			lseek(out, pos + n, 0);
			crcstart();
			while ((i = rdata(arcmem, 8192)))
				wrall(out, arcmem, i);
			arc_packed = arc_size;
		}
	}
	close(arc_ifd);
	set4(b + 7, arc_packed);
	set4(b + 11, arc_size);
	set2(b + 21, crc_lo);
	if (!quiet)
		printf("%s  %lu to %lu%s\n", s, arc_size, arc_packed, b[5] == '0' ? ", stored" : "");
	crcstart();
	crcupdate(b, n);
	set2(b + crcat, crc_lo);
	lseek(out, pos, 0);
	wrall(out, b, n);
	pos += n;
	/* (arc_size is gone, arc_packed is not) */
	pos += arc_packed;
	lseek(out, pos, 0);
}

static int change(const char *arc, int key, char **argv)
{
	char path[MAXPATH + 2];
	struct stat st;
	int old = stat(arc, &st) >= 0 && key != 'c', r, n = 0, gone = 0;

	if (strlen(basename((char *)arc)) > DIRSIZ) {
		oops(arc, "longer than the 14 characters a name can have");
		return 1;
	}
	if ((old || key == 'd') && (fd = open(arc, O_RDONLY)) < 0) {
		oops(arc, 0);
		return 1;
	}
	out = liststart(arc);
	if (key != 'd')
		for (; *argv; argv++) {
			if (strlen(*argv) >= MAXPATH) {
				oops(*argv, "name too long");
				continue;
			}
			strcpy(path, *argv);
			if (walk(path, 1, listfile) >= 0)
				n++;
		}
	if (old) {
		while (!arc_bad && (r = header()) > 0) {
			if (key == 'd' ? wanted(argv, m.name) : listhas(m.name)) {
				gone++;
				if (key == 'd' && !quiet)
					printf("deleted: %s\n", m.name);
				continue;
			}
			lseek(fd, m.start, 0);
			if (copybytes(fd, out, next - m.start) >= 0)
				pos += next - m.start;
		}
		if (r < 0) {
			oops(arc, bad);
			arc_bad = 1;
		}
	}
	if (!n && !gone) {
		oops(arc, "nothing to do");
		listend(arc, 0);
		return 1;
	}
	if (key != 'd')
		for (listrewind(); !arc_bad && listnext(path); )
			add(path);
	memset(b, 0, sizeof b);		/* the end, and over what was compressed in vain */
	do {
		wrall(out, b, high > pos + sizeof b ? sizeof b : high > pos ? (u16)(high - pos) + 1 : 1);
		pos += sizeof b;
	} while (!arc_bad && high >= pos);
	return !listend(arc, 1) || arc_rc;
}

int main(int argc, char **argv)
{
	char arc[MAXPATH], *s;
	struct stat st;
	u32 size = 0, packed = 0;
	int key = 0, n = 0, r, any = 0, test = 0;

	prog = "lha";
	crcinit(16);
	s = argc > 1 ? argv[1] : "";
	if (*s == '-')
		s++;
	if (*s)
		key = *s++;
	for (; *s; s++)
		if (*s == 'q')
			quiet = 1;
		else if (*s == 'f')
			force = 1;
		else if (*s == 'j')
			junkpaths = 1;
		else
			key = 0;
	if (key == 'v')
		key = 'l';
	if (key == 'e')
		key = 'x';
	if (!key || !strchr("acdlxtp", key) || argc < (strchr("acd", key) ? 4 : 3) || strlen(argv[2]) + 5 > MAXPATH) {
		fdprintf(2, "usage: lha {a|c|d}[jq] archive file...\n       lha {l|x|t|p}[fq] archive [member...]\n"
			    "a add  c create  d delete  l list  x extract  t test  p print\n");
		return 1;
	}
	strcpy(arc, argv[2]);
	if (!strchr(basename(arc), '.') && stat(arc, &st) < 0)
		strcat(arc, ".lzh");
	argv += 3;
	if (strchr("acd", key))
		return change(arc, key, argv);
	if ((fd = open(arc, O_RDONLY)) < 0) {
		oops(arc, 0);
		return 1;
	}
	test = key == 't';
	if (key == 'l')
		printf("    Size   Packed Method Date                 Name\n");
	while ((r = header()) > 0) {
		if (!wanted(argv, m.name))
			continue;
		any = 1;
		if (key != 'l') {
			extract(test, key == 'p');
			continue;
		}
		printf("%8lu %8lu %s  %.20s %s\n", m.size, m.packed, m.how, timestr(m.mtime) + 4, m.name);
		size += m.size;
		packed += m.packed;
		n++;
	}
	if (r < 0)
		oops(arc, bad);
	if (key == 'l')
		printf("%8lu %8lu %d files\n", size, packed, n);
	if (!any && r >= 0 && *argv)
		oops(*argv, "not in the archive");
	return arc_rc;
}
