/* gzip, gunzip, zcat (by argv[0]): RFC 1952. */
#include "../lib/arc/arc.h"

static int dflag, cflag, kflag, fflag, tflag, vflag, nflag, level = 6;

static int compress(const char *name, u32 mtime)
{
	static const u8 h[10] = { 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3 };
	u8 b[10];
	u16 i;
	memcpy(b, h, sizeof b);
	if (name && !nflag) {
		b[3] = 8;
		set4(b + 4, mtime);
	}
	crcstart();
	putstart();
	for (i = 0; i < sizeof b; i++)
		putb(b[i]);
	if (b[3])
		do
			putb(*name);
		while (*name++);
	deflate(level);
	set4(b, crcvalue());
	set4(b + 4, arc_size);
	for (i = 0; i < 8; i++)
		putb(b[i]);
	putflush();
	return arc_bad;
}

/* All the members of arc_ifd.  Anything else after the first is ignored. */
static int expand(const char *what)
{
	u8 b[10];
	const char *e;
	u16 n;
	u32 total = 0;
	inopen(arc_ifd);
	for (n = 0;; n = 1) {
		b[0] = inb();
		if (n && arc_short)
			break;
		if (b[0] != 0x1f || inb() != 0x8b) {
			if (n) {
				if (b[0])
					fdprintf(2, "%s: %s: what follows the data was ignored\n", prog, what);
				break;
			}
			oops(what, arc_short ? "ends too soon" : "not in gzip format");
			return 1;
		}
		inbuf(b, 8);
		if (b[0] != 8 || b[1] & 0xe0) {
			oops(what, "compressed in an unknown way");
			return 1;
		}
		if (b[1] & 4)
			for (n = inb(), n |= inb() << 8; n && !arc_short; n--)
				inb();
		if (b[1] & 8)
			while (inb())
				;
		if (b[1] & 16)
			while (inb())
				;
		if (b[1] & 2)
			inb(), inb();
		crcstart();
		if (!(e = inflate())) {
			if (inbuf(b, 8) != 8)
				e = "ends too soon";
			else if (get4(b) != crcvalue() || get4(b + 4) != arc_size)
				e = "its check is wrong: the data is damaged";
		}
		if (e) {
			oops(what, e);
			return 1;
		}
		total += arc_size;
	}
	arc_size = total;
	return 0;
}

static void one(char *name)
{
	char to[MAXPATH], in[MAXPATH];
	struct stat st, o;
	int n = strlen(name), err;
	char *b, *dot;

	arc_bad = 0;
	if (!strcmp(name, "-")) {
		arc_ifd = 0;
		arc_ofd = tflag ? -1 : 1;
		if (!dflag && !fflag && isatty(1)) {
			oops("stdout", "compressed data is not for a terminal");
			return;
		}
		if (dflag)
			expand("stdin");
		else
			compress(0, 0);
		return;
	}
	if (n + 5 > MAXPATH) {
		oops(name, "name too long");
		return;
	}
	strcpy(in, name);
	if (dflag && stat(in, &st) < 0)
		strcat(in, ".gz");
	if ((arc_ifd = open(in, O_RDONLY)) < 0) {
		oops(name, 0);
		return;
	}
	fstat(arc_ifd, &st);
	if (S_ISDIR(st.st_mode)) {
		oops(name, "is a directory");
		goto out;
	}
	strcpy(to, in);
	b = strrchr(to, '/');
	b = b ? b + 1 : to;
	dot = strrchr(b, '.');
	if (tflag || cflag) {
		arc_ofd = tflag ? -1 : 1;
		if (cflag && !dflag && !fflag && isatty(1)) {
			oops("stdout", "compressed data is not for a terminal");
			goto out;
		}
	} else {
		if (!S_ISREG(st.st_mode)) {
			oops(name, "not a file: use -c");
			goto out;
		}
		if (dflag) {
			if (!dot || dot == b || (strcmp(dot, ".gz") && strcmp(dot, ".tgz"))) {
				oops(in, "does not end in .gz or .tgz: use -c");
				goto out;
			}
			strcpy(dot, dot[1] == 't' ? ".tar" : "");
		} else {
			if (dot && (!strcmp(dot, ".gz") || !strcmp(dot, ".tgz"))) {
				oops(in, "is compressed already");
				goto out;
			}
			strcat(b, ".gz");
		}
		if (strlen(b) > DIRSIZ) {	/* it would be cut, perhaps to this file */
			oops(b, "longer than the 14 characters a name can have: use -c");
			goto out;
		}
		if (stat(to, &o) >= 0 && o.st_dev == st.st_dev && o.st_ino == st.st_ino) {
			oops(to, "is the same file");
			goto out;
		}
		if ((arc_ofd = outfile(to, fflag)) < 0) {
			arc_rc = 1;
			goto out;
		}
	}
	err = dflag ? expand(in) : compress(basename(in), st.st_mtime);
	err |= arc_bad;
	if (!tflag && !cflag) {
		if (err) {
			close(arc_ofd);
			unlink(to);
			goto out;
		}
		outdone(to, arc_ofd, st.st_mode & 0777, st.st_mtime);
		if (!geteuid())
			chown(to, st.st_uid, st.st_gid);
		if (!kflag && unlink(in) < 0)
			oops(in, 0);
	}
	if (vflag && !err) {
		u32 a = dflag ? st.st_size : arc_packed, t = arc_size;
		fdprintf(2, "%s: ", in);
		if (tflag)
			fdprintf(2, "OK, ");
		fdprintf(2, "%lu bytes%s, %lu compressed", t, dflag ? "" : " read", a);
		if (t)
			fdprintf(2, ", %lu%%", t < 40000000 ? a * 100 / t : a / (t / 100));
		fdprintf(2, "\n");
	}
out:
	close(arc_ifd);
}

int main(int argc, char **argv)
{
	int c;
	prog = basename(argv[0]);
	if (!strcmp(prog, "gunzip"))
		dflag = 1;
	if (!strcmp(prog, "zcat"))
		dflag = cflag = 1;
	while ((c = getopt(argc, argv, "dckftvn123456789")) != -1)
		switch (c) {
		case 'd': dflag = 1; break;
		case 'c': cflag = 1; break;
		case 'k': kflag = 1; break;
		case 'f': fflag = 1; break;
		case 't': tflag = dflag = 1; break;
		case 'v': vflag = 1; break;
		case 'n': nflag = 1; break;
		case '?':
			fdprintf(2, "usage: %s [-cdfkntv] [-1 to -9] [file...]\n", prog);
			return 1;
		default: level = c - '0';
		}
	crcinit(32);
	if (optind == argc)
		one("-");
	for (; optind < argc; optind++)
		one(argv[optind]);
	return arc_rc;
}
