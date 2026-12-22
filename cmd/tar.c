/* tar: POSIX ustar archives, to and from files, disks and pipes.  Reads GNU's
 * and POSIX's long names too.  z: through /bin/gzip. */
#include "../lib/arc/arc.h"

#define REC 10240		/* written in these, as tapes want */
#define NLINK 60

static char buf[REC];
static u16 at, have;		/* in buf */
static int fd, key, vflag, zflag, pflag, kid;
static u8 eof;
static u32 tell, last;		/* blocks read or written; where the zeros at the end began */
static char name[2 * MAXPATH + 2], lname[2 * MAXPATH];
static struct stat self;
static struct { u16 dev, ino; char *name; } links[NLINK];
static u16 nlinks;

static void quit(const char *why)
{
	oops("the archive", why);
	exit(2);
}

/* ---- blocks ---- */

static char *rblock(void)	/* 0 at the end */
{
	int n;
	char *p;
	if (at == have) {
		at = have = 0;
		while (!eof && have < REC && (n = read(fd, buf + have, REC - have)) != 0) {
			if (n < 0) {
				if (have)	/* the end of a disk, perhaps */
					break;
				quit(0);
			}
			have += n;
		}
		if (have < REC)
			eof = 1;
		have &= ~511;
		if (!have)
			return 0;
	}
	p = buf + at;
	at += 512;
	tell++;
	return p;
}

static char *wblock(void)	/* room for one, cleared */
{
	if (at == REC) {
		if (wrall(fd, buf, REC) < 0)
			exit(2);
		at = 0;
	}
	memset(buf + at, 0, 512);
	at += 512;
	tell++;
	return buf + at - 512;
}

static void skip(u32 size)
{
	for (; size; size -= size > 512 ? 512 : size)
		if (!rblock())
			quit("ends too soon");
}

/* ---- headers: name 0, mode 100, uid 108, gid 116, size 124, mtime 136,
 * sum 148, type 156, linkname 157, magic 257, names 265 and 297, device 329 and
 * 337, prefix 345 ---- */

static u32 oct(const char *p, int n)
{
	u32 v = 0;
	while (n && *p == ' ')
		p++, n--;
	for (; n && *p >= '0' && *p <= '7'; n--)
		v = v << 3 | (*p++ - '0');
	return v;
}

static void setoct(char *p, int n, u32 v)	/* n digits, then a 0 */
{
	p[n] = 0;
	while (n--) {
		p[n] = '0' + ((u16)v & 7);
		v >>= 3;
	}
}

static u32 sum(const char *h)
{
	u32 s = 8 * ' ';
	u16 i;
	for (i = 0; i < 512; i++)
		if (i < 148 || i >= 156)
			s += (u8)h[i];
	return s;
}

static int zeros(const char *h)
{
	u16 i;
	for (i = 0; i < 512; i++)
		if (h[i])
			return 0;
	return 1;
}

/* The next member's header, name and lname set: 0 at the end. */
static char *header(void)
{
	char *h, *p, *to;
	u32 size;
	u16 n, k;
	name[0] = lname[0] = 0;
	for (;;) {
		last = tell;
		if (!(h = rblock()) || zeros(h))
			return 0;
		if (oct(h + 148, 8) != sum(h))
			quit(tell == 1 ? "not a tar archive" : "damaged: a header's sum is wrong");
		size = oct(h + 124, 12);
		if (h[124] & 0200)
			quit("holds a file of 8 GB or more");
		if (h[156] == 'L' || h[156] == 'K') {	/* GNU: a long name, or link's */
			to = h[156] == 'L' ? name : lname;
			if (size > 2 * MAXPATH)
				quit("holds a name too long for this system");
			for (n = 0; n < size; n += 512) {
				if (!(h = rblock()))
					quit("ends too soon");
				memcpy(to + n, h, size - n < 512 ? (u16)size - n : 512);
			}
			to[2 * MAXPATH - 1] = 0;
		} else if (h[156] == 'x' && size && size <= 512) {	/* POSIX: "length key=value\n" */
			p = rblock();
			if (!p)
				quit("ends too soon");
			for (n = 0; n < size && (k = atoi(p + n)) && k <= size - n; n += k) {
				char *s = p + n;
				s[k - 1] = 0;
				while (*s && *s != ' ')
					s++;
				to = !strncmp(s, " path=", 6) ? name : !strncmp(s, " linkpath=", 10) ? lname : 0;
				if (to) {
					s = strchr(s, '=') + 1;
					if (strlen(s) >= 2 * MAXPATH)
						quit("holds a name too long for this system");
					strcpy(to, s);
				}
			}
		} else if (h[156] == 'x' || h[156] == 'g')
			skip(size);
		else
			break;
	}
	if (!name[0]) {
		if (!strncmp(h + 257, "ustar", 6) && h[345]) {
			memcpy(name, h + 345, 155);
			name[155] = 0;
			strcat(name, "/");
		}
		n = strlen(name);
		memcpy(name + n, h, 100);
		name[n + 100] = 0;
	}
	if (!lname[0]) {
		memcpy(lname, h + 157, 100);
		lname[100] = 0;
	}
	return h;
}

/* ---- creating ---- */

static int add(const char *path, struct stat *st)
{
	static struct passwd pw;
	static u16 lastuid = 65535;
	const char *s = cleanname((char *)path);
	char *h, *p;
	u32 size = 0;
	u16 n, i, cutat = 0;
	int in = -1, dir = S_ISDIR(st->st_mode), r;

	if (st->st_dev == self.st_dev && st->st_ino == self.st_ino)
		return 0;		/* the archive itself */
	if (!s) {
		if (strcmp(path, "/") && strcmp(path, "./"))
			oops(path, "name has ..: left out");
		return 0;
	}
	n = strlen(s);
	if (n + dir > 100) {		/* the front goes in the prefix */
		for (i = n - 100 - 1 + dir; i < n && (s[i] != '/' || !i); i++)
			;
		if (i >= n - 1 || i > 155) {
			oops(path, "name too long");
			return 0;
		}
		cutat = i + 1;
	}
	if (S_ISREG(st->st_mode)) {
		if ((in = open(path, O_RDONLY)) < 0) {
			oops(path, 0);
			return 0;
		}
		size = st->st_size;
	} else if (!dir && !S_ISCHR(st->st_mode)) {
		oops(path, "not a file: left out");
		return 0;
	}
	h = wblock();
	if (cutat)
		memcpy(h + 345, s, cutat - 1);
	memcpy(h, s + cutat, n - cutat);
	if (dir && s[n - 1] != '/')
		h[n - cutat] = '/';
	h[156] = dir ? '5' : in < 0 ? '3' : '0';
	if (in >= 0 && st->st_nlink > 1) {
		for (i = 0; i < nlinks; i++)
			if (links[i].dev == st->st_dev && links[i].ino == st->st_ino)
				break;
		if (i < nlinks) {
			h[156] = '1';
			strcpy(h + 157, links[i].name);
			size = 0;
		} else if (i < NLINK && n < 100 && (p = malloc(n + 1))) {
			links[i].dev = st->st_dev;
			links[i].ino = st->st_ino;
			links[i].name = strcpy(p, s);
			nlinks++;
		}
	}
	setoct(h + 100, 7, st->st_mode & 07777);
	setoct(h + 108, 7, st->st_uid);
	setoct(h + 116, 7, st->st_gid);
	setoct(h + 124, 11, size);
	setoct(h + 136, 11, st->st_mtime);
	memcpy(h + 257, "ustar\0" "00", 8);
	if (st->st_uid != lastuid) {
		lastuid = st->st_uid;
		if (!getpwuid(lastuid, &pw))
			pw.name[0] = 0;
	}
	strcpy(h + 265, pw.name);
	if (h[156] == '3') {
		setoct(h + 329, 7, st->st_rdev >> 8);
		setoct(h + 337, 7, st->st_rdev & 255);
	}
	setoct(h + 148, 6, sum(h));
	h[155] = ' ';
	if (vflag)
		fdprintf(fd == 1 || zflag ? 2 : 1, "%s\n", path);
	while (size) {
		p = wblock();
		n = size < 512 ? size : 512;
		for (i = 0; i < n; i += r)
			if ((r = read(in, p + i, n - i)) <= 0) {	/* the header has gone: keep to it */
				oops(path, "became shorter, or cannot be read: filled with zeros");
				close(in);
				for (size -= n; size; size -= size < 512 ? size : 512)
					wblock();
				return 0;
			}
		size -= n;
	}
	if (in >= 0)
		close(in);
	return 0;
}

static void finish(void)
{
	wblock();
	wblock();
	while (at < REC)
		wblock();
	if (wrall(fd, buf, REC) < 0)
		exit(2);
}

/* ---- reading ---- */

static void list(const char *h)
{
	u32 size = oct(h + 124, 12);
	u16 mode = oct(h + 100, 8);
	char who[40];
	int i;
	char t = h[156];
	if (!vflag) {
		printf("%s\n", name);
		return;
	}
	putchar(t == '5' ? 'd' : t == '2' ? 'l' : t == '1' ? 'h' : t == '3' ? 'c' : t == '4' ? 'b' : '-');
	for (i = 8; i >= 0; i--)
		putchar(i == 6 && mode & S_ISUID ? 's' : i == 3 && mode & S_ISGID ? 's' :
			mode >> i & 1 ? "xwr"[i % 3] : '-');
	if (h[265])
		sprintf(who, "%.16s", h + 265);
	else
		sprintf(who, "%lu", oct(h + 108, 8));
	printf(" %-8s %8lu %.20s %s", who, size, timestr(oct(h + 136, 12)) + 4, name);
	if (t == '1')
		printf(" link to %s", lname);
	else if (t == '2')
		printf(" -> %s", lname);
	printf("\n");
}

static void extract(char *h)
{
	char *to = cleanname(name), *p, *from;
	u32 size = oct(h + 124, 12), mtime = oct(h + 136, 12);
	u16 mode = oct(h + 100, 8) & 07777, uid = oct(h + 108, 8), gid = oct(h + 116, 8);
	char t = h[156];
	u16 n;
	int out = -1, root = !geteuid();

	if (!pflag) {
		unsigned m = umask(0);
		umask(m);
		mode &= 0777 & ~m;
	}
	if (!to) {
		if (strcmp(name, "./") && strcmp(name, "."))
			oops(name, "would go outside this directory: not extracted");
		skip(size);
		return;
	}
	if (vflag)
		printf("%s\n", name);
	if (t == '5' || (!t && name[strlen(name) - 1] == '/')) {
		if (outdir(to, mode) >= 0 && root && pflag) {
			chown(to, uid, gid);
			chmod(to, mode);
		}
		skip(size);
		return;
	}
	if (t == '1') {
		from = cleanname(lname);
		if (from && strcmp(from, to) && (out = outfile(to, 1)) >= 0) {
			close(out);
			unlink(to);
			if (link(from, to) < 0)
				oops(to, 0);
		}
		skip(size);
		return;
	}
	if (t == '3' && root) {
		if ((out = outfile(to, 1)) >= 0) {
			close(out);
			unlink(to);
			if (mknod(to, S_IFCHR | mode, (u16)oct(h + 329, 8) << 8 | (u16)oct(h + 337, 8)) < 0)
				oops(to, 0);
			else
				chown(to, uid, gid);
		}
		return;
	}
	if (t && t != '0' && t != '7') {
		oops(to, t == '2' ? "a symbolic link: not extracted" : t == '3' ? "a device: only root can make it" :
		     "not a file: not extracted");
		skip(size);
		return;
	}
	out = outfile(to, 1);
	while (size) {
		if (!(p = rblock()))
			quit("ends too soon");
		n = size < 512 ? size : 512;
		if (!arc_bad && out >= 0) {	/* several at once, if they are here */
			while (n < size && at < have && !(n & 511)) {
				u16 k = size - n < 512 ? (u16)(size - n) : 512;
				at += 512;
				tell++;
				n += k;
			}
			wrall(out, p, n);
		}
		size -= n;
	}
	if (out >= 0) {
		if (root && pflag)
			chown(to, uid, gid);	/* before the mode: it clears set-uid */
		outdone(to, out, mode, mtime);
	}
	if (arc_bad)
		exit(2);
}

/* ---- gzip, as a filter on the archive ---- */

static void filter(int reading)
{
	int p[2];
	if (pipe(p) < 0 || (kid = fork()) < 0) {
		oops("gzip", 0);
		exit(2);
	}
	if (!kid) {
		dup2(reading ? fd : p[0], 0);
		dup2(reading ? p[1] : fd, 1);
		for (fd = 3; fd < 32; fd++)
			close(fd);
		execl("/bin/gzip", "gzip", reading ? "-dc" : "-cf", (char *)0);
		oops("/bin/gzip", 0);
		_exit(1);
	}
	close(fd);
	close(p[reading]);
	fd = p[!reading];
}

int main(int argc, char **argv)
{
	char path[MAXPATH], *file = 0, *s, *h;
	int i = 1, st, w;
	long end;

	prog = "tar";
	s = argc > 1 ? argv[i++] : "";
	if (*s == '-')
		s++;
	pflag = !geteuid();
	for (; *s; s++)
		switch (*s) {
		case 'c': case 't': case 'x': case 'r':
			if (key)
				goto usage;
			key = *s;
			break;
		case 'v': vflag = 1; break;
		case 'z': zflag = 1; break;
		case 'p': pflag = 1; break;
		case 'o': pflag = 0; break;
		case 'f':
			if (i == argc)
				goto usage;
			file = argv[i++];
			break;
		default: goto usage;
		}
	if (!key || ((key == 'c' || key == 'r') && i == argc) || (key == 'r' && (zflag || !file))) {
usage:
		fdprintf(2, "usage: tar {c|r|t|x}[opvz][f archive] [-C directory] [file...]\n"
			    "c create  r add  t list  x extract\n");
		return 2;
	}
	if (file && !strcmp(file, "-"))
		file = 0;
	if (!file) {
		fd = key == 'c';
		if (isatty(fd)) {
			oops("the archive", "not from or to a terminal: name it with f");
			return 2;
		}
	} else if ((s = strrchr(file, '/') ? strrchr(file, '/') + 1 : file), key == 'c' && !namefits(file)) {
		oops(file, "longer than the 14 characters a name can have here");
		return 2;
	} else if ((fd = open(file, key == 'c' ? O_RDWR | O_CREAT | O_TRUNC : key == 'r' ? O_RDWR : O_RDONLY, 0666)) < 0) {
		oops(file, 0);
		return 2;
	}
	if (fstat(fd, &self) < 0 || !S_ISREG(self.st_mode))
		self.st_ino = 0;
	if (key == 'c' || key == 'r') {
		if (key == 'r') {	/* over the zeros at the end */
			while ((h = header()))
				skip(oct(h + 124, 12));
			end = last / 20 * REC;
			at = last % 20 * 512;	/* the last record, written again */
			lseek(fd, end, 0);
			if (at && read(fd, buf, at) != (int)at)
				quit("ends too soon");
			lseek(fd, end, 0);
		}
		if (zflag)
			filter(0);
		for (; i < argc; i++) {
			if (!strcmp(argv[i], "-C") && i + 1 < argc) {
				if (chdir(argv[++i]) < 0) {
					oops(argv[i], 0);
					return 2;
				}
				continue;
			}
			if (strlen(argv[i]) >= MAXPATH) {
				oops(argv[i], "name too long");
				continue;
			}
			strcpy(path, argv[i]);
			walk(path, 1, add);
		}
		finish();
	} else {
		if (!zflag && S_ISREG(self.st_mode)) {	/* gzip's, and nobody said */
			if (read(fd, buf, 2) == 2 && buf[0] == 0x1f && (u8)buf[1] == 0x8b)
				zflag = 1;
			lseek(fd, 0, 0);
		}
		if (zflag)
			filter(1);
		while (i + 1 < argc && !strcmp(argv[i], "-C")) {
			if (chdir(argv[i + 1]) < 0) {
				oops(argv[i + 1], 0);
				return 2;
			}
			i += 2;
		}
		while ((h = header())) {
			if (!wanted(argv + i, name))
				skip(oct(h + 124, 12));
			else if (key == 'x')
				extract(h);
			else {
				list(h);
				skip(oct(h + 124, 12));
			}
		}
		while (zflag && rblock())	/* so that gzip can finish */
			;
	}
	close(fd);
	if (kid > 0) {
		while ((w = wait(&st)) >= 0 && w != kid)
			;
		if (w == kid && st) {
			oops("the archive", "gzip failed");
			return 2;
		}
	}
	return arc_rc;
}
