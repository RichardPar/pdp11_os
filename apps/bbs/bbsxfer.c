/* bbsxfer: XMODEM, YMODEM and ZMODEM on the terminal it is started on.
 *
 *	bbsxfer s x|1|y|g|z file...	send
 *	bbsxfer r x|1|y|z base kb	receive, kb KB in all at most
 *
 * x: XMODEM, with CRC or checksum as the other end asks; 1: XMODEM with 1 KB
 * blocks; y: YMODEM batch; g: YMODEM too, streaming if the other end asks for
 * that (YMODEM-g), with no answer for each block: for connections that lose
 * nothing; z: ZMODEM, which streams and goes back to where something broke.
 * Received files are left as base.0, base.1 and so on, and the names
 * of those that came whole are written to base, a line each (an empty one for
 * XMODEM, which does not send names).  Status 0: all went well. */
#include <libc.h>
#include <poll.h>

#define SOH 1
#define STX 2
#define EOT 4
#define ACK 6
#define NAK 025
#define CAN 030
#define TIMEOUT (-1)
#define CANCEL (-2)

static int saved;
static u16 tab[256];
static u8 blk[3 + 1024 + 2];

static __attribute__((noreturn)) void finish(int st)
{
	stty(0, saved);
	exit(st);
}

static void hup(int s) { (void)s; finish(1); }

static void mktab(void)
{
	u16 c;
	int i, j;
	for (i = 0; i < 256; i++) {
		c = i << 8;
		for (j = 0; j < 8; j++)
			c = c & 0x8000u ? c << 1 ^ 0x1021 : c << 1;
		tab[i] = c;
	}
}
static u16 crc(const u8 *p, int n)
{
	u16 c = 0;
	while (n--)
		c = c << 8 ^ tab[c >> 8 ^ *p++];
	return c;
}
static u8 sum(const u8 *p, int n)
{
	u8 c = 0;
	while (n--)
		c += *p++;
	return c;
}

static u8 ib[512];
static int in, ii;

static int avail(long ms)
{
	struct pollfd p;
	if (ii < in)
		return 1;
	p.fd = 0, p.events = POLLIN, p.revents = 0;
	return kpoll(&p, 1, ms) > 0;
}
static int get(long ms)
{
	if (ii >= in) {
		if (!avail(ms))
			return TIMEOUT;
		ii = 0;
		if ((in = read(0, ib, sizeof ib)) <= 0) {
			in = 0;
			finish(1);	/* hung up */
		}
	}
	return ib[ii++];
}
static void put(int c)
{
	u8 b = c;
	write(1, &b, 1);
}
static void quiet(long ms)
{
	while (get(ms) >= 0)
		;
}
static __attribute__((noreturn)) void cancel(void)
{
	static const u8 c[] = { CAN, CAN, CAN, CAN, CAN, 8, 8, 8, 8, 8 };
	write(1, c, sizeof c);
	quiet(1000L);
	finish(1);
}

/* An answer, knowing that two CANs mean stop. */
static int answer(long ms)
{
	int c = get(ms);
	if (c == CAN && get(1000L) == CAN)
		return CANCEL;
	return c;
}

/* ---- sending ---- */

static int usecrc, stream;

static __attribute__((noreturn)) void stop(void)
{
	quiet(500L);
	finish(1);
}

static void sendraw(int no, int size)
{
	u16 c;
	blk[0] = size == 1024 ? STX : SOH;
	blk[1] = no;
	blk[2] = ~no;
	if (usecrc) {
		c = crc(blk + 3, size);
		blk[3 + size] = c >> 8;
		blk[4 + size] = c;
	} else
		blk[3 + size] = sum(blk + 3, size);
	if (write(1, blk, size + 4 + usecrc) < 0)
		finish(1);
}

/* A block, until it is acknowledged. */
static void block(int no, int size)
{
	int tries, c;
	for (tries = 0; tries < 10; tries++) {
		sendraw(no, size);
		if (stream) {
			if (avail(0L) && answer(0L) == CANCEL)
				stop();
			return;
		}
		do
			c = answer(15000L);
		while (c >= 0 && c != ACK && c != NAK);
		if (c == ACK)
			return;
		if (c == CANCEL)
			stop();
	}
	cancel();
}

/* Wait for the receiver to say how it wants it. */
static void begin(void)
{
	int c, t;
	for (t = 0; t < 60;) {
		c = answer(1000L);
		if (c == TIMEOUT)
			t++;
		else if (c == 'C' || c == 'G' || c == NAK) {
			usecrc = c != NAK;
			stream = c == 'G';
			return;
		} else if (c == CANCEL)
			stop();
	}
	cancel();
}

static void sendfile(const char *path, int proto)
{
	struct stat st;
	int fd, n, size, no = 1, tries, c;
	u32 left;
	const char *p;

	if ((fd = open(path, O_RDONLY)) < 0 || fstat(fd, &st) < 0)
		cancel();
	begin();
	if (proto == 'y') {
		p = strrchr(path, '/');
		memset(blk + 3, 0, 128);
		snprintf((char *)blk + 3, 100, "%s", p ? p + 1 : path);
		sprintf((char *)blk + 3 + strlen((char *)blk + 3) + 1, "%lu", st.st_size);
		block(0, 128);
		begin();
	}
	for (left = st.st_size; left; left -= n) {
		size = proto == 'x' || left <= 128 ? 128 : 1024;
		n = left < (u32)size ? (int)left : size;
		if (read(fd, blk + 3, n) != n)
			cancel();
		memset(blk + 3 + n, 032, size - n);
		block(no++ & 255, size);
	}
	close(fd);
	for (tries = 0; tries < 10; tries++) {
		put(EOT);
		do
			c = answer(10000L);
		while (c >= 0 && c != ACK && c != NAK);
		if (c == ACK)
			return;
		if (c == CANCEL)
			stop();
	}
	cancel();
}

/* ---- receiving ---- */

static int wantcrc;

/* One block into blk: its size, 0 for EOT, or TIMEOUT (nothing, or broken)
 * or CANCEL. */
static int recv(long ms)
{
	int c, n, k;
	do {
		if ((c = answer(ms)) == CANCEL)
			return CANCEL;
		if (c == EOT)
			return 0;
		if (c == TIMEOUT)
			return TIMEOUT;
	} while (c != SOH && c != STX);
	/* Over TCP/IP nothing is lost but it may come late, after a resend:
	 * wait long for the rest of a block, and before a NAK let the line go
	 * quiet, or what is left of this block is taken for the next. */
	k = c == STX ? 1024 : 128;
	for (n = 1; n < 3 + k + 1 + wantcrc; n++) {
		if ((c = get(10000L)) < 0)
			break;
		blk[n] = c;
	}
	if (c < 0 || (u8)~blk[1] != blk[2] ||
	    (wantcrc ? crc(blk + 3, k) != (u16)(blk[3 + k] << 8 | blk[4 + k]) : sum(blk + 3, k) != blk[3 + k])) {
		quiet(1000L);
		return TIMEOUT;
	}
	return k;
}

/* Ask for the first block.  XMODEM senders too old for a CRC get NAK. */
static int first(int proto)
{
	int t, n;
	wantcrc = 1;
	for (t = 0; t < 25; t++) {
		if (proto == 'x' && t == 5)
			wantcrc = 0;
		put(wantcrc ? 'C' : NAK);
		if ((n = recv(3000L)) != TIMEOUT)
			return n;
	}
	return CANCEL;
}

/* 1: a file came; 0: the batch is over. */
static int recvfile(const char *path, int proto, char *name, u32 *room)
{
	int fd, n, k, no = 1, bad = 0, eot = 0;
	u32 size = ~0UL, got = 0;
	char *p;

	name[0] = 0;
	if ((n = first(proto)) == CANCEL)
		cancel();
	if (proto == 'y') {
		while (n <= 0 || blk[1] != 0) {
			if (n == CANCEL || ++bad > 10)
				cancel();
			put(n > 0 ? ACK : NAK);
			n = recv(5000L);
		}
		if (!blk[3]) {
			put(ACK);
			return 0;
		}
		blk[3 + n - 1] = 0;
		p = strrchr((char *)blk + 3, '/');
		strncpy(name, p ? p + 1 : (char *)blk + 3, 30);
		name[30] = 0;
		for (p = name; *p; p++)
			if (*p < ' ' || *p > '~')
				*p = '_';
		p = (char *)blk + 3 + strlen((char *)blk + 3) + 1;
		if (p < (char *)blk + 3 + n && *p >= '0' && *p <= '9')
			size = atol(p);
		if (size != ~0UL && size > *room)
			cancel();
		put(ACK);
		bad = 0;
		n = first(proto);
	}
	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
		cancel();
	for (;; n = recv(10000L)) {
		if (n == CANCEL)
			stop();
		if (n == 0) {
			if (proto == 'y' && !eot++) {	/* make sure: as YMODEM says to */
				put(NAK);
				continue;
			}
			put(ACK);
			break;
		}
		if (n == TIMEOUT) {
			if (++bad > 10)
				cancel();
			put(NAK);
			continue;
		}
		if (blk[1] == ((no - 1) & 255)) {	/* our ACK was lost */
			if (no > 1 || proto == 'y')
				put(ACK);
			continue;
		}
		if (blk[1] != (no & 255))
			cancel();
		k = size - got < (u32)n ? (int)(size - got) : n;
		if ((u32)k > *room || (k && write(fd, blk + 3, k) != k))
			cancel();
		got += k;
		*room -= k;
		no++;
		bad = 0;
		put(ACK);
	}
	close(fd);
	if (size != ~0UL && got != size)
		cancel();
	return 1;
}

/* ---- ZMODEM ----
 * Frames have a header (a type and four bytes, a position or flags) and some
 * have data in subpackets after it.  ZDLE (CAN) escapes the bytes a line or
 * telnet may take for itself, and five CANs stop it all.  Only CRC-16 is used:
 * without CANFC32 in our ZRINIT a sender does not use CRC-32, and a receiver
 * takes what it is given. */

#define ZPAD '*'
#define ZDLE CAN
#define ZBIN 'A'
#define ZHEX 'B'
enum { ZRQINIT, ZRINIT, ZSINIT, ZACK, ZFILE, ZSKIP, ZNAK, ZABORT, ZFIN, ZRPOS,
	ZDATA, ZEOF, ZFERR, ZCRC, ZCHALLENGE, ZCOMPL, ZCAN, ZFREECNT, ZCOMMAND };
#define ZCRCE 'h'		/* subpacket ends, and the frame */
#define ZCRCG 'i'		/* more follow, no answer */
#define ZCRCQ 'j'		/* more follow, ZACK wanted */
#define ZCRCW 'k'		/* the frame ends, ZACK wanted */
#define ZRUB0 'l'
#define ZRUB1 'm'
#define GOTEND 0x100		/* zget: a subpacket's end */
#define BAD (-3)		/* a header or subpacket that does not check */
#define CANFDX 1
#define CANOVIO 2
#define ZCBIN 1

static u8 zh[4];		/* a header's bytes: a position low byte first, or ZF3..ZF0 */
static u8 zb[8192];		/* a subpacket */
static u8 ob[1200];
static int on;

static void zflush(void)
{
	if (on && write(1, ob, on) != on)
		finish(1);
	on = 0;
}
static void zraw(int c)
{
	if (on == sizeof ob)
		zflush();
	ob[on++] = c;
}
/* ZDLE, the flow control characters and CR, with or without the top bit,
 * go escaped: telnet and terminals may take them for themselves. */
static void zesc(int c)
{
	switch (c & 0177) {
	case ZDLE: case 020: case 021: case 023: case '\r':
		zraw(ZDLE);
		c ^= 0100;
	}
	zraw(c);
}
static u16 zcrc(u16 c, int b)
{
	return c << 8 ^ tab[c >> 8 ^ (b & 0377)];
}
static void zpos(u32 p)
{
	zh[0] = p, zh[1] = p >> 8, zh[2] = p >> 16, zh[3] = p >> 24;
}
static u32 rpos(void)
{
	return zh[0] | (u32)zh[1] << 8 | (u32)zh[2] << 16 | (u32)zh[3] << 24;
}
static u16 hcrc(int type)
{
	u16 c = zcrc(0, type);
	int i;
	for (i = 0; i < 4; i++)
		c = zcrc(c, zh[i]);
	return c;
}
static void hex2(int b)
{
	zraw("0123456789abcdef"[b >> 4 & 15]);
	zraw("0123456789abcdef"[b & 15]);
}
/* A header in hex, as receivers send them, and anyone may. */
static void zhex(int type)
{
	u16 c = hcrc(type);
	int i;
	zraw(ZPAD), zraw(ZPAD), zraw(ZDLE), zraw(ZHEX);
	hex2(type);
	for (i = 0; i < 4; i++)
		hex2(zh[i]);
	hex2(c >> 8), hex2(c);
	zraw('\r'), zraw('\n' | 0200);
	if (type != ZFIN && type != ZACK)
		zraw(021);		/* XON, in case the line stopped */
	zflush();
}
/* A binary header, before data. */
static void zbin(int type)
{
	u16 c = hcrc(type);
	int i;
	zraw(ZPAD), zraw(ZDLE), zraw(ZBIN);
	zesc(type);
	for (i = 0; i < 4; i++)
		zesc(zh[i]);
	zesc(c >> 8), zesc(c & 0377);
}
static void zsub(const u8 *p, int n, int end)
{
	u16 c = 0;
	while (n--) {
		c = zcrc(c, *p);
		zesc(*p++);
	}
	c = zcrc(c, end);
	zraw(ZDLE), zraw(end);
	zesc(c >> 8), zesc(c & 0377);
	if (end == ZCRCW)
		zraw(021);
	zflush();
}

static int noise(int c)
{
	return (c & 0177) == 021 || (c & 0177) == 023;
}
/* A byte of a binary header or subpacket: GOTEND|c at a subpacket's end,
 * TIMEOUT, CANCEL or BAD. */
static int zget(long ms)
{
	int c, cans;
	for (;;) {
		if ((c = get(ms)) < 0)
			return c;
		if (noise(c))
			continue;
		if (c != ZDLE)
			return c;
		for (cans = 1;;) {
			if ((c = get(ms)) < 0)
				return c;
			if (c == ZDLE) {
				if (++cans == 5)
					return CANCEL;
			} else if (!noise(c))
				break;
		}
		if (cans > 1)
			return BAD;
		if (c >= ZCRCE && c <= ZCRCW)
			return GOTEND | c;
		if (c == ZRUB0)
			return 0177;
		if (c == ZRUB1)
			return 0377;
		if ((c & 0140) == 0100)
			return c ^ 0100;
		return BAD;
	}
}
static int hexget(long ms)
{
	int c, i, v = 0;
	for (i = 0; i < 2; i++) {
		if ((c = get(ms)) < 0)
			return c;
		if (c >= '0' && c <= '9')
			v = v << 4 | (c - '0');
		else if (c >= 'a' && c <= 'f')
			v = v << 4 | (c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			v = v << 4 | (c - 'A' + 10);
		else
			return BAD;
	}
	return v;
}
/* The next header: its type, with its bytes in zh; TIMEOUT if nothing comes
 * for ms, CANCEL, or BAD after much that is no header. */
static int zhdr(long ms)
{
	u8 h[7];
	int c, i, fmt, cans = 0, junk = 0;
	for (;;) {
		if ((c = get(ms)) < 0)
			return c;
		if (c == CAN) {
			if (++cans == 5)
				return CANCEL;
			continue;
		}
		cans = 0;
		if (c != ZPAD) {
			if (++junk > (int)sizeof zb + 1024)
				return BAD;
			continue;
		}
		while ((c = get(ms)) == ZPAD)
			;
		if (c < 0)
			return c;
		if (c != ZDLE)
			continue;
		if ((fmt = get(ms)) < 0)
			return fmt;
		if (fmt != ZHEX && fmt != ZBIN)
			continue;		/* ZBIN32 and others: not used here */
		for (i = 0; i < 7; i++) {
			c = fmt == ZHEX ? hexget(ms) : zget(ms);
			if (c == CANCEL)
				return CANCEL;
			if (c < 0 || c & GOTEND)
				break;
			h[i] = c;
		}
		if (i < 7)
			continue;
		memcpy(zh, h + 1, 4);
		if (hcrc(h[0]) == (u16)(h[5] << 8 | h[6]))
			return h[0];
	}
}

static int ended(int type)
{
	return type == CANCEL || type == ZABORT || type == ZFERR || type == ZCAN;
}

/* -- sending -- */

static u16 rxbuf;		/* how much the receiver takes before it answers; 0: all */

/* "rz" starts the receiving program of terminals that do not watch for ZRQINIT. */
static void zstart(void)
{
	int t, type;
	zraw('r'), zraw('z'), zraw('\r');
	for (t = 0; t < 12; t++) {
		memset(zh, 0, 4);
		zhex(ZRQINIT);
		do
			type = zhdr(5000L);
		while (type == ZRQINIT || type == ZACK);
		if (type == ZRINIT) {
			rxbuf = zh[0] | zh[1] << 8;
			quiet(300L);	/* more of them, sent while it waited */
			return;
		}
		if (type == ZCHALLENGE)
			zhex(ZACK);	/* the same four bytes back */
		else if (ended(type))
			stop();
	}
	cancel();
}

/* From pos to the end, until the receiver has it all: ZRPOS takes it back. */
static void zfrom(int fd, u32 pos)
{
	u32 acked;
	int n, t, type, end;
again:
	if (lseek(fd, pos, 0) < 0)
		cancel();
	zpos(pos);
	zbin(ZDATA);
	acked = pos;
	for (;;) {
		if ((n = read(fd, zb, 1024)) < 0)
			cancel();
		end = n < 1024 ? ZCRCE : rxbuf && pos + n + 1024 - acked > rxbuf ? ZCRCW : ZCRCG;
		zsub(zb, n, end);
		pos += n;
		if (end == ZCRCE)
			break;
		if (end == ZCRCW) {
			do
				type = zhdr(10000L);
			while (type == ZACK && rpos() != pos);
			if (type == ZACK) {
				acked = pos;
				continue;
			}
			if (ended(type))
				stop();
			if (type == ZRPOS)
				pos = rpos();
			goto again;	/* nothing, or something else: from where it was */
		}
		if (avail(0L)) {	/* the receiver says something while it takes the stream */
			type = zhdr(1000L);
			if (ended(type))
				stop();
			if (type == ZRPOS) {
				pos = rpos();
				goto again;
			}
		}
	}
	for (t = 0; t < 10; t++) {
		zpos(pos);
		zbin(ZEOF);
		zflush();
		do
			type = zhdr(10000L);
		while (type == ZACK);
		if (type == ZRINIT)
			return;
		if (ended(type))
			stop();
		if (type == ZRPOS) {
			pos = rpos();
			goto again;
		}
	}
	cancel();
}

static void zsend(const char *path)
{
	struct stat st;
	const char *p;
	char *s = (char *)zb;
	int fd, n, t, type;

	if ((fd = open(path, O_RDONLY)) < 0 || fstat(fd, &st) < 0)
		cancel();
	p = strrchr(path, '/');
	n = sprintf(s, "%s", p ? p + 1 : path) + 1;
	n += sprintf(s + n, "%lu %lo", (unsigned long)st.st_size, (unsigned long)st.st_mtime) + 1;
	for (t = 0;; t++) {
		if (t == 10)
			cancel();
		memset(zh, 0, 4);
		zh[3] = ZCBIN;
		zbin(ZFILE);
		zsub(zb, n, ZCRCW);
		type = zhdr(10000L);
		if (type == ZRPOS)
			break;
		if (type == ZSKIP) {	/* it does not want it */
			close(fd);
			return;
		}
		if (ended(type))
			stop();
	}
	zfrom(fd, rpos());
	close(fd);
}

static void zend(void)
{
	int t, type;
	for (t = 0; t < 5; t++) {
		memset(zh, 0, 4);
		zhex(ZFIN);
		do
			type = zhdr(5000L);
		while (type >= 0 && type != ZFIN);
		if (type == ZFIN)
			break;
	}
	zraw('O'), zraw('O');	/* over and out */
	zflush();
}

/* -- receiving -- */

/* We take data more slowly than a sender can put it into TCP/IP, so it is to
 * stop and wait for a ZACK after RXBUF bytes: otherwise much of a file can sit
 * on the way, and the sender give up waiting for our answer to its ZEOF. */
#define RXBUF 16384u

static void zinit(void)
{
	memset(zh, 0, 4);
	zh[0] = RXBUF & 0377, zh[1] = RXBUF >> 8;
	zh[3] = CANFDX | CANOVIO;
	zhex(ZRINIT);
}

/* A data subpacket into zb: its end (ZCRCE...) and its length in *n, or
 * TIMEOUT, CANCEL or BAD. */
static int zdata(int *n)
{
	u16 c = 0;
	int k, i = 0, end;
	for (;;) {
		if ((k = zget(10000L)) < 0)
			return k;
		if (k & GOTEND)
			break;
		if (i == (int)sizeof zb)
			return BAD;
		zb[i++] = k;
		c = zcrc(c, k);
	}
	end = k & 0377;
	c = zcrc(c, end);
	for (k = 0; k < 2; k++) {
		int b = zget(10000L);
		if (b < 0)
			return b;
		if (b & GOTEND)
			return BAD;
		c = zcrc(c, b);
	}
	*n = i;
	return c ? BAD : end;	/* the CRC run through itself comes to 0 */
}

/* A batch, into base.0, base.1...; the names to list as they come whole. */
static void zrecv(const char *base, int list, u32 room)
{
	char path[100], name[32], *p;
	int fd = -1, k = 0, n, bad = 0, end, type, resync = 0;
	u32 got = 0, size;

	/* After a ZRPOS, what the sender had sent before it heard it may still
	 * be coming, much of it over TCP/IP: it is let go by, not counted as
	 * errors, until data from where we asked.  Another ZRPOS would make the
	 * sender go back again, behind all of that.  Only silence asks again. */
	zinit();
	for (;;) {
		type = zhdr(10000L);
		switch (type) {
		case CANCEL:
			stop();
		case TIMEOUT:
		case BAD:
		default:
			if (type >= 0)
				continue;	/* not for a receiver */
			if (type == BAD && resync)
				continue;	/* more of what was on its way */
			if (++bad > 20)
				cancel();
			if (fd < 0)
				zinit();
			else {
				zpos(got);
				zhex(ZRPOS);
				resync = 1;
			}
			continue;
		case ZRQINIT:
			zinit();
			continue;
		case ZSINIT:
			if (zdata(&n) >= 0) {
				zpos(0);
				zhex(ZACK);
			}
			continue;
		case ZFREECNT:
			zpos(room);
			zhex(ZACK);
			continue;
		case ZCOMMAND:
			cancel();	/* not here */
		case ZFILE:
			if (zdata(&n) < 0) {
				memset(zh, 0, 4);
				zhex(ZNAK);
				continue;
			}
			bad = 0;
			if (fd >= 0) {		/* said again: we did not answer in time */
				zpos(got);
				zhex(ZRPOS);
				continue;
			}
			zb[n < (int)sizeof zb ? n : (int)sizeof zb - 1] = 0;
			p = strrchr((char *)zb, '/');
			strncpy(name, p ? p + 1 : (char *)zb, 30);
			name[30] = 0;
			for (p = name; *p; p++)
				if (*p < ' ' || *p > '~')
					*p = '_';
			p = (char *)zb + strlen((char *)zb) + 1;
			size = p < (char *)zb + n && *p >= '0' && *p <= '9' ? strtoul(p, 0, 10) : 0;
			if (size > room || k == 100) {
				memset(zh, 0, 4);
				zhex(ZSKIP);
				continue;
			}
			snprintf(path, sizeof path, "%s.%d", base, k);
			if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
				cancel();
			got = 0;
			zpos(0);
			zhex(ZRPOS);
			continue;
		case ZDATA:
			if (fd < 0)
				continue;
			if (rpos() != got) {
				if (resync)
					continue;	/* sent before it heard us */
				if (++bad > 20)
					cancel();
				zpos(got);
				zhex(ZRPOS);
				resync = 1;
				continue;
			}
			resync = 0;
			for (;;) {
				if ((end = zdata(&n)) < 0) {
					if (end == CANCEL)
						stop();
					if (++bad > 20)
						cancel();
					zpos(got);
					zhex(ZRPOS);
					resync = 1;
					break;
				}
				if ((u32)n > room || write(fd, zb, n) != n)
					cancel();
				got += n;
				room -= n;
				bad = 0;
				if (end == ZCRCW || end == ZCRCQ) {
					zpos(got);
					zhex(ZACK);
				}
				if (end == ZCRCW || end == ZCRCE)
					break;
			}
			continue;
		case ZEOF:
			if (fd < 0 || rpos() != got) {
				if (fd < 0)
					zinit();	/* it did not hear that we have it */
				continue;	/* else an old one: ours asked for another place */
			}
			close(fd);
			fd = -1;
			fdprintf(list, "%s\n", name);
			k++;
			zinit();
			continue;
		case ZFIN:
			memset(zh, 0, 4);
			zhex(ZFIN);
			for (n = 0; n < 2 && get(2000L) == 'O'; n++)
				;
			if (fd >= 0)
				cancel();
			return;
		}
	}
}

int main(int argc, char **argv)
{
	char path[100], name[32];
	int i, fd, proto;
	u32 room;

	if (argc < 4 || (saved = gtty(0)) < 0)
		return 2;
	signal(SIGINT, SIG_IGN);
	signal(SIGHUP, hup);
	signal(SIGTERM, hup);
	stty(0, T_RAW);
	mktab();
	proto = argv[2][0] == 'g' ? 'y' : argv[2][0];
	if (proto == 'z' && argv[1][0] == 's') {
		zstart();
		for (i = 3; i < argc; i++)
			zsend(argv[i]);
		zend();
	} else if (argv[1][0] == 's') {
		for (i = 3; i < argc; i++)
			sendfile(argv[i], proto);
		if (proto == 'y') {		/* an empty name ends the batch */
			begin();
			memset(blk + 3, 0, 128);
			sendraw(0, 128);
			answer(3000L);		/* not every receiver acknowledges it */
		}
	} else {
		room = argc > 4 ? strtoul(argv[4], 0, 10) << 10 : ~0UL;
		if ((fd = open(argv[3], O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
			cancel();
		if (proto == 'z')
			zrecv(argv[3], fd, room);
		else for (i = 0; i < 100; i++) {
			snprintf(path, sizeof path, "%s.%d", argv[3], i);
			if (!recvfile(path, proto, name, &room))
				break;
			fdprintf(fd, "%s\n", name);
			if (proto != 'y')
				break;
		}
		close(fd);
	}
	quiet(500L);
	finish(0);
	return 0;
}
