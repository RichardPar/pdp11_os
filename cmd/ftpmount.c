/* /lib/ftpmount: serve a directory on an FTP server, for mount, which runs it
 * for a source of the form ftp://[user[:password]@]host[:port]/path.
 *
 *	mount [-t] [-o options] ftp://host/path /mnt
 *	umount /mnt
 *
 * Options, separated by commas:
 *	user=NAME,pass=WORD	who we are to the server; anonymous if not given
 *	port=N			the server's port, if not 21
 *	owner=NAME		whose the files are here (a name, or a number):
 *				root's if not given, so that others may only read
 *
 * The kernel sends what is done to files under /mnt here (see sys/kern/rfs.c),
 * and this does it there, in FTP.  Directories are listed (MLSD where the
 * server has it, else LIST in the Unix form) when first looked in, and
 * again each time the user lists it (ls), never by itself; they can be made and removed; mv is a rename.  A file
 * is read by RETR, from where the reads begin, and a stream kept open for the
 * reads that follow it; one is written by STOR (or APPE, to add to it) as the
 * writes come, one after another, and is complete on the server when it is
 * closed, or something else is done.  So a file is written whole, from its
 * start, or added to; it cannot be changed in the middle.  A connection the
 * server drops (as they do when idle) is made again.  Names are the server's,
 * whole, to 255 characters, as for nfsmount.
 *
 * It runs as a daemon from the mount until umount; -t writes what it does to
 * /tmp/ftpmount.log. */
#include <libc.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <setjmp.h>
#include <ctype.h>
#include <time.h>
#include <strings.h>

#define NN 270			/* files and directories known */
#define NPOOL 12288		/* the names, each where its node's name says */
#define RETRYSECS 600L		/* how long to try again what the connection lost */

#define T_FILE 1
#define T_DIR 2
#define T_NEW 3			/* allocated, not yet named */

static struct node {
	u8 type, gone;		/* gone: 2 while a listing has not seen it again */
	u16 name;		/* its name, at npool + name; 0: "" */
	u16 parent, mode, nlink;
	u32 size, mtime;
	long listed;		/* (a directory) when the listing came */
} nd[NN];

static jmp_buf failed;
static int failerr, trace;
#define REFUSE(e) (failerr = (e), longjmp(failed, 1))

static int ch = -1, ctl = -1;
static char host[64], path[160], from[48], user[40] = "anonymous", pass[40] = "guest@";
static struct sockaddr_in srv;
static u16 port = 21;
static u16 ouid, ogid;			/* owner= */
static int aliasino, aliasparent;	/* the old name of a file mv renamed */
static char aliasname[NAME_MAX + 1];
static u8 patient;			/* mounted: try again; before, a mount fails at once */
static u8 mlsd, epsv;			/* what the server has */

static long mono(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

static void say(const char *f, const char *a, long b)
{
	if (trace) {
		fprintf(stderr, f, a, b);
		fputc('\n', stderr);
	}
}

/* ---- the control connection ---- */

static u8 cbuf[256];
static u16 cpos, clen;
static char rtext[200];			/* the last reply's last line */

static int dial(u16 p)
{
	struct sockaddr_in to = srv;
	int s;
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0)
		return -1;
	to.sin_port = htons(p);
	if (connect(s, (struct sockaddr *)&to, sizeof to) < 0) {
		close(s);
		return -1;
	}
	return s;
}

static int sendall(int s, const u8 *b, u16 n)
{
	int k;
	while (n) {
		if ((k = write(s, b, n)) <= 0)
			return -1;
		b += k, n -= k;
	}
	return 0;
}

/* Some bytes from s, at most n, within ms: how many; 0 at the end; -1 if none came. */
static int recvsome(int s, u8 *b, u16 n, long ms)
{
	struct pollfd p;
	p.fd = s, p.events = POLLIN, p.revents = 0;
	if (kpoll(&p, 1, ms) <= 0)
		return -1;
	return read(s, b, n);
}

/* A line of the control connection, without its end; its length, or -1. */
static int line(char *l, int max)
{
	int n = 0, c;
	for (;;) {
		if (cpos == clen) {
			if ((c = recvsome(ctl, cbuf, sizeof cbuf, 60000L)) <= 0)
				return -1;
			clen = c, cpos = 0;
		}
		c = cbuf[cpos++];
		if (c == '\n') {
			l[n] = 0;
			return n;
		}
		if (c != '\r' && n < max - 1)
			l[n++] = c;
	}
}

/* A reply: its code, or -1 if the connection is gone.  Its last line is in rtext. */
static int reply(void)
{
	static char l[200];
	int code, i;
	if (line(rtext, sizeof rtext) < 0)
		return -1;
	for (i = 0; i < 3; i++)
		if (!isdigit((unsigned char)rtext[i]))
			return -1;
	code = atoi(rtext);
	if (rtext[3] == '-')		/* more lines, to one that begins with the code and a space */
		for (;;) {
			if (line(l, sizeof l) < 0)
				return -1;
			if (strstr(l, "MLSD"))
				mlsd = 1;
			if (!strncmp(l, rtext, 3) && l[3] == ' ') {
				strcpy(rtext, l);
				break;
			}
		}
	if (trace)
		fprintf(stderr, "< %s\n", rtext);
	return code;
}

static void hangup(void)
{
	if (ctl >= 0)
		close(ctl);
	ctl = -1;
	cpos = clen = 0;
}

static int send_(const char *fmt, ...)
{
	static char b[NAME_MAX * 2 + 40];
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vsnprintf(b, sizeof b - 2, fmt, ap);
	va_end(ap);
	if (n >= (int)sizeof b - 2)
		REFUSE(EINVAL);
	if (trace)
		fprintf(stderr, "> %s\n", !strncmp(b, "PASS", 4) ? "PASS ..." : b);
	b[n++] = '\r', b[n++] = '\n';
	return ctl < 0 ? -1 : sendall(ctl, (u8 *)b, n);
}

/* Connect and log in: 0, -1 if it did not answer, or the code of a refusal. */
static int login(void)
{
	int c;
	if ((ctl = dial(port)) < 0)
		return -1;
	mlsd = 0, epsv = 1;
	while ((c = reply()) == 120)
		;
	if (c != 220)
		goto lost;
	if (send_("USER %s", user) < 0 || (c = reply()) < 0)
		goto lost;
	if (c == 331 && (send_("PASS %s", pass) < 0 || (c = reply()) < 0))
		goto lost;
	if (c != 230 && c != 202) {
		hangup();
		return c == 421 ? -1 : c;
	}
	if (send_("TYPE I") < 0 || (c = reply()) < 0)
		goto lost;
	if (send_("FEAT") < 0 || (c = reply()) < 0)
		goto lost;
	return 0;
lost:
	hangup();
	return -1;
}

/* ---- transfers: one at a time, on a data connection ---- */

#define X_NONE 0
#define X_READ 1
#define X_WRITE 2
#define X_LIST 3
static int xs = -1, xmode, xnode;	/* its socket, what it is for, the file */
static u32 xpos;			/* where the next read or write is */

/* A transfer is over: its data connection closed, and the server's word on it
 * (which, for a read cut short, is that it was). */
static void endxfer(void)
{
	int c, was = xmode;
	if (xmode == X_NONE)
		return;
	xmode = X_NONE;
	if (xs >= 0)
		close(xs);
	xs = -1;
	if (ctl >= 0 && ((c = reply()) < 0 || (c >= 400 && was == X_WRITE && c != 426))) {
		say("%s: a transfer failed: %ld", rtext, 0);
		if (c < 0)
			hangup();
	}
	if (was == X_WRITE && xnode && xnode < NN && nd[xnode].parent)
		nd[nd[xnode].parent].listed = 0;	/* its size is the server's now */
}

static int errmap(int c, int dflt)
{
	switch (c) {
	case 421: case 425: case 426: return EIO;
	case 450: case 550: return dflt;
	case 451: return EIO;
	case 452: case 552: return ENOSPC;
	case 530: case 532: case 553: return EACCES;
	case 500: case 501: case 502: case 504: return EOPNOTSUPP;
	}
	return dflt;
}

/* Send a command and its reply's code, after what is going on is done.  If the
 * connection is lost, make it again and send it again, for RETRYSECS; a
 * command that may have been done (tolerate) answers 550 then, and is taken
 * as done.  Before the mount is made, it fails at once. */
static int cmd(int tolerate, const char *fmt, const char *a)
{
	long start = mono(), wait = 1;
	int sent = 0, c;
	endxfer();
	for (;;) {
		if (ctl < 0) {
			c = login();
			if (c > 0)
				REFUSE(errmap(c, EACCES));
			if (c < 0)
				goto lost;
		}
		if (send_(fmt, a) < 0)
			goto lost;
		sent = 1;
		if ((c = reply()) >= 0 && c != 421)
			return sent > 1 && tolerate && c == 550 ? 250 : c;
lost:
		hangup();
		if (!patient)
			REFUSE(ECONNREFUSED);
		if (mono() - start >= RETRYSECS)
			REFUSE(ETIMEDOUT);
		say("ftp: connection lost; again in %ld s%s", "", wait);
		sleep(wait);
		if ((wait *= 2) > 30)
			wait = 30;
		if (sent)
			sent = 2;
	}
}

/* The data connection, passive: its socket. */
static int dataopen(void)
{
	int c, s;
	u32 h[6];
	u16 p = 0;
	char *q;
	if (epsv) {
		if ((c = cmd(0, "EPSV%s", "")) == 229 && (q = strchr(rtext, '(')) && q[1] == q[2] && q[2] == q[3])
			p = atoi(q + 4);
		else if (c >= 500 && c <= 504)
			epsv = 0;
		else if (c != 229)
			REFUSE(errmap(c, EIO));
	}
	if (!p) {
		if ((c = cmd(0, "PASV%s", "")) != 227 || !(q = strchr(rtext, '(')) ||
		    sscanf(q + 1, "%lu,%lu,%lu,%lu,%lu,%lu", &h[0], &h[1], &h[2], &h[3], &h[4], &h[5]) != 6)
			REFUSE(errmap(c, EIO));
		p = h[4] << 8 | h[5];
	}
	if ((s = dial(p)) < 0)		/* the server's own address, whatever it says */
		REFUSE(ECONNREFUSED);
	return s;
}

static int rawf(const char *fmt, const char *a)
{
	int c = -1;
	if (send_(fmt, a) < 0 || (c = reply()) < 0) {
		hangup();
		REFUSE(EIO);
	}
	return c;
}

/* Begin a transfer, verb on file name, from byte rest. */
static void xfer(int mode, const char *verb, const char *name, u32 rest)
{
	static char v[NAME_MAX * 2 + 24];
	int s = dataopen(), c;
	if (rest) {
		snprintf(v, sizeof v, "REST %lu", rest);
		if ((c = rawf("%s", v)) != 350) {
			close(s);
			REFUSE(EOPNOTSUPP);
		}
	}
	snprintf(v, sizeof v, "%s %s", verb, name);
	if ((c = rawf("%s", v)) != 150 && c != 125) {
		close(s);
		REFUSE(errmap(c, mode == X_WRITE ? EACCES : ENOENT));
	}
	xs = s;
	xmode = mode;
}

/* ---- the files known ---- */

/* The names: one after another in npool, as they come; when it is full,
 * those of nodes still known are moved down together, and the rest go. */
static char npool[NPOOL];
static u16 ntop = 1;			/* npool[0] is "", every new node's name */
#define NAME(i) (npool + nd[i].name)

/* Gone from the server: itself, or a directory it was in. */
static int dead(int i)
{
	int d;
	if (nd[i].type == T_NEW)
		return 0;
	for (d = 0; d < NN; d++) {
		if (nd[i].gone == 1)
			return 1;
		if (i == RFS_ROOT)
			return 0;
		if (!(i = nd[i].parent) || !nd[i].type)
			return 1;
	}
	return 1;
}

static void compact(void)
{
	static u8 ord[NN];
	int i, j, k = 0;
	u16 at = 1, len, was = 0, now = 0;
	for (i = 0; i < NN; i++)	/* the dead's go */
		if (nd[i].type && nd[i].name && dead(i))
			nd[i].name = 0;
	for (i = 0; i < NN; i++)	/* in the order they lie, so each moves down */
		if (nd[i].type && nd[i].name) {
			for (j = k++; j > 0 && nd[ord[j - 1]].name > nd[i].name; j--)
				ord[j] = ord[j - 1];
			ord[j] = i;
		}
	for (j = 0; j < k; j++) {
		i = ord[j];
		if (nd[i].name == was) {	/* the same name as the last, shared */
			nd[i].name = now;
			continue;
		}
		was = nd[i].name;
		len = strlen(npool + was) + 1;
		memmove(npool + at, npool + was, len);
		nd[i].name = now = at;
		at += len;
	}
	ntop = at;
}

/* Node i's name is now s (which may be in the pool): 0, or -1 if there is
 * no room for it. */
static int named(int i, const char *s)
{
	static char t[NAME_MAX + 1];
	u16 n = strlen(s);
	if (n > NAME_MAX)
		return -1;
	strcpy(t, s);
	nd[i].name = 0;
	if (ntop + n + 1 > NPOOL)
		compact();
	if (ntop + n + 1 > NPOOL)
		return -1;
	memcpy(npool + ntop, t, n + 1);
	nd[i].name = ntop;
	ntop += n + 1;
	return 0;
}

static void setname(int i, const char *s)
{
	if (named(i, s) < 0)
		REFUSE(ENFILE);
}

static int sibling(int parent, const char *name, int but)
{
	int i;
	for (i = 2; i < NN; i++)
		if (i != but && nd[i].type && nd[i].type != T_NEW && !nd[i].gone &&
		    (int)nd[i].parent == parent && !strcmp(NAME(i), name))
			return i;
	return 0;
}

static int newnode(void)
{
	int i;
	for (i = 2; i < NN; i++)
		if (!nd[i].type) {
			memset(&nd[i], 0, sizeof nd[i]);
			return i;
		}
	for (i = 2; i < NN; i++)	/* full: reuse one deleted */
		if (nd[i].type && dead(i) && i != aliasino && i != xnode) {
			memset(&nd[i], 0, sizeof nd[i]);
			return i;
		}
	/* still full: forget a file; its directory is listed again when next
	 * looked in, and finds it then */
	for (i = 2; i < NN; i++)
		if (nd[i].type == T_FILE && i != aliasino && i != xnode) {
			if (nd[i].parent && nd[i].parent < NN)
				nd[nd[i].parent].listed = 0;
			memset(&nd[i], 0, sizeof nd[i]);
			return i;
		}
	REFUSE(ENFILE);
	return 0;
}

static int valid(int ino)
{
	return ino >= 1 && ino < NN && nd[ino].type && !nd[ino].gone;
}

/* Node i's path on the server. */
static const char *pathof(int i)
{
	static char pb[NAME_MAX * 2 + 2];
	int stack[16], d = 0, n;
	while (i != RFS_ROOT) {
		if (d == 16 || !valid(i) || !nd[i].parent)
			REFUSE(ENOENT);
		stack[d++] = i;
		i = nd[i].parent;
	}
	n = strlen(path);
	if (n >= (int)sizeof pb)
		REFUSE(EINVAL);
	strcpy(pb, path);
	while (d--) {
		const char *s = NAME(stack[d]);
		int k = strlen(s);
		if (n + k + 2 > (int)sizeof pb)
			REFUSE(EINVAL);
		if (!n || pb[n - 1] != '/')
			pb[n++] = '/';
		memcpy(pb + n, s, k + 1);
		n += k;
	}
	return pb;
}

/* ---- listing ---- */

/* An entry of directory dir. */
static void entry(int dir, char *nm, int isdir, u16 mode, u32 size, u32 mtime)
{
	int i;
	if (!nm[0] || !strcmp(nm, ".") || !strcmp(nm, "..") || strchr(nm, '/'))
		return;
	for (i = 2; i < NN; i++)
		if (nd[i].type && nd[i].type != T_NEW && (int)nd[i].parent == dir &&
		    nd[i].gone != 1 && !strcmp(NAME(i), nm))
			break;
	if (i == NN) {
		i = newnode();
		if (named(i, nm) < 0) {		/* no room for its name: not shown */
			memset(&nd[i], 0, sizeof nd[i]);
			return;
		}
		nd[i].parent = dir;
	}
	nd[i].type = isdir ? T_DIR : T_FILE;
	nd[i].mode = (isdir ? S_IFDIR : S_IFREG) | mode;
	nd[i].nlink = 1;
	if (!(xmode == X_WRITE && xnode == i))	/* one being written knows its own size */
		nd[i].size = isdir ? 0 : size;
	nd[i].mtime = mtime;
	nd[i].gone = 0;
}

static u32 stamp(int y, int mo, int d, int h, int mi, int s)
{
	struct tm t;
	memset(&t, 0, sizeof t);
	t.tm_year = y - 1900, t.tm_mon = mo - 1, t.tm_mday = d;
	t.tm_hour = h, t.tm_min = mi, t.tm_sec = s;
	return timegm(&t);
}

static int num(const char *s, int n)
{
	int v = 0;
	while (n--)
		v = v * 10 + (*s++ - '0');
	return v;
}

/* One line of an MLSD listing: "fact=value;fact=value; name". */
static void mline(int dir, char *l)
{
	char *name = strchr(l, ' '), *f, *e;
	int isdir = 0, skip = 0;
	u16 mode = 0;
	u32 size = 0, mtime = 0;
	if (!name)
		return;
	*name++ = 0;
	for (f = l; *f; f = e) {
		if ((e = strchr(f, ';')))
			*e++ = 0;
		else
			e = f + strlen(f);
		if (!strncasecmp(f, "type=", 5)) {
			if (!strcasecmp(f + 5, "dir"))
				isdir = 1;
			else if (!strcasecmp(f + 5, "cdir") || !strcasecmp(f + 5, "pdir"))
				skip = 1;
		} else if (!strncasecmp(f, "size=", 5))
			size = strtol(f + 5, 0, 10);
		else if (!strncasecmp(f, "modify=", 7) && strlen(f + 7) >= 14)
			mtime = stamp(num(f + 7, 4), num(f + 11, 2), num(f + 13, 2), num(f + 15, 2),
				      num(f + 17, 2), num(f + 19, 2));
		else if (!strncasecmp(f, "unix.mode=", 10))
			mode = strtol(f + 10, 0, 8) & 07777;
	}
	if (skip)
		return;
	if (!mode)
		mode = isdir ? 0755 : 0644;
	entry(dir, name, isdir, mode, size, mtime);
}

/* One line of a LIST in the Unix form:
 * "-rw-r--r--   1 owner group    1234 Dec 24 10:11 name". */
static void lline(int dir, char *l)
{
	static const char mons[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	char *t[8], *s = l, *m;
	int k, mo = 0, y, d, h = 0, mi = 0;
	u16 mode = 0;
	u32 mtime, now = time(0);
	struct tm *tm;
	time_t tn = now;
	if (strlen(l) < 12 || (l[0] != '-' && l[0] != 'd' && l[0] != 'l'))
		return;
	for (k = 0; k < 8; k++) {
		while (*s == ' ')
			s++;
		t[k] = s;
		while (*s && *s != ' ')
			s++;
		if (*s)
			*s++ = 0;
	}
	while (*s == ' ')
		s++;
	if (!*s || strlen(t[0]) < 10)
		return;
	if ((m = strstr(s, " -> ")) && l[0] == 'l')
		*m = 0;
	for (k = 0; k < 9; k++)
		if (t[0][k + 1] != '-')
			mode |= 0400 >> k;
	for (k = 0; k < 12; k++)
		if (!strncasecmp(t[5], mons + k * 3, 3))
			mo = k + 1;
	tm = gmtime(&tn);
	y = tm->tm_year + 1900;
	d = atoi(t[6]);
	if ((m = strchr(t[7], ':'))) {
		h = atoi(t[7]), mi = atoi(m + 1);
		if (mo > tm->tm_mon + 1 || (mo == tm->tm_mon + 1 && d > tm->tm_mday + 1))
			y--;		/* a time is given for the last six months */
	} else
		y = atoi(t[7]);
	mtime = mo ? stamp(y, mo, d, h, mi, 0) : 0;
	entry(dir, s, l[0] == 'd', mode, strtol(t[4], 0, 10), mtime);
}

/* List directory dir now. */
static void list(int dir)
{
	static char lb[NAME_MAX + 120];
	static u8 db[512];
	int i, n, k = 0, bad = 0;

	for (i = 2; i < NN; i++)	/* what is not listed again has gone */
		if (nd[i].type && nd[i].type != T_NEW && (int)nd[i].parent == dir && !nd[i].gone)
			nd[i].gone = 2;
	endxfer();
	if (ctl < 0)
		cmd(0, "NOOP%s", "");	/* connect first, and learn what it has */
	xfer(X_LIST, mlsd ? "MLSD" : "LIST", pathof(dir), 0);
	while ((n = recvsome(xs, db, sizeof db, 60000L)) > 0)
		for (i = 0; i < n; i++)
			if (db[i] == '\n') {
				lb[k] = 0;
				if (mlsd)
					mline(dir, lb);
				else
					lline(dir, lb);
				k = 0;
			} else if (db[i] != '\r' && k < (int)sizeof lb - 1)
				lb[k++] = db[i];
			else if (db[i] != '\r')
				bad = 1;
	if (n < 0)
		bad = 1;
	(void)bad;
	endxfer();
	if (n < 0)
		REFUSE(EIO);
	for (i = 2; i < NN; i++)
		if (nd[i].gone == 2)
			nd[i].gone = 1;
	nd[dir].listed = mono();
}

/* Listed once, when first looked in; again only when the user lists it (a
 * read of it from its start), or when what we did there changed it. */
static void fresh(int dir)
{
	if (!nd[dir].listed)
		list(dir);
}

/* A listing, the long form: a 16-byte head (a struct dirent of inode 0,
 * "\377L"), then for each entry its inode (2 bytes), the name's length (1)
 * and the name, to an even length. */
#define LHEAD 16
static u16 lsize(const char *name) { return (3 + strlen(name) + 1) & ~1; }

static int listed(int dir, int i)
{
	return nd[i].type && nd[i].type != T_NEW && !nd[i].gone && (int)nd[i].parent == dir && i != dir;
}

static u32 lsizeof(int dir)
{
	u32 k = LHEAD + 4 + 4;		/* . and .. */
	int i;
	for (i = 2; i < NN; i++)
		if (listed(dir, i))
			k += lsize(NAME(i));
	return k;
}

/* ---- requests ---- */

static u8 buf[sizeof(struct rfsmsg) + RFSMAX];
static u8 rep[sizeof(struct rfsmsg) + RFSMAX];

/* A new file or directory, name in directory dir, as node i.  A file is
 * begun at once, empty, and stays open for what is written to it. */
static void make(int dir, int i, const char *name, u16 mode)
{
	int isdir = (mode & S_IFMT) == S_IFDIR, e;
	static char p2[NAME_MAX * 2 + 2];
	const char *pd = pathof(dir);
	if (strchr(name, '\r') || strchr(name, '\n'))
		REFUSE(EINVAL);
	snprintf(p2, sizeof p2, "%s%s%s", pd, pd[strlen(pd) - 1] == '/' ? "" : "/", name);
	if (isdir) {
		if ((e = cmd(1, "MKD %s", p2)) != 257 && e != 250)
			REFUSE(errmap(e, EACCES));
	} else {
		endxfer();
		xfer(X_WRITE, "STOR", p2, 0);
		xnode = i;
		xpos = 0;
	}
	setname(i, name);
	nd[i].parent = dir;
	nd[i].type = isdir ? T_DIR : T_FILE;
	nd[i].mode = mode;
	nd[i].size = 0;
	nd[i].gone = 0;
}

/* Answer q into r, with data after it; the length of the data. */
static int handle(struct rfsmsg *q, u8 *data, u16 nd_, struct rfsmsg *r, u8 *rd)
{
	struct node *n;
	static char nm[NAME_MAX + 1], p2[NAME_MAX * 2 + 2];
	u16 k;
	int i;

	if (q->op != RFS_WRITE && nd_ && nd_ <= NAME_MAX) {	/* the whole name */
		memcpy(nm, data, nd_);
		nm[nd_] = 0;
	} else {
		memcpy(nm, q->name, DIRSIZ);
		nm[DIRSIZ] = 0;
	}
	if (q->op != RFS_ALLOC && !valid(q->ino))
		REFUSE(ENOENT);
	n = &nd[q->ino];
	switch (q->op) {
	case RFS_GETATTR:
		if (n->type == T_NEW) {
			r->mode = S_IFREG | 0644;
			r->nlink = 1;
			return 0;
		}
		r->mode = n->mode;
		r->nlink = n->nlink;
		r->uid = ouid, r->gid = ogid;
		r->size = n->size;
		if (n->type == T_DIR) {
			fresh(q->ino);
			r->size = lsizeof(q->ino);
		}
		r->mtime = n->mtime;
		return 0;
	case RFS_SETATTR:
		if (n->type == T_NEW)
			return 0;
		if (n->type == T_FILE && q->size != n->size) {
			if (q->size)
				REFUSE(EOPNOTSUPP);	/* only emptied */
			endxfer();
			xfer(X_WRITE, "STOR", pathof(q->ino), 0);
			endxfer();
			n->size = 0;
		}
		if ((q->mode & 07777) != (n->mode & 07777)) {	/* a server may not do it: then it is not */
			snprintf(p2, sizeof p2, "%o %s", q->mode & 07777, pathof(q->ino));
			if (cmd(0, "SITE CHMOD %s", p2) == 200)
				n->mode = (n->mode & S_IFMT) | (q->mode & 07777);
		}
		return 0;
	case RFS_LOOKUP:
		if (n->type != T_DIR)
			REFUSE(ENOTDIR);
		if (!strcmp(nm, ".") || !strcmp(nm, "..")) {
			r->ino = nm[1] && q->ino != RFS_ROOT ? n->parent : q->ino;
			return 0;
		}
		fresh(q->ino);
		i = sibling(q->ino, nm, 0);
		if (!i && aliasino && aliasparent == (int)q->ino && !strcmp(aliasname, nm))
			i = aliasino;
		if (!i)
			REFUSE(ENOENT);
		r->ino = i;
		return 0;
	case RFS_READ:
		if (n->type == T_DIR) {		/* the long form: ., .., then each file */
			u32 at = LHEAD;
			u16 z;
			const char *s;
			if (!q->off)
				list(q->ino);	/* ls: look again */
			else
				fresh(q->ino);
			k = 0;
			if (!q->off) {
				if (q->n < LHEAD)
					REFUSE(EINVAL);
				memset(rd, 0, LHEAD);
				rd[2] = 0377, rd[3] = 'L';
				k = LHEAD;
			}
			for (i = 0; i < NN; i++) {
				int e = i < 2 ? (i && n->parent ? (int)n->parent : (int)q->ino) : i;
				if (i >= 2 && !listed(q->ino, i))
					continue;
				s = i < 2 ? (i ? ".." : ".") : NAME(i);
				z = lsize(s);
				if (at >= q->off) {
					if (k + z > q->n)
						break;
					rd[k] = e, rd[k + 1] = e >> 8;
					rd[k + 2] = strlen(s);
					memcpy(rd + k + 3, s, rd[k + 2]);
					if (z > (u16)(3 + rd[k + 2]))
						rd[k + z - 1] = 0;
					k += z;
				}
				at += z;
			}
			r->n = k;
			r->size = lsizeof(q->ino);
			return k;
		}
		if (n->type == T_NEW) {
			r->n = 0;
			return 0;
		}
		if (xmode == X_WRITE && xnode == (int)q->ino)
			endxfer();		/* read what is written: it is complete first */
		if (xmode != X_READ || xnode != (int)q->ino || xpos != q->off) {
			endxfer();
			if (q->off >= n->size) {	/* the end, as it was listed */
				r->n = 0;
				r->size = n->size;
				return 0;
			}
			xfer(X_READ, "RETR", pathof(q->ino), q->off);
			xnode = q->ino;
			xpos = q->off;
		}
		for (k = 0; k < q->n; ) {
			int c = recvsome(xs, rd + k, q->n - k, 60000L);
			if (c < 0) {
				endxfer();
				REFUSE(EIO);
			}
			if (!c) {
				endxfer();	/* all of it came */
				break;
			}
			k += c;
		}
		xpos += k;
		if (xmode == X_READ && xpos >= n->size)
			endxfer();
		r->n = k;
		r->size = n->size;
		return k;
	case RFS_WRITE:
		if (n->type == T_DIR)
			REFUSE(EISDIR);
		if (n->type == T_NEW)
			REFUSE(EIO);
		if (xmode != X_WRITE || xnode != (int)q->ino || xpos != q->off) {
			endxfer();
			if (!q->off) {
				xfer(X_WRITE, "STOR", pathof(q->ino), 0);
				n->size = 0;
			} else if (q->off == n->size)
				xfer(X_WRITE, "APPE", pathof(q->ino), 0);
			else
				REFUSE(EOPNOTSUPP);	/* not in the middle */
			xnode = q->ino;
			xpos = q->off;
		}
		if (sendall(xs, data, q->n) < 0) {
			endxfer();
			REFUSE(EIO);
		}
		xpos += q->n;
		if (xpos > n->size)
			n->size = xpos;
		n->mtime = time(0);
		r->n = q->n;
		r->size = n->size;
		return 0;
	case RFS_ALLOC:
		i = newnode();
		nd[i].type = T_NEW;
		nd[i].mode = S_IFREG | 0644;
		r->ino = i;
		return 0;
	case RFS_LINK:
		if (!valid(q->off))
			REFUSE(ENOENT);
		i = q->off;
		if (n->type == T_NEW)
			return 0;		/* . and .. in a directory being made: the server's */
		if (n->type != T_DIR)
			REFUSE(ENOTDIR);
		if (nd[i].type == T_NEW) {
			make(q->ino, i, nm, q->mode);
			n->listed = 0;
			return 0;
		}
		if (nd[i].type == T_DIR)
			REFUSE(EPERM);
		/* the first half of mv: a rename (there are no links in FTP) */
		endxfer();
		snprintf(p2, sizeof p2, "%s", pathof(i));
		if (cmd(0, "RNFR %s", p2) != 350)
			REFUSE(errmap(atoi(rtext), ENOENT));
		{
			const char *pd = pathof(q->ino);
			static char p3[NAME_MAX * 2 + 2];
			snprintf(p3, sizeof p3, "%s%s%s", pd, pd[strlen(pd) - 1] == '/' ? "" : "/", nm);
			if (cmd(0, "RNTO %s", p3) != 250)
				REFUSE(errmap(atoi(rtext), EACCES));
		}
		aliasino = i;
		aliasparent = nd[i].parent;
		strcpy(aliasname, NAME(i));
		nd[i].parent = q->ino;
		setname(i, nm);
		return 0;
	case RFS_UNLINK:
		if (aliasino && aliasparent == (int)q->ino && !strcmp(aliasname, nm)) {
			aliasino = 0;		/* mv's second half: done already */
			return 0;
		}
		if (!(i = sibling(q->ino, nm, 0)))
			REFUSE(ENOENT);
		snprintf(p2, sizeof p2, "%s", pathof(i));
		if (cmd(1, nd[i].type == T_DIR ? "RMD %s" : "DELE %s", p2) != 250)
			REFUSE(errmap(atoi(rtext), EACCES));
		nd[i].gone = 1;
		return 0;
	case RFS_RELEASE:
		if (xmode == X_WRITE && xnode == (int)q->ino)
			endxfer();		/* a file written is complete */
		return 0;
	}
	REFUSE(EINVAL);
	return 0;
}

static void serve(void)
{
	struct rfsmsg *q = (struct rfsmsg *)buf, *r = (struct rfsmsg *)rep;
	int n, k;
	for (;;) {
		if ((n = read(ch, buf, sizeof buf)) <= 0)
			return;		/* unmounted */
		if (trace)
			fprintf(stderr, "request %d on %d, %.*s\n", q->op, q->ino,
				q->op == RFS_WRITE ? 0 : n - (int)sizeof *q, (char *)(q + 1));
		*r = *q;
		r->err = r->n = 0;
		if (setjmp(failed)) {
			if (xmode && (failerr == EIO || failerr == ETIMEDOUT))
				endxfer();
			r->err = failerr;
			r->n = 0;
			k = 0;
			if (trace)
				fprintf(stderr, "request %d on %d: error %d\n", q->op, q->ino, failerr);
		} else
			k = handle(q, buf + sizeof *q, n - sizeof *q, r, rep + sizeof *r);
		write(ch, rep, sizeof *r + k);
	}
}

/* ---- starting ---- */

static int option(char *o)
{
	char *v;
	for (o = strtok(o, ","); o; o = strtok(0, ",")) {
		if (!(v = strchr(o, '=')))
			return -1;
		*v++ = 0;
		if (!strcmp(o, "user") && strlen(v) < sizeof user)
			strcpy(user, v);
		else if (!strcmp(o, "pass") && strlen(v) < sizeof pass)
			strcpy(pass, v);
		else if (!strcmp(o, "port"))
			port = atoi(v);
		else if (!strcmp(o, "owner")) {
			struct passwd pw;
			if (getpwnam(v, &pw))
				ouid = pw.uid, ogid = pw.gid;
			else if (isdigit((unsigned char)*v))
				ouid = ogid = atoi(v);
			else {
				fprintf(stderr, "ftpmount: owner=%s: no such user\n", v);
				return -1;
			}
		} else
			return -1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct addrinfo hints, *ai;
	char *a, *at, *c, *sl;
	int i = 1, e, n;
	static char opts[64];

	for (; i < argc && argv[i][0] == '-'; i++)
		if (!strcmp(argv[i], "-t"))
			trace = 1;
		else if (!strcmp(argv[i], "-o") && i + 1 < argc) {
			strncpy(opts, argv[++i], sizeof opts - 1);
		} else
			goto usage;
	if (argc - i != 2 || strncmp(argv[i], "ftp://", 6)) {
usage:
		fprintf(stderr, "usage: mount [-t] [-o user=NAME,pass=WORD,port=N,owner=NAME] "
				"ftp://[user[:password]@]host[:port]/path /dir\n");
		return 2;
	}
	if (argv[i + 1][0] != '/') {
		fprintf(stderr, "ftpmount: %s: give the directory's full path\n", argv[i + 1]);
		return 2;
	}
	/* the address, then the options, which are the stronger */
	a = argv[i] + 6;
	if ((sl = strchr(a, '/'))) {
		if (strlen(sl) >= sizeof path)
			goto big;
		strcpy(path, sl);
		*sl = 0;
	} else
		strcpy(path, "/");
	if ((at = strrchr(a, '@'))) {
		*at++ = 0;
		if ((c = strchr(a, ':'))) {
			*c++ = 0;
			if (strlen(c) < sizeof pass)
				strcpy(pass, c);
		}
		if (*a && strlen(a) < sizeof user)
			strcpy(user, a);
		a = at;
	}
	if ((c = strchr(a, ':'))) {
		*c++ = 0;
		port = atoi(c);
	}
	if (strlen(a) >= sizeof host) {
big:
		fprintf(stderr, "ftpmount: %s: too long\n", argv[i]);
		return 1;
	}
	strcpy(host, a);
	if (opts[0] && option(opts) < 0)
		goto usage;
	n = strlen(path);
	while (n > 1 && path[n - 1] == '/')
		path[--n] = 0;
	if (port == 21)
		snprintf(from, sizeof from, "ftp://%s%s", host, path);
	else
		snprintf(from, sizeof from, "ftp://%s:%u%s", host, port, path);
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if ((e = getaddrinfo(host, "21", &hints, &ai))) {
		fprintf(stderr, "ftpmount: %s: %s\n", host, gai_strerror(e));
		return 1;
	}
	memcpy(&srv, ai->ai_addr, sizeof srv);
	freeaddrinfo(ai);
	nd[RFS_ROOT].type = T_DIR;
	nd[RFS_ROOT].mode = S_IFDIR | 0755;
	nd[RFS_ROOT].nlink = 2;
	if (setjmp(failed)) {		/* the first listing failed */
		if (failerr == EACCES && rtext[0])
			fprintf(stderr, "ftpmount: %s: %s\n", from, rtext);
		else
			fprintf(stderr, "ftpmount: %s: %s\n", from, strerror(failerr));
		hangup();
		return 1;
	}
	list(RFS_ROOT);
	if ((ch = rfsmount(argv[i + 1], from)) < 0) {
		fprintf(stderr, "ftpmount: %s: %s\n", argv[i + 1], strerror(errno));
		hangup();
		return 1;
	}
	patient = 1;
	if ((n = fork()) < 0) {
		perror("ftpmount: fork");
		return 1;
	}
	if (n)
		return 0;		/* the mount stays; the child serves it */
	setpgrp();
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	chdir("/");
	if (trace) {			/* a daemon's trace goes to a file */
		int t = open("/tmp/ftpmount.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (t >= 0) {
			dup2(t, 2);
			close(t);
		}
		fprintf(stderr, "serving %s on %s\n", from, argv[i + 1]);
	}
	serve();
	endxfer();
	if (ctl >= 0) {
		send_("QUIT%s", "");
		hangup();
	}
	return 0;
}
