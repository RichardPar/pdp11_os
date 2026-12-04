/* dndir, dntype, dncopy, dndel, dnrename: files on other DECnet nodes, by
 * way of their FAL (object 17), in DAP.  One program; argv[0] says which.
 *
 *	dndir 'NODE::spec'			list files
 *	dntype 'NODE::file'			to standard output
 *	dncopy [-a|-b] 'NODE::files' local	a wildcard goes into a directory
 *	dncopy [-a|-b] local... 'NODE::dest'	several go into NODE::[DIR] or
 *						NODE::dir/ or NODE::
 *	dndel 'NODE::spec'
 *	dnrename 'NODE::file' newname
 *
 * NODE"user password account"::file gives access control.  -a is text, a
 * record a line; -b is bytes as stored.  Without either, a file sent is text
 * if it looks like it, and one received if its records imply line ends.
 * -t traces the DAP messages.
 *
 * The message sequences are those of PathNoWorks's NFT, which works with
 * VMS, RSX and PyDECnet's and cppdecnet's FALs:
 *   directory: Access(DIRECTORY) -> Name..., Attributes, Date, Protection,
 *		[Ack] for each file; then Access Complete
 *   get:	Attributes, Access(OPEN) -> Attributes [Name] Ack;
 *		Control(CONNECT) -> Ack; Control(GET) -> Data... Status(EOF);
 *		Access Complete(CLOSE); after the last file, Access Complete
 *   put:	Attributes, Access(CREATE) -> Attributes [Name] Ack;
 *		Control(CONNECT) -> Ack; Control(PUT), Data...;
 *		Access Complete(CLOSE) -> Access Complete */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netdnet/dn.h>

#define MSGMAX 1472		/* dnetd's longest message */
#define BLK 512

/* message types */
#define T_CONFIG 1
#define T_ATTR 2
#define T_ACCESS 3
#define T_CONTROL 4
#define T_ACK 6
#define T_COMPLETE 7
#define T_DATA 8
#define T_STATUS 9
#define T_DATE 13
#define T_PROT 14
#define T_NAME 15

/* access functions */
#define A_OPEN 1
#define A_CREATE 2
#define A_RENAME 3
#define A_ERASE 4
#define A_DIR 6

/* control functions, record access */
#define C_GET 1
#define C_CONNECT 2
#define C_PUT 4
#define RB_SEQF 3

/* access complete */
#define AC_CLOSE 1

/* attribute menu bits, and values */
#define M_DATATYPE 0
#define M_ORG 1
#define M_RFM 2
#define M_RAT 3
#define M_MRS 5
#define M_EBK 18
#define M_FFB 19
#define DT_ASCII 0
#define DT_IMAGE 1
#define FB_FIX 1
#define FB_VAR 2
#define FB_VFC 3
#define RAT_FTN 0
#define RAT_CR 1
#define RAT_PRN 2

/* name types */
#define N_FILESPEC 0
#define N_FILENAME 1
#define N_DIRNAME 2
#define N_VOLNAME 3

#define MODE_AUTO 0
#define MODE_TEXT 1
#define MODE_BINARY 2

static const char *me;
static int fd = -1, trace;
#ifndef DAPLIB
static int mode;
#endif
static char node[3 * 40 + 16];	/* as given, with any access control */

static u8 rb[MSGMAX];		/* what came in */
static int rlen, rpos;
static u8 tb[MSGMAX];		/* what goes out */
static int tlen;

/* One message received: its type and body. */
static struct msg {
	int type;
	u8 *b;
	int n;
} m;

/* The file's attributes, as far as we use them. */
static struct attr {
	u8 menu[3];		/* bits 0-20 */
	u8 dt, rfm, rat, fsz;
	unsigned long ebk;
	u16 ffb;
} at;

static char name[256];		/* the last Name's text */
static int nametype;

/* A failure ends the command; in dnmount, the request (see there). */
#ifdef DNMOUNT
#include <setjmp.h>
static jmp_buf failed;
static int failerr;		/* errno for the reply */
static int linklost;		/* the link went: worth trying again */
static int dapbroken;		/* the link is out of step: drop it */
/* STOP: a failure in the middle of an exchange; REFUSE: the FAL said no,
 * or the request cannot be done, and the link is still in step. */
#define STOP(e) (dapbroken = 1, failerr = (e), longjmp(failed, 1))
#define REFUSE(e) (failerr = (e), longjmp(failed, 1))
static int quiet;		/* a daemon now: failures are replies */
#define SAY (!quiet || trace)
#else
#define STOP(e) exit(1)
#define REFUSE(e) exit(1)
#define SAY 1
#endif

static void die(const char *fmt, const char *a)
{
	if (SAY) {
		fprintf(stderr, "%s: ", me);
		fprintf(stderr, fmt, a);
		fputc('\n', stderr);
	}
	STOP(EIO);
}

/* ---- sending ---- */

static void begin(int type)
{
	tb[0] = type;
	tb[1] = 0;			/* FLAGS: none */
	tlen = 2;
}

static void b1(unsigned v) { tb[tlen++] = v; }
static void b2(unsigned v) { tb[tlen++] = v; tb[tlen++] = v >> 8; }

/* An EX-n field from a bit list; the bits must be in order. */
static void ex(const u8 *bits, int n)
{
	u8 g[12];
	int i, top = 0;
	memset(g, 0, sizeof g);
	for (i = 0; i < n; i++) {
		g[bits[i] / 7] |= 1 << bits[i] % 7;
		if (bits[i] / 7 > top)
			top = bits[i] / 7;
	}
	for (i = 0; i <= top; i++)
		tb[tlen++] = g[i] | (i < top ? 0x80 : 0);
}

static void ex0(void) { tb[tlen++] = 0; }

static void image(const void *p, int n)
{
	if (n > 255)
		n = 255;
	tb[tlen++] = n;
	memcpy(tb + tlen, p, n);
	tlen += n;
}

/* With -t (or fald's -d), each message in hex too. */
static void hex(const char *dir, const u8 *p, int n)
{
	int i;
	fprintf(stderr, "dap%s type %d, %d bytes:", dir, p[0], n);
	for (i = 0; i < n; i++)
		fprintf(stderr, " %02x", p[i]);
	fputc('\n', stderr);
}

static void sendmsg1(void)
{
	if (trace)
		hex(">", tb, tlen);
	if (write(fd, tb, tlen) != tlen) {
#ifdef DNMOUNT
		linklost = 1;
#endif
		die("lost the connection: %s", strerror(errno));
	}
}

static void config(void)
{
	/* What PathNoWorks and PyDECnet send, known to suit VMS and RSX:
	 * sequential files, file transfer mode, blocking, 2-byte lengths,
	 * directory, date and protection attributes, sequential record
	 * access, wildcards, names. */
#ifdef DAPSERVER			/* fald: delete and rename too */
	static const u8 cap[] = { 1, 5, 18, 20, 25, 26, 27, 31, 33, 37, 38, 40 };
#else
	static const u8 cap[] = { 1, 5, 18, 20, 25, 26, 27, 33, 38, 40 };
#endif
	begin(T_CONFIG);
	b2(MSGMAX);
#ifdef DAPSERVER
	/* VMS and RMS-32, as cppdecnet's FAL says: VMS will not create a
	 * file of records on a file system it takes for ULTRIX's. */
	b1(7);
	b1(3);
#else
	b1(192);			/* the operating system: other */
	b1(13);				/* the file system: Ultrix's */
#endif
	b1(7), b1(0), b1(0), b1(0), b1(0);	/* DAP 7.0 */
	ex(cap, sizeof cap);
	sendmsg1();
}

/* ---- receiving ---- */

static int recvmsg1(void);

/* The next message; a Configuration (VMS repeats it) is answered. */
static int next(void)
{
	for (;;) {
		if (!recvmsg1()) {
#ifdef DNMOUNT
			linklost = 1;
#endif
			die("%s", "the FAL closed the connection");
		}
		if (m.type == T_CONFIG) {
			config();
			continue;
		}
		return m.type;
	}
}

static int recvmsg1(void)
{
	int hdr, end, flags, start;
	if (rpos >= rlen) {
		rlen = read(fd, rb, sizeof rb);
		rpos = 0;
		if (rlen <= 0)
			return 0;
	}
	start = rpos;
	m.type = rb[rpos];
	hdr = rpos + 1;
	end = rlen;
	if (hdr < rlen) {
		flags = rb[hdr++];
		while (rb[hdr - 1] & 0x80 && hdr < rlen)
			hdr++;
		if (flags & 1)		/* STREAMID */
			hdr++;
		if (flags & 2) {	/* LENGTH, maybe LEN256 */
			int n = rb[hdr++];
			if (flags & 4)
				n |= rb[hdr++] << 8;
			end = hdr + n;
			if (end > rlen)
				end = rlen;
		}
		if (flags & 8)		/* BITCNT */
			hdr++;
		if (hdr > end)
			hdr = end;
	}
	m.b = rb + hdr;
	m.n = end - hdr;
	rpos = end;
	if (trace)
		hex("<", rb + start, end - start);
	return 1;
}

/* Reading a body: fields past its end take their defaults. */
static u8 *rp, *re;

static unsigned long rb_n(int n)
{
	unsigned long v = 0;
	int i;
	for (i = 0; i < n && rp < re; i++)
		v |= (unsigned long)*rp++ << 8 * i;
	return v;
}

/* EX-n: the first byte's seven bits, the rest skipped. */
static unsigned rex(u8 *all)
{
	unsigned v;
	int i = 0;
	if (rp >= re)
		return 0;
	v = *rp & 0x7f;
	do {
		if (all && i < 3)
			all[i] = *rp & 0x7f;
		i++;
	} while (*rp++ & 0x80 && rp < re);
	return v;
}

static int rimage(char *out, int max)
{
	int n;
	if (rp >= re)
		return 0;
	n = *rp++;
	if (n > re - rp)
		n = re - rp;
	if (out) {
		int k = n < max - 1 ? n : max - 1;
		memcpy(out, rp, k);
		out[k] = 0;
	}
	rp += n;
	return n;
}

static unsigned long rimageint(void)
{
	unsigned long v = 0;
	int n, i;
	if (rp >= re)
		return 0;
	n = *rp++;
	for (i = 0; i < n && rp < re; i++, rp++)
		if (i < 4)
			v |= (unsigned long)*rp << 8 * i;
	return v;
}

static int has(int bit) { return at.menu[bit / 7] >> bit % 7 & 1; }

static void attributes(void)
{
	u8 tmp[3];
	memset(&at, 0, sizeof at);
	at.rfm = FB_FIX;
	rp = m.b;
	re = m.b + m.n;
	rex(at.menu);
	if (has(0)) at.dt = rex(0);
	if (has(1)) rb_n(1);
	if (has(2)) at.rfm = rb_n(1);
	if (has(3)) at.rat = rex(0);
	if (has(4)) rb_n(2);		/* bls */
	if (has(5)) rb_n(2);		/* mrs */
	if (has(6)) rimageint();	/* alq */
	if (has(7)) rb_n(1);		/* bks */
	if (has(8)) at.fsz = rb_n(1);
	if (has(9)) rimageint();	/* mrn */
	if (has(10)) rimage(0, 0);	/* runsys */
	if (has(11)) rb_n(2);		/* deq */
	if (has(12)) rex(tmp);		/* fop */
	if (has(13)) rb_n(1);		/* bsz */
	if (has(14)) rex(tmp);		/* dev */
	if (has(15)) rex(tmp);		/* sdc */
	if (has(16)) rb_n(2);		/* lrl */
	if (has(17)) rimageint();	/* hbk */
	if (has(18)) at.ebk = rimageint();
	if (has(19)) at.ffb = rb_n(2);
}

/* The size in bytes, or -1 if not given. */
static long size(void)
{
	if (!has(M_EBK))
		return -1;
	return at.ebk ? (long)(at.ebk - 1) * BLK + (has(M_FFB) ? at.ffb : 0) : 0;
}

static int text(void) { return at.rat & (1 << RAT_CR | 1 << RAT_FTN | 1 << RAT_PRN); }

static void getname(void)
{
	u8 t[3];
	rp = m.b;
	re = m.b + m.n;
	rex(t);
	nametype = t[0];
	rimage(name, sizeof name);
}

#ifndef DAPLIB			/* the requester's side */
/* ---- status ---- */

static const struct { u16 code; const char *text; } rms[] = {
	{ 040, "directory not found" },
	{ 041, "device not ready" },
	{ 047, "end of file" },
	{ 055, "file already exists" },
	{ 060, "file is locked by another user" },
	{ 062, "file not found" },
	{ 063, "error in file name" },
	{ 065, "device or file full" },
	{ 0125, "privilege violation" },
	{ 0132, "file read error" },
	{ 0163, "file write error" },
	{ 0307, "no more files" },
	{ 0, 0 }
};

static const char *const mac[] = {
	"pending", "success", "unsupported", "", "open error", "transfer error",
	"transfer warning", "close error", "format error", "invalid field",
	"out of sync"
};

static unsigned statuscode(void)
{
	return m.n >= 2 ? m.b[0] | m.b[1] << 8 : 0;
}

static void fail(void)
{
	unsigned s = statuscode(), maccode = s >> 12, mic = s & 07777;
	const char *t = 0;
	int i;
	if (maccode == 4 || maccode == 5 || maccode == 6 || maccode == 7)
		for (i = 0; rms[i].text; i++)
			if (rms[i].code == mic)
				t = rms[i].text;
	if (!SAY)
		;
	else if (t)
		fprintf(stderr, "%s: %s\n", me, t);
	else
		fprintf(stderr, "%s: %s, code %o\n", me, maccode < 11 ? mac[maccode] : "error", mic);
	REFUSE(mic == 062 || mic == 040 || mic == 0307 ? ENOENT : mic == 0125 ? EACCES :
	     mic == 055 ? EEXIST : mic == 065 ? ENOSPC : mic == 060 ? EBUSY : EIO);
}

/* Messages up to an Ack; a failure stops everything. */
static void expect_ack(const char *what)
{
	int t = next();
	if (t == T_STATUS)
		fail();
	if (t != T_ACK)
		die("the FAL answered %s out of turn", what);
}

/* Up to Access Complete, or a success status. */
static void expect_complete(const char *what)
{
	for (;;) {
		int t = next();
		if (t == T_COMPLETE)
			return;
		if (t == T_STATUS) {
			if (statuscode() >> 12 == 1)
				return;
			fail();
		}
		if (t != T_ACK && t != T_NAME)
			die("the FAL answered %s out of turn", what);
	}
}

/* ---- connecting ---- */

/* "NODE"user pw"::path": connect to its FAL; the path. */
static char *open_remote(const char *spec)
{
	const char *c = strstr(spec, "::");
	int n;
	if (!c)
		die("%s: not a remote file (NODE::file)", spec);
	n = c - spec;
	if (n >= (int)sizeof node)
		die("%s: node too long", spec);
	if (fd >= 0) {
		if (strncasecmp(node, spec, n) || node[n])
			die("%s: one node at a time", spec);
		return (char *)c + 2;
	}
	memcpy(node, spec, n);
	node[n] = 0;
	if ((fd = dnet_conn(node, "17", SOCK_SEQPACKET, 0, 0, 0, 0)) < 0) {
		char *q = strchr(node, '"');
		if (q)
			*q = 0;
		if (SAY)
			fprintf(stderr, "%s: %s: %s\n", me, node,
				dnet_lastreason() ? dnet_reason(dnet_lastreason()) : strerror(errno));
		STOP(dnet_lastreason() == DNR_ACCESS ? EACCES : EIO);
	}
	config();
	if (!recvmsg1() || m.type != T_CONFIG)
		die("%s", "the FAL did not send its configuration");
	return (char *)c + 2;
}

/* The node as shown: without access control. */
static char *nodename(void)
{
	static char b[16];
	char *q;
	int n = strcspn(node, "\"");
	if (n >= (int)sizeof b)
		n = sizeof b - 1;
	memcpy(b, node, n);
	b[n] = 0;
	for (q = b; *q; q++)
		*q = toupper((unsigned char)*q);
	return b;
}

static void daccess(int func, const char *spec, int fac, int display)
{
	u8 bits[4];
	int n = 0;
	begin(T_ACCESS);
	b1(func);
	ex0();				/* accopt */
	image(spec, strlen(spec));
	if (fac >= 0) {
		bits[0] = fac;
		ex(bits, 1);
		if (fac == 1) {		/* get: others may read too */
			bits[0] = 1;
			ex(bits, 1);
		} else
			ex0();
	} else {
		bits[0] = 1;		/* get */
		ex(bits, 1);
		ex(bits, 1);
	}
	if (display & 1) bits[n++] = 0;		/* main attributes */
	if (display & 2) bits[n++] = 4;		/* dates */
	if (display & 4) bits[n++] = 5;		/* protection */
	if (display & 8) bits[n++] = 8;		/* name */
	if (n)
		ex(bits, n);
	else
		ex0();
	sendmsg1();
}

static void control(int func)
{
	static const u8 rac[] = { 0 };
	begin(T_CONTROL);
	b1(func);
	if (func == C_CONNECT)
		ex0();
	else {
		ex(rac, 1);
		b1(RB_SEQF);
	}
	sendmsg1();
}

static void complete(int func)
{
	begin(T_COMPLETE);
	b1(func);
	ex0();				/* fop */
	sendmsg1();
}

/* The attributes we ask for, or give a file we create. */
static void want(int how, long len)
{
	u8 menu[5], bit[1];
	int n = 0;
	begin(T_ATTR);
	if (how == MODE_AUTO) {		/* the file as it is */
		ex0();
		sendmsg1();
		return;
	}
	menu[n++] = M_DATATYPE;
	if (len >= -1)
		menu[n++] = M_ORG;
	menu[n++] = M_RFM;
	if (how == MODE_TEXT)
		menu[n++] = M_RAT;
	else if (len >= -1)
		menu[n++] = M_MRS;
	ex(menu, n);
	bit[0] = how == MODE_TEXT ? DT_ASCII : DT_IMAGE;
	ex(bit, 1);
	if (len >= -1)
		b1(0);			/* sequential */
	/* Binary as fixed 512 byte records only if whole blocks: VMS refuses
	 * a short last fixed record, and padding it would change the file. */
	b1(how == MODE_TEXT ? FB_VAR : len >= 0 && len % BLK == 0 ? FB_FIX : FB_VAR);
	if (how == MODE_TEXT) {
		bit[0] = RAT_CR;
		ex(bit, 1);
	} else if (len >= -1)
		b2(BLK);
	sendmsg1();
}

#if !defined(DNMOUNT) && !defined(DAPLIB)
/* ---- directory ---- */

static int dir(const char *spec)
{
	char *path = open_remote(spec), here[160], where[160];
	char date[20], prot[24], owner[44];
	int files = 0, t;
	unsigned long blocks = 0;
	char vol[64], dn[96], fname[96];

	vol[0] = dn[0] = where[0] = 0;
	daccess(A_DIR, *path ? path : "*.*", -1, 1 | 2 | 4 | 8);
	fname[0] = 0;
	for (;;) {
		t = next();
		if (t == T_NAME) {
			getname();
			if (nametype & 1 << N_VOLNAME)
				strcpy(vol, name);
			else if (nametype & 1 << N_DIRNAME)
				strncpy(dn, name, sizeof dn - 1);
			else if (nametype & 1 << N_FILENAME || (nametype & 1 << N_FILESPEC && !fname[0])) {
				if (fname[0])
					goto show;
				strncpy(fname, name, sizeof fname - 1);
				fname[sizeof fname - 1] = 0;
				memset(&at, 0, sizeof at);
				date[0] = prot[0] = owner[0] = 0;
			}
			continue;
		}
		if (t == T_ATTR) {
			attributes();
			continue;
		}
		if (t == T_DATE) {
			rp = m.b, re = m.b + m.n;
			{
				u8 menu[3] = { 0 };
				rex(menu);
				date[0] = 0;
				if (menu[0] & 1) {		/* created */
					memcpy(date, rp, re - rp < 18 ? re - rp : 18);
					date[re - rp < 18 ? re - rp : 18] = 0;
					rp += 18;
				}
				if (menu[0] & 2 && rp + 18 <= re) {	/* revised */
					memcpy(date, rp, 18);
					date[18] = 0;
				}
			}
			continue;
		}
		if (t == T_PROT) {
			u8 menu[3] = { 0 }, d[3] = { 0, 0, 0 };
			int k, i;
			char *p = prot;
			rp = m.b, re = m.b + m.n;
			rex(menu);
			owner[0] = 0;
			if (menu[0] & 1)
				rimage(owner, sizeof owner);
			if (menu[0] & 2)
				rex(0);			/* system */
			*p++ = '(';
			for (k = 1; k < 4; k++) {	/* owner, group, world */
				if (menu[0] & 1 << (k + 1))
					d[k - 1] = rex(0), i = 1;
				else
					i = 0;
				if (i) {
					if (!(d[k - 1] & 1)) *p++ = 'R';
					if (!(d[k - 1] & 2)) *p++ = 'W';
					if (!(d[k - 1] & 4)) *p++ = 'E';
					if (!(d[k - 1] & 8)) *p++ = 'D';
				}
				*p++ = k < 3 ? ',' : ')';
			}
			*p = 0;
			continue;
		}
		if (t == T_ACK || t == T_COMPLETE) {
			if (fname[0]) {
show:				sprintf(here, "%s%s", vol, dn);
				if (!files || strcmp(here, where)) {
					if (files)
						putchar('\n');
					printf("Directory %s::%s\n\n", nodename(), here);
					strcpy(where, here);
				}
				files++;
				{
					long s = size();
					char sz[12] = "";
					if (s >= 0) {
						unsigned long b = at.ebk ? (has(M_FFB) && !at.ffb ? at.ebk - 1 : at.ebk) : 0;
						sprintf(sz, "%lu", b);
						blocks += b;
					}
					if (strlen(fname) > 24)	/* on a line of its own, as VMS */
						printf("%s\n%24s", fname, "");
					else
						printf("%-24s", fname);
					printf(" %6s  %-18s", sz, date);
				}
				if (owner[0])
					printf("  %s", owner);
				if (prot[0])
					printf("  %s", prot);
				putchar('\n');
				fname[0] = 0;
				if (t == T_NAME) {	/* the next file's name, already here */
					strncpy(fname, name, sizeof fname - 1);
					memset(&at, 0, sizeof at);
					date[0] = prot[0] = owner[0] = 0;
					continue;
				}
			}
			if (t == T_COMPLETE)
				break;
			continue;
		}
		if (t == T_STATUS) {
			unsigned s = statuscode();
			if (s >> 12 == 1)
				continue;
			if ((s & 07777) == 062 || (s & 07777) == 0307)
				break;		/* none */
			fail();
		}
	}
	if (!files)
		printf("No files found.\n");
	else
		printf("\nTotal of %d file%s, %lu block%s.\n", files, files == 1 ? "" : "s",
		       blocks, blocks == 1 ? "" : "s");
	return 0;
}

#endif

#ifndef DAPLIB
/* ---- reading ---- */

static char obuf[BLK];
static int olen, ofd;
static long owritten, olimit;

static void flushout(void)
{
	if (olen && write(ofd, obuf, olen) != olen)
		die("writing: %s", strerror(errno));
	olen = 0;
}

static void out(const u8 *p, int n)
{
	while (n > 0) {
		int k = (int)sizeof obuf - olen;
		if (k > n)
			k = n;
		memcpy(obuf + olen, p, k);
		olen += k, p += k, n -= k;
		if (olen == (int)sizeof obuf)
			flushout();
	}
}

/* One record of the file, made local. */
static void record(int astext, u8 *p, int n)
{
	if (astext) {
		if (at.rfm == FB_VFC) {	/* print control bytes first */
			int f = at.fsz ? at.fsz : 2;
			p += f < n ? f : n;
			n -= f < n ? f : n;
		}
		while (n > 0 && (p[n - 1] == '\n' || p[n - 1] == '\r'))
			n--;
		out(p, n);
		out((const u8 *)"\n", 1);
		return;
	}
	if (olimit >= 0) {		/* the last block is padded */
		if (owritten >= olimit)
			return;
		if (n > olimit - owritten)
			n = olimit - owritten;
	}
	owritten += n;
	out(p, n);
}

/* The local name for a remote file: after its directory, before its
 * version; lower case if it was all upper. */
#define NAMEMAX 14

static char *localname(const char *spec)
{
	static char b[64];
	const char *s = spec, *p;
	char *q;
	int lower = 1;
	for (p = spec; *p; p++)
		if (strchr("]>:/", *p))
			s = p + 1;
	strncpy(b, s, sizeof b - 1);
	b[sizeof b - 1] = 0;
	if ((q = strchr(b, ';')))
		*q = 0;
	if (b[0] && b[strlen(b) - 1] == '.')
		b[strlen(b) - 1] = 0;
	for (q = b; *q; q++)
		if (islower((unsigned char)*q))
			lower = 0;
	if (lower)
		for (q = b; *q; q++)
			*q = tolower((unsigned char)*q);
	/* Names here are at most 14 characters: keep the extension, and
	 * shorten what comes before it. */
	if (strlen(b) > NAMEMAX) {
		int e = (q = strrchr(b, '.')) && strlen(q) <= 5 ? strlen(q) : 0;
		memmove(b + NAMEMAX - e, b + strlen(b) - e, e + 1);
		b[NAMEMAX] = 0;
	}
	return b;
}

static int isdir(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
}

/* Every file matching spec, into to: a file, a directory, or - for standard
 * output.  Returns the number copied. */
static int get(const char *spec, const char *to, int verbose)
{
	char *path = open_remote(spec), lpath[160], shown[160];
	int copied = 0, t, astext, todir = strcmp(to, "-") && isdir(to);

	want(mode, -2);
	daccess(A_OPEN, path, 1, 1 | 8);
	for (;;) {
		int got = 0;
		shown[0] = 0;
		for (;;) {
			t = next();
			if (t == T_NAME) {
				getname();
				if (nametype & (1 << N_FILENAME | 1 << N_FILESPEC))
					strncpy(shown, name, sizeof shown - 1), shown[sizeof shown - 1] = 0;
			} else if (t == T_ATTR) {
				attributes();
				got = 1;
			} else if (t == T_STATUS) {
				if (statuscode() >> 12 != 1)
					fail();
			} else if (t == T_COMPLETE)
				return copied;
			else if (t == T_ACK)
				break;
		}
		if (!got)
			die("%s: the FAL sent no attributes", path);
		if (!shown[0])
			strcpy(shown, path);
		if (!strcmp(to, "-"))
			ofd = 1;
		else {
			if (todir)
				sprintf(lpath, "%s/%s", to, localname(shown));
			else if (copied)
				die("%s: copying several files needs a directory", to);
			else
				strcpy(lpath, to);
			if ((ofd = open(lpath, O_WRONLY | O_CREAT | O_TRUNC, 0666)) < 0) {
				fprintf(stderr, "%s: %s: %s\n", me, lpath, strerror(errno));
				STOP(errno);
			}
		}
		control(C_CONNECT);
		expect_ack("CONNECT");
		control(C_GET);
		astext = mode == MODE_TEXT || (mode == MODE_AUTO && text());
		owritten = 0;
		olimit = astext ? -1 : size();
		olen = 0;
		for (;;) {
			t = next();
			if (t == T_DATA) {
				rp = m.b, re = m.b + m.n;
				rimageint();		/* record number */
				record(astext, rp, re - rp);
			} else if (t == T_STATUS) {
				if ((statuscode() & 07777) == 047)
					break;
				flushout();
				fail();
			} else
				die("%s: the FAL broke off the transfer", shown);
		}
		flushout();
		if (ofd != 1)
			close(ofd);
		if (verbose && ofd != 1)
			printf("%s::%s -> %s\n", nodename(), shown, lpath);
		copied++;
		complete(AC_CLOSE);
	}
}

/* ---- writing ---- */

/* Text, to look at: no NULs, and hardly any other control characters. */
static int looks_text(const u8 *p, int n)
{
	int odd = 0, i;
	for (i = 0; i < n; i++) {
		if (!p[i])
			return 0;
		if (p[i] < 0x20 && p[i] != '\n' && p[i] != '\r' && p[i] != '\t' && p[i] != '\f')
			odd++;
	}
	return odd * 100 <= n;
}

static unsigned long recnum;

static void data(const u8 *p, int n)
{
	u8 r[4];
	int k = 0;
	unsigned long v = recnum++;
	begin(T_DATA);
	while (v)
		r[k++] = v, v >>= 8;
	image(r, k);
	memcpy(tb + tlen, p, n);
	tlen += n;
	sendmsg1();
}

/* One local file to spec, a remote file or directory. */
static void put(const char *from, const char *spec, int verbose)
{
	char *path = open_remote(spec), rpath[160];
	static u8 buf[MSGMAX - 16];
	int f, n, len = 0, astext, t;
	long total;
	struct stat st;

	if ((f = open(from, O_RDONLY)) < 0 || fstat(f, &st) < 0) {
		fprintf(stderr, "%s: %s: %s\n", me, from, strerror(errno));
		STOP(errno);
	}
	if ((st.st_mode & S_IFMT) == S_IFDIR)
		die("%s: is a directory", from);
	total = st.st_size;
	n = path[0] ? strlen(path) : 0;
	if (!n || strchr("]>:/", path[n - 1])) {	/* into a directory */
		const char *b = strrchr(from, '/');
		sprintf(rpath, "%s%s", path, b ? b + 1 : from);
	} else
		strcpy(rpath, path);
	len = read(f, buf, BLK);
	astext = mode == MODE_TEXT || (mode == MODE_AUTO && len >= 0 && looks_text(buf, len));
	want(astext ? MODE_TEXT : MODE_BINARY, total);
	daccess(A_CREATE, rpath, 0, 1 | 8);
	name[0] = 0;
	for (;;) {
		t = next();
		if (t == T_NAME)
			getname();
		else if (t == T_STATUS)
			fail();
		else if (t == T_ACK)
			break;
	}
	control(C_CONNECT);
	expect_ack("CONNECT");
	begin(T_CONTROL);		/* PUT, file transfer mode */
	b1(C_PUT);
	{
		static const u8 rac[] = { 0 };
		ex(rac, 1);
	}
	b1(RB_SEQF);
	sendmsg1();
	recnum = 0;
	if (astext) {
		/* A record a line, without its line end. */
		int have = len > 0 ? len : 0, start, i;
		for (;;) {
			start = 0;
			for (i = 0; i < have; i++)
				if (buf[i] == '\n') {
					int e = i;
					if (e > start && buf[e - 1] == '\r')
						e--;
					data(buf + start, e - start);
					start = i + 1;
				}
			if (start == 0 && have == (int)sizeof buf) {	/* a very long line */
				data(buf, have);
				have = 0;
			} else {
				memmove(buf, buf + start, have - start);
				have -= start;
			}
			n = read(f, buf + have, sizeof buf - have);
			if (n <= 0)
				break;
			have += n;
		}
		if (have > 0)
			data(buf, have);
	} else {
		/* 512 byte records; the last may be short. */
		int have = len > 0 ? len : 0;
		for (;;) {
			while (have < BLK && (n = read(f, buf + have, BLK - have)) > 0)
				have += n;
			if (!have)
				break;
			data(buf, have);
			if (have < BLK)
				break;
			have = 0;
		}
	}
	close(f);
	complete(AC_CLOSE);
	expect_complete("CLOSE");
	if (verbose)
		printf("%s -> %s::%s\n", from, nodename(), name[0] ? name : rpath);
}
#endif /* DAPLIB */

#endif /* DAPLIB */

#if !defined(DNMOUNT) && !defined(DAPLIB)
/* ---- the commands ---- */

static int usage(void)
{
	if (!strcmp(me, "dndir"))
		fprintf(stderr, "usage: dndir [-t] 'NODE::spec'\n");
	else if (!strcmp(me, "dntype"))
		fprintf(stderr, "usage: dntype [-t] 'NODE::file'\n");
	else if (!strcmp(me, "dndel"))
		fprintf(stderr, "usage: dndel [-t] 'NODE::spec'\n");
	else if (!strcmp(me, "dnrename"))
		fprintf(stderr, "usage: dnrename [-t] 'NODE::file' newname\n");
	else
		fprintf(stderr, "usage: dncopy [-abvt] 'NODE::files' local\n"
			"       dncopy [-abvt] local... 'NODE::dest'\n");
	fprintf(stderr, "Access control: 'NODE\"user password\"::file'\n");
	return 2;
}

int main(int argc, char **argv)
{
	char *p = strrchr(argv[0], '/'), *s;
	int i = 1, verbose = 0, n;

	me = p ? p + 1 : argv[0];
	for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
		for (s = argv[i] + 1; *s; s++)
			if (*s == 'a')
				mode = MODE_TEXT;
			else if (*s == 'b')
				mode = MODE_BINARY;
			else if (*s == 'v')
				verbose = 1;
			else if (*s == 't')
				trace = 1;
			else
				return usage();
	argc -= i, argv += i;

	if (!strcmp(me, "dndir"))
		return argc == 1 ? dir(argv[0]) : usage();
	if (!strcmp(me, "dntype")) {
		if (argc != 1)
			return usage();
		mode = MODE_TEXT;
		return get(argv[0], "-", 0) ? 0 : (fprintf(stderr, "%s: no such file\n", me), 1);
	}
	if (!strcmp(me, "dndel")) {
		if (argc != 1)
			return usage();
		p = open_remote(argv[0]);
		daccess(A_ERASE, p, -1, 0);
		expect_complete("DELETE");
		return 0;
	}
	if (!strcmp(me, "dnrename")) {
		u8 bit[1] = { N_FILESPEC };
		if (argc != 2)
			return usage();
		p = open_remote(argv[0]);
		daccess(A_RENAME, p, -1, 0);
		begin(T_NAME);
		ex(bit, 1);
		s = strstr(argv[1], "::") ? strstr(argv[1], "::") + 2 : argv[1];
		image(s, strlen(s));
		sendmsg1();
		expect_complete("RENAME");
		return 0;
	}
	/* dncopy */
	if (argc < 2)
		return usage();
	if (strstr(argv[0], "::")) {
		if (argc != 2 || strstr(argv[1], "::"))
			return usage();
		if ((n = get(argv[0], argv[1], verbose)) == 0) {
			fprintf(stderr, "%s: %s: no such file\n", me, argv[0]);
			return 1;
		}
		return 0;
	}
	if (!strstr(argv[argc - 1], "::")) {
		fprintf(stderr, "%s: one side must be remote (NODE::file); use cp here\n", me);
		return 2;
	}
	if (argc > 2) {
		p = strstr(argv[argc - 1], "::") + 2;
		n = strlen(p);
		if (n && !strchr("]>:/", p[n - 1])) {
			fprintf(stderr, "%s: several files go into a directory: NODE::[DIR], NODE::dir/ or NODE::\n", me);
			return 2;
		}
	}
	for (i = 0; i < argc - 1; i++)
		put(argv[i], argv[argc - 1], verbose);
	return 0;
}
#endif
