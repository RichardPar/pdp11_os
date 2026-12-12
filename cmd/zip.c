/* zip and unzip (by argv[0]).  Members are stored or deflated.  zip writes a
 * new archive beside the old: the old members kept, then the new ones, and
 * the directory, which is made in a file of its own meanwhile. */
#include "../lib/arc/arc.h"

#define LOCAL 0x04034b50
#define CENTRAL 0x02014b50
#define ENDDIR 0x06054b50

static u8 h[46];
static char name[MAXPATH + 2];
static struct { int fd; u32 dir, next; u16 left, n; u32 comment; u16 clen; } z;

/* Find the directory: its end record is at the end, before any comment. */
static int zopen(const char *path)
{
	u8 *b = arcmem;
	u32 size, at;
	int n, i;
	struct stat st;
	if ((z.fd = open(path, O_RDONLY)) < 0) {
		oops(path, 0);
		return -1;
	}
	fstat(z.fd, &st);
	size = st.st_size;
	for (at = size;;) {
		at = at > 1000 ? at - 1000 : 0;
		lseek(z.fd, at, 0);
		n = 0;
		while ((i = read(z.fd, b + n, 1022 - n)) > 0)	/* overlapping */
			n += i;
		for (i = n - 22; i >= 0; i--)
			if (b[i] == 'P' && get4(b + i) == ENDDIR && at + i + 22 + get2(b + i + 20) <= size) {
				b += i;
				z.n = z.left = get2(b + 10);
				z.next = z.dir = get4(b + 16);
				z.comment = at + i + 22;
				z.clen = get2(b + 20);
				if (get2(b + 4) || get2(b + 6) || z.n == 0xffff || z.dir > size) {
					oops(path, "in several parts, or zip64: cannot read it");
					return -1;
				}
				return 0;
			}
		if (!at || size - at > 66000)
			break;
	}
	oops(path, "not a zip archive, or damaged");
	return -1;
}

/* The next directory entry, to h and name: 0 at the end, -1 if it is bad. */
static int znext(void)
{
	u16 n, k;
	if (!z.left)
		return 0;
	z.left--;
	lseek(z.fd, z.next, 0);
	if (read(z.fd, h, 46) != 46 || get4(h) != CENTRAL) {
		oops("the archive's directory", "damaged");
		return -1;
	}
	n = k = get2(h + 28);
	if (k > MAXPATH)
		k = MAXPATH;
	if (read(z.fd, name, k) != (int)k)
		return -1;
	name[k] = 0;
	z.next += 46 + (u32)n + get2(h + 30) + get2(h + 32);
	return 1;
}

/* ---- zip ---- */

static int out, dir, level = 6, quiet;
static u32 pos, dirlen, high;
static u16 count;

static void put(int fd, const void *p, u16 n, u32 *at)
{
	wrall(fd, p, n);
	*at += n;
}

static void keep(void)		/* the old member in h and name */
{
	u8 l[30];
	u32 at = get4(h + 42), n = get4(h + 20), next = z.next;
	u16 rest;
	lseek(z.fd, at, 0);
	if (read(z.fd, l, 30) != 30 || get4(l) != LOCAL) {
		oops(name, "damaged");
		arc_bad = 1;
		return;
	}
	rest = get2(l + 26);
	n += rest;
	n += get2(l + 28);
	l[6] &= ~8;			/* its sizes go here, not after it */
	h[8] &= ~8;
	memcpy(l + 14, h + 16, 12);
	set4(h + 42, pos);
	put(out, l, 30, &pos);
	if (copybytes(z.fd, out, n) < 0)
		return;
	pos += n;
	rest = get2(h + 28) + get2(h + 30) + get2(h + 32);
	put(dir, h, 46, &dirlen);
	lseek(z.fd, next - rest, 0);
	if (copybytes(z.fd, dir, rest) < 0)
		return;
	dirlen += rest;
	count++;
}

static int same(void)		/* the file again, as it is */
{
	lseek(arc_ifd, 0, 0);
	lseek(out, pos, 0);
	crcstart();
	putstart();
	for (;;) {
		u16 n = rdata(arcmem, 8192);
		if (!n)
			break;
		wrall(out, arcmem, n);
		arc_packed += n;
	}
	return 0;
}

static void add(char *path)
{
	struct stat st;
	const char *s = junkpaths ? basename(path) : cleanname(path);
	u16 n;
	u32 start = pos;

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
	if (count == 0xfffe) {
		oops(path, "too many files");
		arc_bad = 1;
		return;
	}
	strcpy(name, s);
	if (S_ISDIR(st.st_mode) && name[strlen(name) - 1] != '/')
		strcat(name, "/");
	n = strlen(name);
	memset(h, 0, sizeof h);
	set4(h, CENTRAL);
	h[4] = 20;			/* by version 2.0, on Unix */
	h[5] = 3;
	h[6] = 20;			/* and needs 2.0 */
	set4(h + 12, dostime(st.st_mtime));
	set2(h + 28, n);
	set2(h + 40, st.st_mode);
	h[38] = S_ISDIR(st.st_mode) ? 16 : 0;
	set4(h + 42, start);
	if (!quiet)
		printf("  adding: %s", name), flush();
	pos += 30 + n;
	lseek(out, pos, 0);
	crcstart();
	arc_packed = 0;
	if (!S_ISDIR(st.st_mode)) {
		arc_ofd = out;
		if (level) {
			putstart();
			deflate(level);
			h[10] = 8;
			if (pos + arc_packed > high)
				high = pos + arc_packed;
		}
		if (!level || arc_packed >= arc_size) {
			h[10] = 0;
			same();
		}
	}
	close(arc_ifd);
	if (!quiet)
		printf(h[10] ? " (deflated %lu%%)\n" : " (stored)\n",
		       arc_size ? 100 - (arc_size < 40000000 ? arc_packed * 100 / arc_size : arc_packed / (arc_size / 100)) : 0);
	set4(h + 16, crcvalue());
	set4(h + 20, arc_packed);
	set4(h + 24, arc_size);
	put(dir, h, 46, &dirlen);
	put(dir, name, n, &dirlen);
	pos += arc_packed;
	lseek(out, start, 0);		/* now its own header */
	set4(h, LOCAL);
	memmove(h + 4, h + 6, 26);
	wrall(out, h, 30);
	wrall(out, name, n);
	lseek(out, pos, 0);
	count++;
}

static int zip(int argc, char **argv)
{
	char arc[MAXPATH], path[MAXPATH + 2];
	struct stat st;
	int c, i, recurse = 0, del = 0, changed = 0, r, old;
	while ((c = getopt(argc, argv, "rjqd0123456789")) != -1)
		switch (c) {
		case 'r': recurse = 1; break;
		case 'j': junkpaths = 1; break;
		case 'q': quiet = 1; break;
		case 'd': del = 1; break;
		case '?': goto usage;
		default: level = c - '0';
		}
	if (argc - optind < 2) {
usage:
		fdprintf(2, "usage: zip [-jqr] [-0 to -9] archive file...\n       zip -d archive member...\n");
		return 1;
	}
	if (strlen(argv[optind]) + 5 > MAXPATH) {
		oops(argv[optind], "name too long");
		return 1;
	}
	strcpy(arc, argv[optind++]);
	if (!strchr(basename(arc), '.'))
		strcat(arc, ".zip");
	if (strlen(basename(arc)) > DIRSIZ) {
		oops(arc, "longer than the 14 characters a name can have");
		return 1;
	}
	argv += optind;
	old = stat(arc, &st) >= 0;
	if (del && !old)
		errno = ENOENT, oops(arc, 0);
	if (arc_rc || (old && zopen(arc) < 0))
		return 1;
	out = liststart(arc);
	dir = spool();
	if (!del)
		for (i = 0; argv[i]; i++) {
			if (strlen(argv[i]) >= MAXPATH) {
				oops(argv[i], "name too long");
				continue;
			}
			strcpy(path, argv[i]);
			if (walk(path, recurse, listfile) >= 0)
				changed = 1;
		}
	if (old) {
		while (!arc_bad && (r = znext()) > 0)
			if (del ? wanted(argv, name) : listhas(name)) {
				changed = 1;
				if (del && !quiet)
					printf("deleting: %s\n", name);
			} else
				keep();
		if (r < 0)
			arc_bad = 1;
	}
	if (!del)
		for (listrewind(); !arc_bad && listnext(path); )
			add(path);
	if (!changed || (del && count == z.n)) {
		oops(arc, "nothing to do");
		listend(arc, 0);
		return 1;
	}
	if (pos < high)		/* what was compressed in vain may reach past here */
		lseek(out, pos = high, 0);
	lseek(dir, 0, 0);
	copybytes(dir, out, dirlen);
	memset(h, 0, 22);
	set4(h, ENDDIR);
	set2(h + 8, count);
	set2(h + 10, count);
	set4(h + 12, dirlen);
	set4(h + 16, pos);
	set2(h + 20, z.clen);
	wrall(out, h, 22);
	if (z.clen) {
		lseek(z.fd, z.comment, 0);
		copybytes(z.fd, out, z.clen);
	}
	return !listend(arc, 1) || arc_rc;
}

/* ---- unzip ---- */

static int lflag, tflag, pflag, force, qflag;

static void member(void)
{
	char *to = cleanname(name), *s;
	const char *e = 0;
	u16 mode = get2(h + 40), how = get2(h + 10);
	u32 at = get4(h + 42);
	u8 l[30];
	int n = strlen(name);

	if (get2(h + 28) >= MAXPATH) {
		oops(name, "name too long: not extracted");
		return;
	}
	if (!to) {
		oops(name, "would go outside this directory: not extracted");
		return;
	}
	if (h[5] != 3 || !mode)		/* not made on Unix */
		mode = name[n - 1] == '/' ? 0777 : h[38] & 1 ? 0444 : 0666;
	if (h[5] != 3)
		for (s = to; *s; s++)
			if (*s == '\\')
				*s = '/';
	n = umask(0);
	umask(n);
	mode &= ~n;
	if (name[strlen(name) - 1] == '/') {
		if (!tflag && !pflag)
			outdir(to, mode & 0777);
		return;
	}
	if ((mode & S_IFMT) == 0120000) {
		oops(name, "a symbolic link: not extracted");
		return;
	}
	if (h[8] & 1 || (how && how != 8)) {
		oops(name, h[8] & 1 ? "encrypted: not extracted" : "compressed in an unknown way: not extracted");
		return;
	}
	lseek(z.fd, at, 0);
	if (read(z.fd, l, 30) != 30 || get4(l) != LOCAL) {
		oops(name, "damaged");
		return;
	}
	arc_ofd = pflag ? 1 : -1;
	if (!tflag && !pflag && (arc_ofd = outfile(to, force)) < 0)
		return;
	if (!qflag && !pflag)
		printf(tflag ? "    testing: %s" : "  extracting: %s", to), flush();
	arc_bad = 0;
	inopen(z.fd);
	inseek(at + 30 + get2(l + 26) + get2(l + 28));
	inlimit(get4(h + 20));
	crcstart();
	if (how)
		e = inflate();
	else
		copyin();
	if (!e && (crcvalue() != get4(h + 16) || arc_size != get4(h + 24)))
		e = "its check is wrong: the data is damaged";
	if (!qflag && !pflag)
		printf(tflag && !e ? "  OK\n" : "\n");
	if (e)
		oops(to, e);
	if (!tflag && !pflag)
		outdone(to, arc_ofd, mode & 0777, untime(get4(h + 12)));
}

static int unzip(int argc, char **argv)
{
	char arc[MAXPATH], *where = 0;
	struct stat st;
	u32 total = 0, packed = 0;
	int c, n = 0, r, any = 0;
	while ((c = getopt(argc, argv, "ltponqd:")) != -1)
		switch (c) {
		case 'l': lflag = 1; break;
		case 't': tflag = 1; break;
		case 'p': pflag = 1; break;
		case 'o': force = 1; break;
		case 'n': force = -1; break;
		case 'q': qflag = 1; break;
		case 'd': where = optarg; break;
		default: goto usage;
		}
	if (optind == argc || strlen(argv[optind]) + 5 > MAXPATH) {
usage:
		fdprintf(2, "usage: unzip [-lnopqt] [-d directory] archive [member...]\n");
		return 1;
	}
	strcpy(arc, argv[optind++]);
	if (argc - optind >= 2 && !strcmp(argv[argc - 2], "-d")) {	/* it may come last, too */
		where = argv[argc - 1];
		argv[argc - 2] = 0;
	}
	if (stat(arc, &st) < 0 || S_ISDIR(st.st_mode))
		strcat(arc, ".zip");
	if (zopen(arc) < 0)
		return 1;
	if (where && !lflag && !tflag && !pflag) {
		mkdir(where, 0777);
		if (chdir(where) < 0) {
			oops(where, 0);
			return 1;
		}
	}
	if (lflag)
		printf("  Length   Packed  Date                 Name\n");
	while ((r = znext()) > 0) {
		if (!wanted(argv + optind, name))
			continue;
		any = 1;
		if (!lflag) {
			member();
			continue;
		}
		printf("%8lu %8lu  %.20s %s\n", get4(h + 24), get4(h + 20), timestr(untime(get4(h + 12))) + 4, name);
		total += get4(h + 24);
		packed += get4(h + 20);
		n++;
	}
	if (lflag)
		printf("%8lu %8lu  %d files\n", total, packed, n);
	if (!any && argv[optind])
		oops(argv[optind], "not in the archive");
	return r < 0 || arc_rc;
}

int main(int argc, char **argv)
{
	prog = basename(argv[0]);
	crcinit(32);
	return strcmp(prog, "unzip") ? zip(argc, argv) : unzip(argc, argv);
}
