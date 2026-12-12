/* Input, output, checks and file names for the archivers.  See arc.h. */
#include "arc.h"

const char *prog = "arc";
int arc_rc;

void oops(const char *name, const char *why)
{
	const char *e = why ? why : strerror(errno);
	flush();
	fdprintf(2, "%s: %s: %s\n", prog, name, e);
	arc_rc = 1;
}

/* ---- compressed input ---- */

static u8 ibuf[1024];
static u16 ipos, iend, ilen;	/* iend: as far as the limit allows */
static u32 ileft;		/* allowed after iend */
static int ifd;
u16 arc_short;

static void allow(void)
{
	u16 n = ilen - ipos;
	if (n > ileft)
		n = ileft;
	iend = ipos + n;
	ileft -= n;
}

void inopen(int fd)
{
	ifd = fd;
	ipos = iend = ilen = 0;
	ileft = 0xffffffff;
	arc_short = 0;
}

void inlimit(u32 n)
{
	ileft = n;
	allow();
	arc_short = 0;
}

void inseek(u32 off)
{
	lseek(ifd, off, 0);
	inopen(ifd);
}

static int more(void)
{
	int n;
	if (!ileft)
		return 0;
	if ((n = read(ifd, ibuf, sizeof ibuf)) <= 0) {
		if (n < 0)
			oops("read", 0);
		ileft = 0;
		return 0;
	}
	ipos = 0;
	ilen = n;
	allow();
	return 1;
}

int inb(void)
{
	if (ipos == iend && !more()) {
		if (arc_short < 1000)
			arc_short++;
		return 0;
	}
	return ibuf[ipos++];
}

u16 inbuf(u8 *p, u16 n)
{
	u16 k, done = 0;
	while (done < n && (ipos < iend || more())) {
		k = iend - ipos;
		if (k > n - done)
			k = n - done;
		memcpy(p + done, ibuf + ipos, k);
		ipos += k;
		done += k;
	}
	return done;
}

/* ---- checks: the tables are in halves, as 32-bit shifts are slow ---- */

static u16 thi[256], tlo[256];
static u8 crc32;
u16 crc_hi, crc_lo;

void crcinit(int bits)
{
	u32 c;
	int i, j;
	crc32 = bits == 32;
	for (i = 0; i < 256; i++) {
		c = i;
		for (j = 0; j < 8; j++)
			c = c & 1 ? c >> 1 ^ (crc32 ? 0xedb88320 : 0xa001) : c >> 1;
		thi[i] = c >> 16;
		tlo[i] = c;
	}
}

void crcstart(void)
{
	crc_hi = crc_lo = crc32 ? 0xffff : 0;
	arc_size = 0;
}

void crcupdate(const u8 *p, u16 n)
{
	u16 hi = crc_hi, lo = crc_lo;
	u8 x;
	if (crc32)
		while (n--) {
			x = lo ^ *p++;
			lo = tlo[x] ^ lo >> 8 ^ hi << 8;
			hi = thi[x] ^ hi >> 8;
		}
	else
		while (n--) {
			x = lo ^ *p++;
			lo = tlo[x] ^ lo >> 8;
		}
	crc_hi = hi;
	crc_lo = lo;
}

u32 crcvalue(void)
{
	return crc32 ? ~((u32)crc_hi << 16 | crc_lo) : crc_lo;
}

/* ---- plain data ---- */

int arc_ifd, arc_ofd;
u8 arc_bad;
u32 arc_size;

int wrall(int fd, const void *b, u16 n)
{
	const char *p = b;
	int r;
	while (n) {
		if ((r = write(fd, p, n)) <= 0) {
			if (!arc_bad)
				oops("write", 0);
			arc_bad = 1;
			return -1;
		}
		p += r;
		n -= r;
	}
	return 0;
}

u16 rdata(u8 *p, u16 n)
{
	int r = read(arc_ifd, p, n);
	if (r < 0) {
		oops("read", 0);
		arc_bad = 1;
		return 0;
	}
	crcupdate(p, r);
	arc_size += r;
	return r;
}

void wdata(const u8 *p, u16 n)
{
	crcupdate(p, n);
	arc_size += n;
	if (arc_ofd >= 0 && !arc_bad)
		wrall(arc_ofd, p, n);
}

int copyin(void)
{
	while (!arc_bad && (ipos < iend || more())) {
		wdata(ibuf + ipos, iend - ipos);
		ipos = iend;
	}
	return arc_bad;
}

/* ---- compressed output ---- */

static u8 obuf[512];
static u16 opos;
u32 arc_packed;

void putstart(void)
{
	opos = 0;
	arc_packed = 0;
}

void putflush(void)
{
	if (!arc_bad)
		wrall(arc_ofd, obuf, opos);
	arc_packed += opos;
	opos = 0;
}

void putb(u8 c)
{
	obuf[opos++] = c;
	if (opos == sizeof obuf)
		putflush();
}

/* ---- numbers, low byte first ---- */

u16 get2(const u8 *p) { return p[0] | p[1] << 8; }
u32 get4(const u8 *p) { return get2(p) | (u32)get2(p + 2) << 16; }
void set2(u8 *p, u16 v) { p[0] = v; p[1] = v >> 8; }
void set4(u8 *p, u32 v) { set2(p, v); set2(p + 2, v >> 16); }

u32 dostime(u32 t)
{
	time_t v = t;
	struct tm *m = gmtime(&v);
	if (m->tm_year < 80)
		return 1L << 21 | 1L << 16;	/* 1 January 1980 */
	return (u32)((m->tm_year - 80) << 9 | (m->tm_mon + 1) << 5 | m->tm_mday) << 16 |
	       (u16)((u16)m->tm_hour << 11 | m->tm_min << 5 | m->tm_sec >> 1);
}

u32 untime(u32 d)
{
	u16 day = d >> 16, t = d;
	struct tm m;
	memset(&m, 0, sizeof m);
	m.tm_year = (day >> 9) + 80;
	m.tm_mon = (day >> 5 & 15) - 1;
	m.tm_mday = day & 31;
	m.tm_hour = t >> 11;
	m.tm_min = t >> 5 & 63;
	m.tm_sec = (t & 31) << 1;
	return timegm(&m);
}

/* ---- names ---- */

int globbed(const char *p, const char *s)
{
	for (; *p; p++, s++) {
		if (*p == '*') {
			do
				if (globbed(p + 1, s))
					return 1;
			while (*s++);
			return 0;
		}
		if (!*s || (*p != '?' && *p != *s))
			return 0;
	}
	return !*s;
}

/* No patterns: everything.  A plain name is also all that is under it. */
int wanted(char **pats, const char *name)
{
	int n;
	if (!*pats)
		return 1;
	for (; *pats; pats++) {
		n = strlen(*pats);
		while (n > 1 && (*pats)[n - 1] == '/')
			n--;
		if (globbed(*pats, name) ||
		    (!strncmp(*pats, name, n) && (!name[n] || name[n] == '/')))
			return 1;
	}
	return 0;
}

/* Where a member may go: never from the root, and never up.  Not "" either. */
char *cleanname(char *p)
{
	char *s;
	while (*p == '/' || (p[0] == '.' && p[1] == '/'))
		p++;
	for (s = p; *s; ) {
		if (s[0] == '.' && s[1] == '.' && (!s[2] || s[2] == '/'))
			return 0;
		while (*s && *s != '/')
			s++;
		while (*s == '/')
			s++;
	}
	return *p ? p : 0;
}

/* Names here have at most 14 characters and the kernel cuts longer ones, so
 * two files could become one: is the last part of this one cut? */
static int cut(const char *path)
{
	const char *s = strrchr(path, '/');
	return strlen(s ? s + 1 : path) > DIRSIZ;
}

static void parents(char *path)
{
	char *s;
	for (s = path + 1; *s; s++)
		if (*s == '/') {
			*s = 0;
			mkdir(path, 0777);	/* there already, or open() says why */
			*s = '/';
		}
}

static int always;		/* answered 'all' or 'none' */

static int replace(const char *path)
{
	char a[16];
	if (!always && !isatty(0)) {
		oops(path, "exists: not replaced");
		return 0;
	}
	while (!always) {
		printf("%s exists: replace it? [y]es, [n]o, [A]ll, [N]one: ", path);
		flush();
		if (fdgetline(0, a, sizeof a) < 0 || a[0] == 'N')
			always = 2;
		else if (a[0] == 'A')
			always = 1;
		else if (a[0] == 'y')
			return 1;
		else if (a[0] == 'n')
			return 0;
	}
	return always == 1;
}

/* Existing files are replaced if force is 1, kept if -1, and asked about if 0. */
int outfile(char *path, int force)
{
	struct stat st;
	int fd;
	if (strlen(path) >= MAXPATH) {
		oops(path, "name too long");
		return -1;
	}
	parents(path);
	if (stat(path, &st) >= 0) {
		if (S_ISDIR(st.st_mode)) {
			oops(path, "is a directory");
			return -1;
		}
		if (cut(path)) {
			oops(path, "not extracted: cut to 14 characters, its name is another file's");
			return -1;
		}
		if (force < 0 || (!force && !replace(path)))
			return -1;
		if (!S_ISCHR(st.st_mode))
			unlink(path);	/* not into its other links, or a running program */
	}
	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
		oops(path, 0);
	return fd;
}

void outdone(const char *path, int fd, unsigned mode, u32 mtime)
{
	close(fd);
	if (chmod(path, mode) < 0 || utime(path, mtime) < 0)
		oops(path, 0);
}

int outdir(char *path, unsigned mode)
{
	struct stat st;
	int n = strlen(path);
	while (n > 1 && path[n - 1] == '/')
		path[--n] = 0;
	parents(path);
	if (mkdir(path, mode | 0700) < 0 && (stat(path, &st) < 0 || !S_ISDIR(st.st_mode))) {
		errno = EEXIST;
		oops(path, 0);
		return -1;
	}
	return 0;
}

/* fn for path and, below a directory, for everything in it.  Directories are
 * closed while below them, as in find: only so many files can be open. */
int walk(char *path, int recurse, int (*fn)(const char *, struct stat *))
{
	struct stat st;
	struct dirent de;
	u16 n = strlen(path), m;
	long off = 0;
	int fd, r;

	if (stat(path, &st) < 0) {
		oops(path, 0);
		return -1;
	}
	if (fn(path, &st) < 0)
		return -1;
	if (!recurse || !S_ISDIR(st.st_mode))
		return 0;
	for (;; off += sizeof de) {
		if ((fd = open(path, O_RDONLY)) < 0) {
			oops(path, 0);
			return -1;
		}
		lseek(fd, off, 0);
		while ((r = read(fd, &de, sizeof de)) == sizeof de &&
		       (!de.d_ino || !strncmp(de.d_name, ".", DIRSIZ) || !strncmp(de.d_name, "..", DIRSIZ)))
			off += sizeof de;
		close(fd);
		if (r != sizeof de)
			return 0;
		if (n + DIRSIZ + 2 > MAXPATH) {
			oops(path, "path too long");
			return -1;
		}
		m = n;
		if (path[m - 1] != '/')
			path[m++] = '/';
		strncpy(path + m, de.d_name, DIRSIZ);
		path[m + DIRSIZ] = 0;
		walk(path, 1, fn);
		path[n] = 0;
	}
}
