/* sethost: log in to another DECnet node, as VMS's SET HOST does.
 *
 *	sethost [-t type] node
 *
 * Speaks CTERM (Network Command Terminal over Terminal Foundation Services)
 * to the node's object 42.  The host drives it: it asks this end to read a
 * line, with a prompt, terminators, and rules for echo and editing, and
 * this end collects the line, echoing and editing, and sends it when a
 * terminator is typed.  What the host writes goes to the terminal as it
 * is, so this terminal is the one the host talks to.  -t says what type to
 * report (default VT100); -d writes every message to and from the host
 * to a file, in hex.
 *
 * Ctrl-] then q ends the session from this end; Ctrl-] twice sends one.
 *
 * A port of PathNoWorks's pnwcterm, written from the DNA Terminal
 * Foundation Services and Command Terminal specifications, where VMS's
 * expectations settle what the specifications leave open. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <sys/socket.h>
#include <netdnet/dn.h>

int gtty(int), stty(int, int);
#define T_RAW 2

#define MSGMAX 1472
#define ESCAPE_KEY 0x1d		/* Ctrl-] */
#define CR 0x0d
#define LF 0x0a
#define ESC 0x1b
#define DEL 0x7f
#define CSI8 0x9b
#define SS3_8 0x8f

/* Foundation messages */
#define F_BIND 1
#define F_UNBIND 2
#define F_REBIND 3		/* PathNoWorks's unbind */
#define F_BIND_ACCEPT 4
#define F_ENTER_MODE 5
#define F_EXIT_MODE 6
#define F_NO_MODE 8
#define F_COMMON_DATA 9
#define F_MODE_DATA 10

/* CTERM messages */
#define M_INITIATE 1
#define M_START_READ 2
#define M_READ_DATA 3
#define M_OOB 4
#define M_UNREAD 5
#define M_CLEAR_INPUT 6
#define M_WRITE 7
#define M_WRITE_COMPLETE 8
#define M_DISCARD_STATE 9
#define M_READ_CHAR 10
#define M_CHARACTERISTICS 11
#define M_CHECK_INPUT 12
#define M_INPUT_COUNT 13
#define M_INPUT_STATE 14

/* read completions */
#define C_TERMINATOR 0
#define C_ESCAPE 1
#define C_BAD_ESCAPE 2
#define C_FULL 4
#define C_TIMEOUT 5
#define C_UNREAD 6
#define C_UNDERFLOW 7

/* character attributes: .FEE DIOO */
#define A_OOB 0x03
#define A_INCLUDE 0x04
#define A_DISCARD 0x08
#define A_ECHO 0x30
#define A_SPECIAL 0x40

#define INMAX 512
#define TAMAX 256

static int fd, oldtty = -1;
static FILE *trace;			/* -d: every message, in hex */

static void dump(const char *dir, const u8 *m, int n)
{
	int i;
	if (!trace)
		return;
	fprintf(trace, "%s", dir);
	for (i = 0; i < n; i++)
		fprintf(trace, " %02x", m[i]);
	fprintf(trace, "\n");
	fflush(trace);
}
static const char *node;

/* ---- characteristics: physical 1-12, logical 1-17, handler 1-11 ---- */

#define K_BOOL 1
#define K_INT 2
#define K_STRING 3
#define K_BITMAP1 4
#define K_BITMAP2 5
#define K_COMPOUND 6

struct chr {
	u8 len, v[16];
};
static struct chr phys[13], logl[18], hand[12];
static u8 attr[256];

static struct chr *chrof(u16 sel)
{
	u8 id = sel, cls = sel >> 8;
	if (cls == 0 && id >= 1 && id <= 12)
		return &phys[id];
	if (cls == 1 && id >= 1 && id <= 17)
		return &logl[id];
	if (cls == 2 && id >= 1 && id <= 11)
		return &hand[id];
	return 0;
}

static int kind(u16 sel)
{
	u8 id = sel;
	switch (sel >> 8) {
	case 0:
		if (id == 1 || id == 2 || id == 3 || id == 5) return K_INT;
		if (id == 9 || id == 10) return K_STRING;
		if (id >= 1 && id <= 12) return K_BOOL;
		break;
	case 1:
		if (id == 2) return K_BITMAP2;
		if (id == 3) return K_STRING;
		if (id >= 9 && id <= 17) return K_INT;
		if (id >= 1 && id <= 8) return K_BOOL;
		break;
	case 2:
		if (id == 2) return K_COMPOUND;
		if (id == 8) return K_INT;
		if (id == 10 || id == 11) return K_BITMAP1;	/* 11 is RSX-11M-PLUS's own */
		if (id >= 1 && id <= 9) return K_BOOL;
		break;
	}
	return 0;
}

static void setbool(struct chr *c, int v) { c->len = 1; c->v[0] = v; }
static void setint(struct chr *c, unsigned v) { c->len = 2; c->v[0] = v; c->v[1] = v >> 8; }
static void setstr(struct chr *c, const char *s)
{
	int n = strlen(s);
	if (n > 15)
		n = 15;
	c->len = n + 1;
	c->v[0] = n;
	memcpy(c->v + 1, s, n);
}

static int flag(struct chr *c) { return c->len && c->v[0] & 1; }
static unsigned intval(struct chr *c) { return c->len >= 2 ? c->v[0] | c->v[1] << 8 : 0; }

static int iscontrol(u8 c) { return c < 0x20 || c == DEL; }

static void initchars(const char *type)
{
	int i;
	setint(&phys[1], 9600);		/* input speed */
	setint(&phys[2], 9600);		/* output speed */
	setint(&phys[3], 8);		/* character size */
	setbool(&phys[4], 0);		/* parity enable */
	setint(&phys[5], 1);		/* parity type */
	for (i = 6; i <= 8; i++)
		setbool(&phys[i], 0);	/* modem, auto baud, management */
	setstr(&phys[9], "");
	setstr(&phys[10], "");
	setbool(&phys[11], 1);		/* eight bit */
	setbool(&phys[12], 0);
	setbool(&logl[1], 0);		/* mode writing allowed */
	setint(&logl[2], 3);		/* terminal attributes */
	setstr(&logl[3], type);
	setbool(&logl[4], 1);		/* output flow control */
	setbool(&logl[5], 0);
	setbool(&logl[6], 0);
	setbool(&logl[7], 1);		/* input flow control */
	setbool(&logl[8], 1);		/* loss notification */
	setint(&logl[9], 80);
	setint(&logl[10], 24);
	for (i = 11; i <= 14; i++)	/* stop, fills, wrap */
		setint(&logl[i], i == 14);
	for (i = 15; i <= 17; i++)	/* tabs, form feed */
		setint(&logl[i], 1);
	setbool(&hand[1], 0);		/* ignore input */
	setbool(&hand[3], 0);		/* ^O pass-through */
	setbool(&hand[4], 0);		/* raise input */
	setbool(&hand[5], 1);		/* normal echo */
	setbool(&hand[6], 1);		/* input escapes */
	setbool(&hand[7], 1);		/* output escapes */
	setint(&hand[8], 0);		/* input count state */
	setbool(&hand[9], 0);		/* auto prompt */
	hand[10].len = hand[11].len = 1;	/* error processing: none */
	/* Control characters echo as ^X, with their special functions;
	 * everything else echoes as itself. */
	for (i = 0; i < 256; i++)
		attr[i] = iscontrol(i) ? A_SPECIAL | 0x20 : 0x10;
}

/* ---- the link and the terminal ---- */

static u8 ob[MSGMAX];
static int olen;

static void tohost(const u8 *m, int n)
{
	dump(">", m, n);
	if (write(fd, m, n) != n) {
		stty(0, oldtty);
		fprintf(stderr, "\r\nsethost: lost the connection to %s\n", node);
		exit(1);
	}
}

/* A CTERM message, in a Foundation common data message. */
static u8 cm[INMAX + 32];
static int cmlen;

static void cbegin(int type, int b1)
{
	cm[0] = type;
	cm[1] = b1;
	cmlen = 2;
}

static void cput(u8 c) { if (cmlen < (int)sizeof cm) cm[cmlen++] = c; }
static void cput16(unsigned v) { cput(v); cput(v >> 8); }

static void csend(void)
{
	static u8 f[sizeof cm + 4];
	f[0] = F_COMMON_DATA;
	f[1] = 0;
	f[2] = cmlen;
	f[3] = cmlen >> 8;
	memcpy(f + 4, cm, cmlen);
	tohost(f, cmlen + 4);
}

static u8 lastout;

static void flushterm(void)
{
	if (olen)
		(void)write(1, ob, olen);
	olen = 0;
}

static void term(const u8 *b, int n)
{
	if (n <= 0)
		return;
	lastout = b[n - 1];
	while (n > 0) {
		int k = (int)sizeof ob - olen;
		if (k > n)
			k = n;
		memcpy(ob + olen, b, k);
		olen += k, b += k, n -= k;
		if (olen == (int)sizeof ob)
			flushterm();
	}
}

static void terms(const char *s) { term((const u8 *)s, strlen(s)); }
static void term1(u8 c) { term(&c, 1); }

/* ---- the read in progress ---- */

static struct {
	int active;
	unsigned max;			/* characters of input allowed */
	u8 prompt[256];
	unsigned plen;
	u8 input[INMAX];
	unsigned ilen;
	u8 terms[32];
	int echo, echoterm;
	unsigned edit;			/* 1 no ^U ^R, 2 none */
	int upcase, escapes;
	unsigned underflow;
	int timed;
	unsigned timeout;
	time_t due;
	u8 esc[16];
	int esclen;
} rd;
static u8 lastterms[32];
static u8 ta[TAMAX];			/* typed ahead */
static int talen, discard, skiplf, unbound;

static time_t now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

static int isterm(u8 c) { return rd.terms[c >> 3] >> (c & 7) & 1; }

static void complete(int code, const u8 *tail, int tlen)
{
	cbegin(M_READ_DATA, code | (talen ? 0x10 : 0));
	cput16(0);			/* low water */
	cput(0);			/* vertical position */
	cput(0);			/* horizontal position */
	cput16(rd.ilen);		/* termination position */
	memcpy(cm + cmlen, rd.input, rd.ilen);
	cmlen += rd.ilen;
	while (tlen-- > 0)
		cput(*tail++);
	rd.active = 0;
	rd.esclen = 0;
	csend();
}

static void echo(u8 c)
{
	unsigned e;
	if (!rd.echo)
		return;
	if (!iscontrol(c)) {
		term1(c);
		return;
	}
	e = (attr[c] & A_ECHO) >> 4;
	if (e == 1)
		term1(c);
	else if (e >= 2) {
		if (c == CR || c == LF)
			terms("\r\n");
		else if (c == ESC)
			terms("$");
		else {
			term1('^');
			term1((c + 64) & 0x7f);
		}
		if (e == 3)
			term1(c);
	}
}

static void rubout(unsigned n)
{
	if (rd.echo)
		while (n--)
			terms("\b \b");
}

static void redisplay(void)
{
	terms("\r\n");
	term(rd.prompt, rd.plen);
	if (rd.echo)
		term(rd.input, rd.ilen);
}

static void readchar(u8 c)
{
	int special;
	if (rd.timed && rd.timeout)
		rd.due = now() + rd.timeout;
	if (rd.upcase && c >= 'a' && c <= 'z')
		c -= 32;

	if (rd.esclen) {		/* an escape sequence: to its end */
		u8 first = rd.esc[0];
		int csi, ss3;
		if (rd.esclen < (int)sizeof rd.esc)
			rd.esc[rd.esclen++] = c;
		csi = first == CSI8 || (rd.esclen > 1 && rd.esc[1] == '[' && first == ESC);
		ss3 = first == SS3_8 || (rd.esclen > 1 && rd.esc[1] == 'O' && first == ESC);
		if (first == ESC && rd.esclen == 2 && (c == '[' || c == 'O'))
			return;
		if (csi) {
			if (c >= 0x20 && c <= 0x3f)
				return;
			complete(c >= 0x40 && c <= 0x7e ? C_ESCAPE : C_BAD_ESCAPE, rd.esc, rd.esclen);
			return;
		}
		if (ss3) {
			complete(c >= 0x20 && c <= 0x7e ? C_ESCAPE : C_BAD_ESCAPE, rd.esc, rd.esclen);
			return;
		}
		if (c >= 0x20 && c <= 0x2f)
			return;
		complete(c >= 0x30 && c <= 0x7e ? C_ESCAPE : C_BAD_ESCAPE, rd.esc, rd.esclen);
		return;
	}
	if (rd.escapes && (c == ESC || c == CSI8 || c == SS3_8)) {
		rd.esc[0] = c;
		rd.esclen = 1;
		return;
	}

	if (isterm(c)) {		/* a terminator ends the read */
		if (rd.echoterm)
			echo(c);
		complete(C_TERMINATOR, &c, 1);
		return;
	}

	special = (attr[c] & A_SPECIAL) && rd.edit < 2;
	if (special && (c == DEL || c == 0x08)) {
		u8 gone;
		if (!rd.ilen) {
			if (rd.underflow == 1)
				term1(7);
			else if (rd.underflow == 2)
				complete(C_UNDERFLOW, 0, 0);
			return;
		}
		gone = rd.input[--rd.ilen];
		rubout(iscontrol(gone) ? 2 : 1);
		return;
	}
	if (special && rd.edit != 1 && (c == 0x15 || c == 0x18)) {	/* ^U, ^X */
		unsigned cols = 0, i;
		for (i = 0; i < rd.ilen; i++)
			cols += iscontrol(rd.input[i]) ? 2 : 1;
		rd.ilen = 0;
		if (c == 0x18)
			talen = 0;
		rubout(cols);
		return;
	}
	if (special && rd.edit != 1 && c == 0x12) {	/* ^R */
		redisplay();
		return;
	}
	if (special && c == 0x17) {			/* ^W */
		unsigned cols = 0;
		while (rd.ilen && rd.input[rd.ilen - 1] == ' ')
			rd.ilen--, cols++;
		while (rd.ilen && rd.input[rd.ilen - 1] != ' ')
			cols += iscontrol(rd.input[--rd.ilen]) ? 2 : 1;
		rubout(cols);
		return;
	}
	if (rd.ilen < sizeof rd.input)
		rd.input[rd.ilen++] = c;
	echo(c);
	if (rd.max && rd.ilen >= rd.max)
		complete(C_FULL, 0, 0);
}

static void feedahead(void)
{
	int had = talen;
	while (rd.active && talen) {
		u8 c = ta[0];
		memmove(ta, ta + 1, --talen);
		readchar(c);
	}
	if (had && !talen && intval(&hand[8])) {
		cbegin(M_INPUT_STATE, 0);
		csend();
	}
}

static u16 get16(const u8 *m, int n, int at) { return at + 1 < n ? m[at] | m[at + 1] << 8 : 0; }

static void startread(const u8 *m, int n)
{
	unsigned long fl;
	unsigned max, eod, timeout, eop, sod, tlen, uu, dd, ii, zz, ee, i, b, dlen;
	const u8 *tset, *data;
	int at;

	if (n < 17)
		return;
	/* FLAGS is three bytes: .... ..EE ZZQT NDDD IIKV FCUU */
	fl = m[1] | (unsigned long)m[2] << 8 | (unsigned long)m[3] << 16;
	max = get16(m, n, 4);
	eod = get16(m, n, 6);
	timeout = get16(m, n, 8);
	eop = get16(m, n, 10);
	sod = get16(m, n, 12);
	at = 16;			/* after LOW-WATER */
	tlen = m[at++];
	if (tlen > (unsigned)(n - at))
		tlen = n - at;
	tset = m + at;
	at += tlen;
	data = m + at;
	dlen = n - at;

	memset(&rd, 0, sizeof rd);
	rd.active = 1;
	uu = fl & 3;
	dd = fl >> 8 & 7;
	ii = fl >> 6 & 3;
	zz = fl >> 14 & 3;
	ee = fl >> 16 & 3;
	rd.underflow = uu;
	rd.edit = dd;
	rd.upcase = ii == 2 || (ii == 0 && flag(&hand[4]));
	rd.echo = !(fl & 0x800) && flag(&hand[5]);
	rd.echoterm = (fl & 0x1000) != 0;
	rd.escapes = ee == 2 || (ee == 0 && flag(&hand[6]));
	if (fl & 0x2000) {
		rd.timed = 1;
		rd.timeout = timeout;
	}
	if (zz == 1) {
		memset(rd.terms, 0, sizeof rd.terms);
		for (i = 0; i < tlen && i < 32; i++)
			rd.terms[i] = tset[i];
		memcpy(lastterms, rd.terms, sizeof lastterms);
	} else if (zz == 2) {
		/* Universal: every control character but ^R ^U ^W BS HT; not DEL,
		 * which is how the user rubs out.  VMS asks for this for DCL. */
		memset(rd.terms, 0, sizeof rd.terms);
		rd.terms[0] = rd.terms[1] = rd.terms[2] = rd.terms[3] = 0xff;
		for (i = 0; i < 5; i++) {
			b = "\022\025\027\010\011"[i];
			rd.terms[b >> 3] &= ~(1 << (b & 7));
		}
	} else
		memcpy(rd.terms, lastterms, sizeof rd.terms);

	if (eop > dlen)
		eop = dlen;
	if (eod > dlen)
		eod = dlen;
	rd.plen = eop < sizeof rd.prompt ? eop : sizeof rd.prompt;
	memcpy(rd.prompt, data, rd.plen);
	if (eod > eop) {
		rd.ilen = eod - eop < sizeof rd.input ? eod - eop : sizeof rd.input;
		memcpy(rd.input, data + eop, rd.ilen);
	}
	rd.max = max > eop ? max - eop : 0;
	if (rd.max > sizeof rd.input)
		rd.max = sizeof rd.input;

	if (fl & 0x4)			/* clear type-ahead */
		talen = 0;
	if (fl & 0x8 && lastout == CR) {	/* format */
		term1(LF);
		if (rd.ilen && rd.input[0] == LF)
			memmove(rd.input, rd.input + 1, --rd.ilen);
	}
	if (sod > dlen)
		sod = dlen;
	term(data + sod, dlen - sod);	/* prompt and preload */
	if (rd.timed && rd.timeout)
		rd.due = now() + rd.timeout;
	feedahead();
	if (rd.active && rd.timed && !rd.timeout)
		complete(C_TIMEOUT, 0, 0);
}

/* A count of new lines is a CR and then that many LFs, less one that the
 * last write's newline flag has already made. */
static void newlines(unsigned n)
{
	term1(CR);
	if (n && skiplf)
		n--, skiplf = 0;
	while (n--)
		term1(LF);
}

static void dowrite(const u8 *m, int n)
{
	unsigned fl, pp, qq;
	u8 pre, post;
	int lost = 0;
	if (n < 5)
		return;
	fl = get16(m, n, 1);
	pre = m[3];
	post = m[4];
	m += 5, n -= 5;
	pp = fl >> 6 & 3;
	qq = fl >> 8 & 3;
	if (fl & 0x08)
		discard = 0;
	if (discard)
		lost = 1;
	else {
		if (pp == 1)
			newlines(pre);
		if (pp == 2)
			term1(pre);
		if (skiplf && n && m[0] == LF)
			m++, n--;
		skiplf = 0;
		term(m, n);
		if (qq == 1)
			newlines(post);
		if (qq == 2)
			term1(post);
		if (fl & 0x04) {	/* a newline at the end */
			term1(LF);
			skiplf = 1;
		}
	}
	if ((fl & 3) == 3 && rd.active)
		redisplay();
	if (fl & 0x400) {		/* completion wanted */
		cbegin(M_WRITE_COMPLETE, lost);
		cput16(0);
		cput16(0);
		csend();
	}
}

static void readchars(const u8 *m, int n)
{
	int at = 2, k;
	cbegin(M_CHARACTERISTICS, 0);
	while (at + 2 <= n) {
		u16 sel = get16(m, n, at);
		struct chr *c;
		at += 2;
		cput16(sel);
		if (sel == 0x202) {		/* a character's attributes */
			u8 ch = at < n ? m[at++] : 0;
			cput(ch);
			cput(0xff);
			cput(attr[ch]);
			continue;
		}
		if ((c = chrof(sel)) && c->len) {
			for (k = 0; k < c->len; k++)
				cput(c->v[k]);
		} else if ((k = kind(sel))) {
			cput(0);
			if (k == K_INT || k == K_BITMAP2)
				cput(0);
		} else
			cmlen -= 2;		/* not a characteristic */
	}
	csend();
}

static void setchars(const u8 *m, int n)
{
	int at = 2, k, len;
	while (at + 2 <= n) {
		u16 sel = get16(m, n, at);
		struct chr *c;
		at += 2;
		if (!(k = kind(sel)))
			return;			/* its size is unknown */
		len = k == K_BOOL || k == K_BITMAP1 ? 1 : k == K_INT || k == K_BITMAP2 ? 2 :
		      k == K_COMPOUND ? 3 : at < n ? 1 + m[at] : 1;
		if (at + len > n)
			return;
		if (k == K_COMPOUND) {
			u8 ch = m[at], mask = m[at + 1], v = m[at + 2];
			attr[ch] = (attr[ch] & ~mask) | (v & mask);
		} else if ((c = chrof(sel)) && len <= (int)sizeof c->v) {
			c->len = len;
			memcpy(c->v, m + at, len);
		}
		at += len;
	}
}

static void ctermmsg(const u8 *m, int n)
{
	if (n < 1)
		return;
	switch (m[0]) {
	case M_INITIATE: {
		static int done;
		if (!done) {
			done = 1;
			cbegin(M_INITIATE, 0);
			cput(1), cput(0), cput(0);		/* version 1.0.0 */
			memcpy(cm + cmlen, "PDPOS   ", 8);
			cmlen += 8;
			cput(1), cput(2), cput16(512);		/* max message */
			cput(2), cput(2), cput16(1024);		/* input buffer */
			cput(3), cput(2), cput(0xfe), cput(0x7f);	/* messages 1-14 */
			csend();
		}
		break;
	}
	case M_START_READ:
		startread(m, n);
		break;
	case M_UNREAD:
		if (rd.active && (!(n > 1 && m[1] & 1) || (!rd.ilen && !talen)))
			complete(C_UNREAD, 0, 0);
		break;
	case M_CLEAR_INPUT:
		talen = 0;
		rd.ilen = 0;
		break;
	case M_WRITE:
		dowrite(m, n);
		break;
	case M_READ_CHAR:
		readchars(m, n);
		break;
	case M_CHARACTERISTICS:
		setchars(m, n);
		break;
	case M_CHECK_INPUT:
		cbegin(M_INPUT_COUNT, 0);
		cput16(talen + rd.ilen);
		csend();
		break;
	}
	/* Anything else, VMS's reserved 15-17 too, is ignored: a session
	 * that carries on is more use than one torn down. */
}

static void fromhost(const u8 *m, int n)
{
	static const u8 accept[] = { F_BIND_ACCEPT, 2, 4, 0, 7, 0, 'P', 'D', 'P', 'O', 'S', ' ', ' ', ' ', 0, 0, 0 };
	static const u8 nomode[] = { F_NO_MODE };
	int at;
	if (n < 1)
		return;
	switch (m[0]) {
	case F_BIND:		/* we are the server: version 2.4, as VMS */
		tohost(accept, sizeof accept);
		break;
	case F_UNBIND:
	case F_REBIND:
		unbound = 1;
		break;
	case F_ENTER_MODE:
	case F_EXIT_MODE:	/* command mode only, which needs no entering */
		tohost(nomode, 1);
		break;
	case F_COMMON_DATA:
	case F_MODE_DATA:
		for (at = 2; at + 2 <= n;) {
			int len = get16(m, n, at);
			at += 2;
			if (at + len > n)
				break;
			if (m[0] == F_COMMON_DATA)
				ctermmsg(m + at, len);
			at += len;
		}
		break;
	}
}

/* ---- keys ---- */

static void key(u8 c)
{
	u8 a;
	if (flag(&hand[1]))		/* ignore input */
		return;
	/* A ^C no program asked for is ^Y to VMS, which leaves that to the
	 * terminal end: it makes ^Y out of band and ^C not. */
	if (c == 3 && !(attr[3] & A_OOB) && attr[0x19] & A_OOB)
		c = 0x19;
	a = attr[c];
	if (a & A_OOB) {		/* out of band: straight to the host */
		if ((a & A_OOB) != 3) {
			talen = 0;
			if (rd.active)
				rd.ilen = 0;
		}
		if (a & A_DISCARD)
			discard = 1;
		cbegin(M_OOB, a & A_DISCARD ? 1 : 0);
		cput(c);
		csend();
		if (a & A_ECHO) {
			if (c == 0x19)
				terms("\033[7m Interrupt \033[0m\r\n");
			else if (c == 3)
				terms("\033[7m Cancel \033[0m\r\n");
		}
		if ((a & A_OOB) != 3 || !(a & A_INCLUDE))
			return;
	}
	if (c == 0x0f && !flag(&hand[3]) && a & A_SPECIAL) {	/* ^O */
		discard = !discard;
		cbegin(M_DISCARD_STATE, discard ? 0 : 1);
		csend();
		if (discard)
			terms("^O\r\n");
		return;
	}
	if (!rd.active) {
		if (talen < TAMAX) {
			ta[talen++] = c;
			if (talen == 1 && intval(&hand[8])) {
				cbegin(M_INPUT_STATE, 1);
				csend();
			}
		}
		return;
	}
	readchar(c);
}

static void usage(void)
{
	fprintf(stderr, "usage: sethost [-t type] [-d tracefile] node\n"
		"  Log in to a DECnet node over CTERM.  Ctrl-] q leaves.\n");
	exit(2);
}

int main(int argc, char **argv)
{
	static u8 buf[MSGMAX];
	const char *type = "VT100";
	char *e = 0;
	int i, n, escape = 0, quit = 0;
	struct pollfd p[2];

	for (i = 1; i < argc && argv[i][0] == '-'; i++)
		if (!strcmp(argv[i], "-t") && i + 1 < argc)
			type = argv[++i];
		else if (!strcmp(argv[i], "-d") && i + 1 < argc) {
			if (!(trace = fopen(argv[++i], "w"))) {
				perror(argv[i]);
				return 1;
			}
		}
		else
			usage();
	if (i != argc - 1)
		usage();
	node = argv[i];
	if ((fd = dnet_conn((char *)node, "42", SOCK_SEQPACKET, 0, 0, 0, 0)) < 0) {
		fprintf(stderr, "sethost: %s: %s\n", node,
			dnet_lastreason() ? dnet_reason(dnet_lastreason()) : strerror(errno));
		return 1;
	}
	{
		static char up[16];
		for (i = 0; node[i] && i < 15; i++)
			up[i] = toupper((unsigned char)node[i]);
		node = up;
	}
	initchars(type);
	fprintf(stderr, "Connected to %s.  Ctrl-] q leaves.\r\n", node);
	oldtty = gtty(0);
	if (oldtty >= 0)
		stty(0, T_RAW);

	while (!unbound && !quit) {
		int wait = -1;
		if (rd.active && rd.timed && rd.timeout) {
			long left = (long)(rd.due - now());
			wait = left <= 0 ? 0 : (int)(left > 30 ? 30000 : left * 1000);
		}
		flushterm();
		p[0].fd = 0;
		p[0].events = POLLIN;
		p[1].fd = fd;
		p[1].events = POLLIN;
		p[0].revents = p[1].revents = 0;
		if (poll(p, 2, wait) < 0 && errno != EINTR)
			break;
		if (rd.active && rd.timed && rd.timeout && now() >= rd.due)
			complete(C_TIMEOUT, 0, 0);
		if (p[0].revents & (POLLIN | POLLHUP)) {
			n = read(0, buf, sizeof buf < 512 ? sizeof buf : 512);
			if (n <= 0) {
				e = "end of input";
				break;
			}
			for (i = 0; i < n; i++) {
				u8 c = buf[i];
				if (escape) {
					escape = 0;
					if (c == 'q' || c == 'Q') {
						quit = 1;
						e = "session ended here";
						break;
					}
					if (c != ESCAPE_KEY)
						continue;
				} else if (c == ESCAPE_KEY) {
					escape = 1;
					continue;
				}
				key(c);
			}
		}
		if (p[1].revents & (POLLIN | POLLHUP | POLLERR)) {
			n = read(fd, buf, sizeof buf);
			if (n <= 0)		/* the host's way to end, too */
				break;
			dump("<", buf, n);
			fromhost(buf, n);
		}
	}
	flushterm();
	if (oldtty >= 0)
		stty(0, oldtty);
	close(fd);
	fprintf(stderr, "%sConnection to %s closed%s%s.\n", lastout == LF ? "" : "\r\n", node,
		e ? ": " : "", e ? e : "");
	return 0;
}
