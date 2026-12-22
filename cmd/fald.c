/* fald: the file access listener, so that other DECnet nodes can reach
 * this system's files: VMS's DIRECTORY, TYPE, COPY, DELETE and RENAME
 * with PDPOS::, PathNoWorks's and cppdecnet's tools, and dncopy and
 * mount from another pdp11_os.
 *
 *	fald [-f] [-d tracefile] [-g guest]
 *
 * Object 17, in DAP, with dncopy's message code.  A connection names an
 * account, NODE"user password"::, which is checked as login checks it
 * (VMS sends both in capitals: the name is taken in lower case, and the
 * password as sent or in lower case).  The connection then runs as that
 * user, from the home directory, so the user's own permissions decide.
 * Without an account it is refused, unless -g names an account to use.
 *
 * Names are Unix paths, or VMS ones: [DIR.SUB]NAME.TYP;1 from /, [.SUB]
 * from the home directory; a device and a version are ignored, and names
 * match in any case.  Wildcards * and % (or ?).
 *
 * Files go in record mode: text as a record a line, other files as 512
 * byte records, the last padded, with the exact size in the attributes.
 * Files come in as records, VFC's fixed part dropped, or as the disk blocks
 * VMS COPY sends, unpacked (see unblock).  VMS is told names in its own
 * form, [DIR], NAME.TYP;1, which it parses: a Unix path it cannot.
 * The sequences are cppdecnet's FAL's (from PyDECnet's), with the above
 * found against VMS V6.2: DIR, TYPE, COPY in, DIFFERENCES, RENAME, DELETE.
 * -f stays in the foreground, and traces; -d traces to a file. */
#define DAPLIB
#define DAPSERVER
#include "dncopy.c"
#include <signal.h>
#include <time.h>
#include <sys/wait.h>
#include <sys/abi.h>

#include <libc.h>

/* status MACCODEs */
#define MAC_UNSUPPORTED 2
#define MAC_OPEN 4
#define MAC_XFER 5
#define MAC_CLOSE 7
#define MAC_SYNC 10
/* RMS MICCODEs */
#define RMS_DNF 040
#define RMS_EOF 047
#define RMS_FEX 055
#define RMS_FNF 062
#define RMS_FNM 063
#define RMS_PRV 0125
#define RMS_WER 0163
/* Access Complete functions */
#define AC_RESPONSE 2
#define AC_PURGE 3
#define AC_EOS 4

static char home[40];
static int rbufsiz = 512, v7, vms;	/* DAP 7; the requester is VMS */
static struct attr rq;		/* the Attributes before an Access */
static int haverq;
static u8 disp[3];		/* the Access's display field */
static char spec[256];
static char partial[200];	/* a file being made, until it is closed */

static void unpartial(void)
{
	if (partial[0])
		unlink(partial);
}

#define DISP(bit) (disp[(bit) / 7] >> (bit) % 7 & 1)
#define D_MAIN 0
#define D_DATE 4
#define D_PROT 5
#define D_NAME 8

/* ---- sending ---- */

static void status(int mac, int mic)
{
	begin(T_STATUS);
	b2(mac << 12 | mic);
	sendmsg1();
}

static void ack(void)
{
	begin(T_ACK);
	sendmsg1();
}

static void done(void)
{
	begin(T_COMPLETE);
	b1(AC_RESPONSE);
	sendmsg1();
}

static void sname(int type, const char *s)
{
	u8 bit[1];
	bit[0] = type;
	begin(T_NAME);
	ex(bit, 1);
	image(s, strlen(s));
	sendmsg1();
}

static void imgint(unsigned long v)
{
	u8 b[4];
	int k = 0;
	do
		b[k++] = v, v >>= 8;
	while (v && k < 4);
	image(b, k);
}

/* A file as DAP describes it: text as variable records with implied line
 * ends, anything else as fixed 512 byte records. */
static void sattr(struct stat *st, int text)
{
	static const u8 tm[] = { 0, 1, 2, 3, 4, 6, 17, 18, 19 };
	static const u8 bm[] = { 0, 1, 2, 4, 5, 6, 17, 18, 19 };
	u8 bit[1];
	unsigned long blocks = st->st_size / BLK + 1;
	begin(T_ATTR);
	ex(text ? tm : bm, sizeof tm);
	bit[0] = text ? DT_ASCII : DT_IMAGE;
	ex(bit, 1);
	b1(0);				/* sequential */
	b1(text ? FB_VAR : FB_FIX);
	if (text) {
		bit[0] = RAT_CR;
		ex(bit, 1);
	}
	b2(BLK);			/* bls */
	if (!text)
		b2(BLK);		/* mrs */
	imgint((st->st_size + BLK - 1) / BLK);	/* alq */
	imgint(blocks);			/* hbk */
	imgint(blocks);			/* ebk */
	b2(st->st_size % BLK);		/* ffb */
	sendmsg1();
}

/* "04-DEC-26 09:31:12" */
static void dapdate(char *b, time_t t)
{
	static const char *const mon[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
		"JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
	struct tm tm;
	localtime_r(&t, &tm);
	sprintf(b, "%02d-%s-%02d %02d:%02d:%02d", tm.tm_mday, mon[tm.tm_mon],
		tm.tm_year % 100, tm.tm_hour, tm.tm_min, tm.tm_sec);
}

static void sdate(struct stat *st)
{
	static const u8 menu[] = { 0, 1 };	/* created, revised */
	char d[24];
	begin(T_DATE);
	ex(menu, 2);
	dapdate(d, st->st_mtime);
	memcpy(tb + tlen, d, 18);
	tlen += 18;
	memcpy(tb + tlen, d, 18);
	tlen += 18;
	sendmsg1();
}

/* Deny bits, VMS's way: read, write, execute, delete (with write). */
static unsigned deny(unsigned m)
{
	return (m & 4 ? 0 : 1) | (m & 2 ? 0 : 2 | 8) | (m & 1 ? 0 : 4);
}

static void sprot(struct stat *st)
{
	static const u8 menu[] = { 0, 2, 3, 4 };
	struct passwd pw;
	char owner[16];
	u8 bits[4];
	int i, k, d, b;
	if (getpwuid(st->st_uid, &pw))
		strcpy(owner, pw.name);
	else
		sprintf(owner, "%u", st->st_uid);
	begin(T_PROT);
	ex(menu, 4);
	image(owner, strlen(owner));
	for (i = 2; i >= 0; i--) {	/* owner, group, world */
		d = deny(st->st_mode >> 3 * i & 7);
		for (k = 0, b = 0; b < 4; b++)
			if (d >> b & 1)
				bits[k++] = b;
		if (k)
			ex(bits, k);
		else
			ex0();
	}
	sendmsg1();
}

/* ---- names ---- */

static int wild(const char *s) { return strpbrk(s, "*%?") != 0; }

/* VMS and shell wildcards, in any case. */
static int match(const char *p, const char *s)
{
	for (; *p; p++, s++) {
		if (*p == '*') {
			while (p[1] == '*')
				p++;
			if (!p[1])
				return 1;
			for (; *s; s++)
				if (match(p + 1, s))
					return 1;
			return 0;
		}
		if (!*s || (*p != '%' && *p != '?' && tolower((unsigned char)*p) != tolower((unsigned char)*s)))
			return 0;
	}
	return !*s;
}

/* The entries of a directory, sorted. */
#define NENT 160
static char ents[NENT][DIRSIZ + 1];
static int nents;

static int cmpent(const void *a, const void *b) { return strcmp(a, b); }

static int readdir1(const char *dir)
{
	struct direct *de;
	DIR *d = opendir(dir);
	nents = 0;
	if (!d)
		return -1;
	/* Names of an ext mount longer than DIRSIZ are not served: an RMS
	 * name is short, and the buffers here are sized for this system's. */
	while ((de = readdir(d)))
		if (de->d_namlen <= DIRSIZ && nents < NENT && strcmp(de->d_name, ".") && strcmp(de->d_name, ".."))
			strcpy(ents[nents++], de->d_name);
	closedir(d);
	qsort(ents, nents, sizeof ents[0], cmpent);
	return 0;
}

/* name in dir, as it is or in another case; 0 if none. */
static const char *lookup(const char *dir, const char *name)
{
	static char b[DIRSIZ + 1];
	char p[200];
	struct stat st;
	int i;
	sprintf(p, "%s/%s", dir, name);
	if (stat(p, &st) == 0) {
		strncpy(b, name, DIRSIZ);
		b[DIRSIZ] = 0;
		return b;
	}
	if (readdir1(dir) < 0)
		return 0;
	for (i = 0; i < nents; i++)
		if (!strcasecmp(ents[i], name))
			return strcpy(b, ents[i]);
	return 0;
}

static int isdir(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
}

/* A spec: the directory it is in, found, and the last part as given.
 * 0, or the RMS code for what is wrong. */
static int split(const char *s, char *dir, char *last)
{
	char comps[16][DIRSIZ + 1], t[256], *q, *c;
	int n = 0, i, rel;
	const char *f;

	if ((f = strstr(s, "::")))
		s = f + 2;
	strncpy(t, s, sizeof t - 1);
	t[sizeof t - 1] = 0;
	if ((q = strchr(t, ';')))
		*q = 0;
	if ((q = strpbrk(t, "[<"))) {		/* DEV:[DIR.SUB]NAME */
		char close = *q == '[' ? ']' : '>', *e = strchr(q, close);
		if (!e)
			return RMS_FNM;
		*e = 0;
		strcpy(last, e + 1);
		q++;
		rel = *q == '.';
		for (c = strtok(q, "."); c; c = strtok(0, ".")) {
			if (!strcmp(c, "000000"))
				continue;
			if (!strcmp(c, "-") || n == 16 || strlen(c) > DIRSIZ)
				return RMS_FNM;
			strcpy(comps[n++], c);
		}
	} else {
		c = t;
		if ((q = strchr(t, ':')) && (!strchr(t, '/') || strchr(t, '/') > q))
			c = q + 1;	/* DEV:NAME */
		rel = *c != '/';
		q = strrchr(c, '/');
		strcpy(last, q ? q + 1 : c);
		if (q) {
			*q = 0;
			for (q = strtok(c, "/"); q; q = strtok(0, "/")) {
				if (!strcmp(q, "."))
					continue;
				if (n == 16 || strlen(q) > DIRSIZ)
					return RMS_FNM;
				strcpy(comps[n++], q);
			}
		}
	}
	strcpy(dir, rel ? home : "");
	for (i = 0; i < n; i++) {
		const char *real;
		if (!strcmp(comps[i], "..")) {
			if ((q = strrchr(dir, '/')))
				*q = 0;
			continue;
		}
		if (!(real = lookup(dir[0] ? dir : "/", comps[i])))
			return RMS_DNF;
		strcat(dir, "/");
		strcat(dir, real);
		if (!isdir(dir))
			return RMS_DNF;
	}
	if (!dir[0])
		strcpy(dir, "/");
	/* "*.*" is everything; "NAME." a name with no type */
	if (!strcmp(last, "*.*"))
		strcpy(last, "*");
	else if ((q = strchr(last, '.')) && !q[1])
		*q = 0;
	/* Names here are at most 14 characters: keep the extension, and
	 * shorten what comes before it, as dncopy does. */
	if (strlen(last) > DIRSIZ && !wild(last)) {
		int e = (q = strrchr(last, '.')) && strlen(q) <= 5 ? (int)strlen(q) : 0;
		memmove(last + DIRSIZ - e, last + strlen(last) - e, e + 1);
		last[DIRSIZ] = 0;
	}
	return 0;
}

static void join(char *out, const char *dir, const char *name)
{
	sprintf(out, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", name);
}

/* What spec names, into ents[]: n, or -RMS code.  A directory named on
 * its own is everything in it, when dirs. */
static int find(char *dir, char *last, int dirs)
{
	char p[200], pat[DIRSIZ * 4];
	const char *real;
	int e, i, k = 0;
	struct stat st;
	if ((e = split(spec, dir, last)))
		return -e;
	if (!last[0] || (dirs && !wild(last) && (real = lookup(dir, last)) &&
			 (join(p, dir, real), isdir(p)))) {
		if (last[0])
			strcpy(dir, p);
		strcpy(last, "*");
	}
	if (!wild(last)) {
		if (!(real = lookup(dir, last)))
			return 0;
		strcpy(ents[0], real);
		join(p, dir, real);
		return stat(p, &st) == 0 && (dirs || (st.st_mode & S_IFMT) != S_IFDIR);
	}
	strcpy(pat, last);
	if (readdir1(dir) < 0)
		return -RMS_DNF;
	for (i = 0; i < nents; i++) {
		if (ents[i][0] == '.' && pat[0] != '.')
			continue;
		if (!match(pat, ents[i]))
			continue;
		join(p, dir, ents[i]);
		if (!dirs && isdir(p))
			continue;
		if (access(p, 4) != 0)	/* what you cannot read, you cannot see */
			continue;
		if (k != i)
			strcpy(ents[k], ents[i]);
		k++;
	}
	return k;
}

/* A resultant name, in the requester's own syntax: VMS parses what it
 * gets back, and a Unix path ("/etc/motd") is to it a syntax error, so it
 * gets the spec it sent, with the file's name for a wildcard. */
static void sres(const char *given, const char *file)
{
	char b[300];
	const char *cut = given, *q;
	for (q = given; *q; q++)
		if (strchr("]>/:", *q))
			cut = q + 1;
	if (file && wild(cut)) {
		memcpy(b, given, cut - given);
		strcpy(b + (cut - given), file);
	} else
		strcpy(b, given);
	sname(N_FILESPEC, b);
}

/* A directory's name, for a listing: VMS joins it to each file's and
 * parses the result, so it gets [ETC] or [000000], not /etc/. */
static void sdir(const char *dir)
{
	char b[220], *q;
	if (vms || strpbrk(spec, "[<")) {
		if (!strcmp(dir, "/"))
			strcpy(b, "[000000]");
		else {
			sprintf(b, "[%s]", dir + 1);
			for (q = b; *q; q++)
				*q = *q == '/' ? '.' : toupper((unsigned char)*q);
		}
	} else
		sprintf(b, "%s%s", dir, strcmp(dir, "/") ? "/" : "");
	sname(N_DIRNAME, b);
}

/* A file's name in a listing.  VMS parses it with the directory's, and
 * wants NAME.TYPE;VERSION, a subdirectory as NAME.DIR;1: given a bare
 * "net" it lists a few and fails.  Others get the name, a directory with
 * a slash, as cppdecnet's FAL does. */
static void sfile(const char *name, int isdir)
{
	char b[DIRSIZ + 8], *q;
	if (vms || strpbrk(spec, "[<")) {
		sprintf(b, "%s%s;1", name, isdir ? ".DIR" : strchr(name, '.') ? "" : ".");
		for (q = b; *q; q++)
			*q = toupper((unsigned char)*q);
	} else
		sprintf(b, "%s%s", name, isdir ? "/" : "");
	sname(N_FILENAME, b);
}

/* ---- the binary test, as cppdecnet's ---- */

static int binary(const char *p)
{
	u8 b[BLK];
	int f = open(p, O_RDONLY), n, i;
	if (f < 0)
		return 0;
	n = read(f, b, sizeof b);
	close(f);
	for (i = 0; i < n; i++)
		if (b[i] < 32 && !strchr("\t\n\r\f\v\b\033", b[i]))
			return 1;
	return 0;
}

/* Text, as the requester's attributes ask, for a file that is text. */
static int astext(const char *p)
{
	if (binary(p))
		return 0;
	if (!haverq || !(rq.menu[0] & (1 << M_DATATYPE | 1 << M_RFM | 1 << M_RAT)))
		return 1;		/* no preference */
	if (rq.menu[0] & 1 << M_RAT && rq.rat & (1 << RAT_CR | 1 << RAT_FTN | 1 << RAT_PRN))
		return 1;
	if (rq.menu[0] & 1 << M_RFM && rq.rfm != FB_FIX)
		return 1;
	return !(rq.menu[0] & 1 << M_DATATYPE && rq.dt & 1 << DT_IMAGE);
}

/* ---- the operations ---- */

static void directory(void)
{
	char dir[200], last[64], p[200];
	struct stat st;
	int n = find(dir, last, 1), i;
	if (n < 0)
		status(MAC_OPEN, -n);
	else if (!n && !wild(last))
		status(MAC_OPEN, RMS_FNF);
	else {
		sname(N_VOLNAME, "");
		sdir(dir);
		for (i = 0; i < n; i++) {
			join(p, dir, ents[i]);
			if (stat(p, &st) < 0)
				continue;
			sfile(ents[i], (st.st_mode & S_IFMT) == S_IFDIR);
			if (DISP(D_MAIN))
				sattr(&st, (st.st_mode & S_IFMT) != S_IFDIR && !binary(p));
			if (DISP(D_DATE))
				sdate(&st);
			if (DISP(D_PROT))
				sprot(&st);
			if (v7)
				ack();
		}
	}
	done();				/* error or not, as cppdecnet's */
}

static void data(unsigned long rec, const u8 *p, int n)
{
	(void)rec;
	begin(T_DATA);
	image("", 0);			/* record number: none */
	memcpy(tb + tlen, p, n);
	tlen += n;
	sendmsg1();
}

/* Send one file's records. */
static int records(const char *path, int text)
{
	static u8 buf[BLK], line[MSGMAX];
	int f = open(path, O_RDONLY), n, i, k = 0;
	int max = (rbufsiz < MSGMAX ? rbufsiz : MSGMAX) - 16;
	if (f < 0)
		return -1;
	if (max > (int)sizeof line)
		max = sizeof line;
	while ((n = read(f, buf, BLK)) > 0) {
		if (!text) {
			memset(buf + n, 0, BLK - n);	/* fixed records: padded */
			data(0, buf, BLK);
			continue;
		}
		for (i = 0; i < n; i++) {
			if (buf[i] == '\n') {
				if (k && line[k - 1] == '\r')
					k--;
				data(0, line, k);
				k = 0;
			} else {
				if (k == max) {		/* a very long line: in parts */
					data(0, line, k);
					k = 0;
				}
				line[k++] = buf[i];
			}
		}
	}
	if (text && k)
		data(0, line, k);
	close(f);
	return 0;
}

/* After the data: end of stream, then close.  0 if all is well. */
static int closing(void)
{
	int t;
	for (;;) {
		t = next();
		if (t != T_COMPLETE) {
			status(MAC_SYNC, t);
			return -1;
		}
		if (m.n >= 1 && m.b[0] == AC_EOS) {
			done();
			continue;
		}
		return 0;
	}
}

static void get(void)
{
	char dir[200], last[64], p[200];
	struct stat st;
	int n = find(dir, last, 0), i, w = wild(last), t, text;
	static char names[NENT][DIRSIZ + 1];

	if (n < 0) {
		status(MAC_OPEN, -n);
		return;
	}
	if (!n && !w) {
		status(MAC_OPEN, RMS_FNF);
		return;
	}
	memcpy(names, ents, sizeof names);	/* lookups below reuse ents */
	if (w && n) {
		sname(N_VOLNAME, "");
		sdir(dir);
	}
	for (i = 0; i < n; i++) {
		join(p, dir, names[i]);
		if (stat(p, &st) < 0)
			continue;
		text = astext(p);
		if (w)
			sfile(names[i], 0);
		sattr(&st, text);
		if (DISP(D_DATE))
			sdate(&st);
		if (DISP(D_PROT))
			sprot(&st);
		if (!w && DISP(D_NAME))
			sres(spec, 0);
		ack();
		t = next();		/* connect to read it, or close to skip */
		if (t == T_COMPLETE)
			continue;
		if (t != T_CONTROL || m.n < 1 || m.b[0] != C_CONNECT) {
			status(MAC_SYNC, t);
			return;
		}
		ack();
		t = next();
		if (t != T_CONTROL || m.n < 1 || m.b[0] != C_GET) {
			status(MAC_SYNC, t);
			return;
		}
		{			/* record access: only sequential */
			u8 menu[3] = { 0 };
			rp = m.b + 1, re = m.b + m.n;
			rex(menu);
			if (menu[0] & 1 && rp < re && *rp != RB_SEQF) {
				status(MAC_UNSUPPORTED, 0422);
				return;
			}
		}
		if (records(p, text) < 0) {
			status(MAC_OPEN, RMS_PRV);
			return;
		}
		status(MAC_XFER, RMS_EOF);
		if (closing() < 0)
			return;
	}
	done();
}

/* ---- block mode ---- */

/* A VMS COPY to a node it takes for VMS sends the file's disk blocks, not
 * its records: RMS's own layout.  They are kept in a file in /tmp as they
 * come, and made into a Unix file at the close, a block at a time, as
 * cppdecnet's FAL does it whole: variable length records (a count word,
 * the data, padded to a word; a count of all ones ends the block) become
 * lines, or bare records if they carry no line ends; VFC's fixed part is
 * dropped; stream text loses the CR before each LF; anything else is
 * copied.  All cut at the exact size the attributes give. */
#define FB_STM 4
#define M_FSZ 8
static int rawfd;
static long rawpos, rawend;
static u8 rawbuf[BLK];

static int rawget(void)
{
	if (rawpos >= rawend)
		return -1;
	if (rawpos % BLK == 0 && read(rawfd, rawbuf, BLK) <= 0)
		return -1;
	return rawbuf[rawpos++ % BLK];
}

static u8 obuf[BLK];
static int olen, ofd, oerr;

static void put(int c)
{
	obuf[olen++] = c;
	if (olen == BLK) {
		if (write(ofd, obuf, olen) != olen)
			oerr = 1;
		olen = 0;
	}
}

/* 0, or -1 if the target could not be written. */
static int unblock(int raw, long end, int to, struct attr *a, int lines)
{
	int rfm = a->menu[0] & 1 << M_RFM ? a->rfm : FB_FIX, c, lo, hi, cr = 0;
	unsigned n, i, hdr = rfm == FB_VFC ? (a->menu[1] & 1 << (M_FSZ - 7) && a->fsz ? a->fsz : 2) : 0;
	rawfd = raw, rawpos = 0, rawend = end;
	ofd = to, olen = oerr = 0;
	lseek(raw, 0L, SEEK_SET);
	if (rfm == FB_VAR || rfm == FB_VFC) {
		for (;;) {
			if (rawpos & 1 && rawget() < 0)
				break;
			if ((lo = rawget()) < 0 || (hi = rawget()) < 0)
				break;
			n = lo | hi << 8;
			if (n == 0xffff) {	/* the rest of the block is unused */
				while (rawpos % BLK && rawget() >= 0)
					;
				continue;
			}
			for (i = 0; i < n && (c = rawget()) >= 0; i++)
				if (i >= hdr)
					put(c);
			if (i < n)
				break;		/* cut short: dropped */
			if (lines)
				put('\n');
		}
	} else
		while ((c = rawget()) >= 0) {
			if (rfm == FB_STM && cr && c != '\n')
				put('\r');
			if (!(cr = rfm == FB_STM && c == '\r'))
				put(c);
		}
	if (cr)
		put('\r');
	if (olen && write(ofd, obuf, olen) != olen)
		oerr = 1;
	return oerr ? -1 : 0;
}

static void create(void)
{
	char dir[200], last[64], p[200];
	const char *real;
	int e = split(spec, dir, last), f, t, astxt, raw = -1;
	long lim = -1, written = 0, rawsize = 0, vbn = 1;
	int vfc = 0;		/* a VFC record's fixed part, sent before its data */
	char rawname[24];

	if (e) {
		status(MAC_OPEN, e);
		return;
	}
	if (!last[0]) {			/* a directory: [A.NEW] or a/new/ */
		status(MAC_OPEN, RMS_FNM);
		return;
	}
	if (wild(last)) {
		status(MAC_OPEN, RMS_FNM);
		return;
	}
	real = lookup(dir, last);	/* replace one that differs in case */
	if (!real) {			/* VMS's capitals: in lower case here */
		char *q;
		for (q = last; *q && !islower((unsigned char)*q); q++)
			;
		if (!*q)
			for (q = last; *q; q++)
				*q = tolower((unsigned char)*q);
	}
	join(p, dir, real ? real : last);
	if (isdir(p)) {
		status(MAC_OPEN, RMS_FEX);
		return;
	}
	if ((f = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) {
		status(MAC_OPEN, RMS_PRV);
		return;
	}
	strcpy(partial, p);		/* gone if the transfer is not finished */
	at = rq;
	astxt = haverq && text();
	if (haverq && !astxt)		/* binary: no more than its size */
		lim = size();
	if (haverq && rq.menu[0] & 1 << M_RFM && rq.rfm == FB_VFC)
		vfc = rq.menu[1] & 1 << (M_FSZ - 7) && rq.fsz ? rq.fsz : 2;
	{				/* what it is getting, as asked */
		static const u8 menu[] = { 2, 4 };
		static const u8 tmenu[] = { 2, 3, 4 };
		u8 bit[1] = { RAT_CR };
		begin(T_ATTR);
		ex(astxt ? tmenu : menu, astxt ? 3 : 2);
		b1(astxt ? FB_VAR : haverq && rq.menu[0] & 1 << M_RFM ? rq.rfm : FB_FIX);
		if (astxt)
			ex(bit, 1);
		b2(BLK);
		sendmsg1();
	}
	{				/* and what else it asks to see, as for open */
		struct stat st;
		fstat(f, &st);
		if (DISP(D_DATE))
			sdate(&st);
		if (DISP(D_PROT))
			sprot(&st);
	}
	if (DISP(D_NAME))
		sres(spec, 0);
	ack();
	for (;;) {
		t = next();
		if (t == T_CONTROL) {
			if (m.n >= 1 && m.b[0] == C_CONNECT)
				ack();
			else if (m.n >= 1 && m.b[0] == C_PUT) {
				u8 menu[3] = { 0 };
				int rac = 0;
				rp = m.b + 1, re = m.b + m.n;
				rex(menu);
				if (menu[0] & 1)
					rac = rb_n(1);
				if (menu[0] & 2)		/* a key: the VBN */
					vbn = rimageint();
				if ((rac == 4 || rac == 5) && raw < 0) {	/* blocks */
					sprintf(rawname, "/tmp/.fald%d", getpid());
					if ((raw = open(rawname, O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) {
						close(f);
						unpartial();
						partial[0] = 0;
						status(MAC_OPEN, RMS_WER);
						return;
					}
					unlink(rawname);	/* ours alone, gone at close */
				}
			} else {
				close(f);
				unpartial();
				partial[0] = 0;
				status(MAC_UNSUPPORTED, 0420);
				return;
			}
		} else if (t == T_DATA) {
			u8 *d;
			int n;
			unsigned long rec;
			rp = m.b, re = m.b + m.n;
			rec = rimageint();		/* record number; a VBN in block mode */
			d = rp, n = re - rp;
			if (raw >= 0) {
				if (rec)
					vbn = rec;
				if (lseek(raw, (vbn - 1) * BLK, SEEK_SET) < 0 || write(raw, d, n) != n) {
					close(f);
					close(raw);
					unpartial();
					partial[0] = 0;
					status(MAC_XFER, RMS_WER);
					return;
				}
				if ((vbn - 1) * BLK + n > rawsize)
					rawsize = (vbn - 1) * BLK + n;
				vbn += (n + BLK - 1) / BLK;
				continue;
			}
			if (vfc) {		/* the print control: a line each anyway */
				int k = n < vfc ? n : vfc;
				d += k, n -= k;
			}
			if (astxt) {
				while (n > 0 && (d[n - 1] == '\n' || d[n - 1] == '\r'))
					n--;
			} else if (lim >= 0 && written + n > lim)
				n = lim - written > 0 ? lim - written : 0;
			if ((n && write(f, d, n) != n) || (astxt && write(f, "\n", 1) != 1)) {
				close(f);
				unpartial();
				partial[0] = 0;
				status(MAC_XFER, RMS_WER);
				return;
			}
			written += n;
		} else if (t == T_COMPLETE) {
			int fn = m.n >= 1 ? m.b[0] : 1;
			if (fn == AC_EOS) {
				done();
				continue;
			}
			if (raw >= 0) {
				long sz;
				at = rq;
				sz = haverq ? size() : -1;
				if (fn != AC_PURGE && unblock(raw, sz >= 0 && sz <= rawsize ? sz : rawsize,
							   f, &rq, haverq && text()) < 0) {
					close(raw);
					close(f);
					unpartial();
					partial[0] = 0;
					status(MAC_CLOSE, RMS_WER);
					return;
				}
				close(raw);
			}
			close(f);
			if (fn == AC_PURGE)
				unlink(p);
			partial[0] = 0;
			done();
			return;
		} else {
			close(f);
			unpartial();
			partial[0] = 0;
			status(MAC_SYNC, t);
			return;
		}
	}
}

static void erase(void)
{
	char dir[200], last[64], p[200];
	int e, n, i;
	if ((e = split(spec, dir, last))) {
		status(MAC_OPEN, e);
		return;
	}
	if (!last[0]) {			/* [A.OLD] or a/old/: the directory */
		if (!strcmp(dir, home) || !strcmp(dir, "/") || rmdir(dir) < 0) {
			status(MAC_OPEN, RMS_PRV);
			return;
		}
		if (DISP(D_NAME)) {
			sres(spec, 0);
			ack();
		}
		done();
		return;
	}
	if ((n = find(dir, last, 0)) < 0) {
		status(MAC_OPEN, -n);
		return;
	}
	if (!n) {
		status(MAC_OPEN, RMS_FNF);
		return;
	}
	for (i = 0; i < n; i++) {
		join(p, dir, ents[i]);
		if (unlink(p) < 0) {
			status(MAC_OPEN, RMS_PRV);
			return;
		}
		if (DISP(D_NAME)) {	/* VMS wants each name */
			sres(spec, ents[i]);
			ack();
		}
	}
	done();
}

static void rename1(void)
{
	char dir[200], last[64], from[200], to[200], d2[200], l2[64], old[256];
	const char *real;
	int n, e;
	if (next() != T_NAME) {
		status(MAC_SYNC, m.type);
		return;
	}
	getname();
	if ((n = find(dir, last, 0)) < 0) {
		status(MAC_OPEN, -n);
		return;
	}
	if (n != 1 || wild(last)) {
		status(MAC_OPEN, n ? RMS_FNM : RMS_FNF);
		return;
	}
	join(from, dir, ents[0]);
	strcpy(old, spec);
	strcpy(spec, name);
	if ((e = split(spec, d2, l2)) || !l2[0] || wild(l2)) {
		status(MAC_OPEN, e ? e : RMS_FNM);
		return;
	}
	join(to, d2, (real = lookup(d2, l2)) ? real : l2);
	if (real) {
		status(MAC_OPEN, RMS_FEX);
		return;
	}
	if (link(from, to) < 0 || unlink(from) < 0) {
		status(MAC_OPEN, RMS_PRV);
		return;
	}
	if (DISP(D_NAME)) {
		sres(old, 0);
		ack();
		sres(name, 0);
		ack();
	}
	done();
}

static void serve(void)
{
	int t;
	if (!recvmsg1() || m.type != T_CONFIG)
		return;
	if (m.n >= 2)
		rbufsiz = m.b[0] | m.b[1] << 8;
	if (!rbufsiz || rbufsiz > MSGMAX)
		rbufsiz = MSGMAX;
	if (rbufsiz < 128)
		rbufsiz = 128;
	v7 = m.n >= 5 && m.b[4] >= 7;
	vms = m.n >= 3 && m.b[2] == 7;
	config();
	for (;;) {
		t = next();
		if (t == T_ATTR) {
			attributes();
			rq = at;
			haverq = 1;
		} else if (t == T_DATE || t == T_PROT)
			;		/* for a create: not applied */
		else if (t == T_ACCESS) {
			int fn;
			rp = m.b, re = m.b + m.n;
			fn = rb_n(1);
			rex(0);			/* accopt */
			rimage(spec, sizeof spec);
			rex(0);			/* fac */
			rex(0);			/* shr */
			memset(disp, 0, sizeof disp);
			rex(disp);
			if (trace)
				fprintf(stderr, "fald: access %d %s\n", fn, spec);
			switch (fn) {
			case A_DIR: directory(); break;
			case A_OPEN: get(); break;
			case A_CREATE: create(); break;
			case A_ERASE: erase(); break;
			case A_RENAME: rename1(); break;
			default: status(MAC_UNSUPPORTED, 0320);
			}
			haverq = 0;
		} else
			status(MAC_SYNC, t);
	}
}

/* Who the connection is: the account it names, checked, or the guest. */
static int account(int s, const char *guest, struct passwd *pw)
{
	struct accessdata_dn a;
	socklen_t len = sizeof a;
	char user[DN_MAXACCL + 1], pass[DN_MAXACCL + 1];
	int i;
	memset(&a, 0, sizeof a);
	if (getsockopt(s, SOL_DECNET, DSO_CONACCESS, &a, &len) < 0) {
		if (trace)
			perror("fald: access data");
		return -1;
	}
	for (i = 0; i < (int)a.acc_userl && i < DN_MAXACCL; i++)
		user[i] = tolower(a.acc_user[i]);
	user[i] = 0;
	memcpy(pass, a.acc_pass, a.acc_passl);
	pass[a.acc_passl] = 0;
	if (trace)
		fprintf(stderr, "fald: user '%s', %d byte password\n", user, a.acc_passl);
	if (!user[0])
		return guest && getpwnam(guest, pw) ? 0 : -1;
	if (!pwcheck(user, pass)) {
		for (i = 0; pass[i]; i++)
			pass[i] = tolower((unsigned char)pass[i]);
		if (!pwcheck(user, pass))
			return -1;
	}
	return getpwnam(user, pw) ? 0 : -1;
}

int main(int argc, char **argv)
{
	struct sockaddr_dn sa;
	struct passwd pw;
	const char *guest = 0, *log = 0;
	int s, c, pid, fg = 0, mode = ACC_DEFER, i;

	me = "fald";
	(void)node;
	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-f"))
			fg = trace = 1;
		else if (!strcmp(argv[i], "-d") && i + 1 < argc)
			log = argv[++i], trace = 1;
		else if (!strcmp(argv[i], "-g") && i + 1 < argc)
			guest = argv[++i];
		else {
			fprintf(stderr, "usage: fald [-f] [-d tracefile] [-g guest]\n");
			return 2;
		}
	if ((s = socket(AF_DECnet, SOCK_SEQPACKET, DNPROTO_NSP)) < 0) {
		perror("fald: socket (is dnetd running?)");
		return 1;
	}
	memset(&sa, 0, sizeof sa);
	sa.sdn_family = AF_DECnet;
	sa.sdn_objnum = 17;
	setsockopt(s, SOL_DECNET, DSO_ACCEPTMODE, &mode, sizeof mode);
	if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 4) < 0) {
		perror("fald: object 17");
		return 1;
	}
	if (guest && !getpwnam(guest, &pw)) {
		fprintf(stderr, "fald: %s: no such account\n", guest);
		return 1;
	}
	if (!fg) {
		if ((pid = fork()) != 0)
			return pid < 0;
		setsid();
		close(0);
		open("/dev/null", O_RDWR);
		dup2(0, 1);
		if (!log || (i = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
			i = 0;
		dup2(i, 2);
	}
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	for (;;) {
		if ((c = accept(s, 0, 0)) < 0) {
			if (errno != EINTR)
				sleep(1);
			continue;
		}
		/* Fork twice: init adopts the session and reaps it. */
		if ((pid = fork()) == 0) {
			if (fork() == 0) {
				int reason = DNR_ACCESS;
				close(s);
				if (trace)
					fprintf(stderr, "fald: a connection\n");
				if (account(c, guest, &pw) < 0) {
					if (trace)
						fprintf(stderr, "fald: refused\n");
					setsockopt(c, SOL_DECNET, DSO_CONREJECT, &reason, sizeof reason);
					_exit(0);
				}
				setsockopt(c, SOL_DECNET, DSO_CONACCEPT, 0, 0);
				setgid(pw.gid);
				setuid(pw.uid);
				strncpy(home, pw.home, sizeof home - 1);
				if (!home[0] || chdir(home) < 0)
					strcpy(home, "/");
				fd = c;
				atexit(unpartial);	/* the link lost mid-file */
				serve();
				_exit(0);
			}
			_exit(0);
		}
		close(c);
		if (pid > 0)
			waitpid(pid, 0, 0);
	}
}
