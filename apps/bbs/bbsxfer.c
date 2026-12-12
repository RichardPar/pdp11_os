/* bbsxfer: XMODEM and YMODEM on the terminal it is started on.
 *
 *	bbsxfer s x|1|y|g file...	send
 *	bbsxfer r x|1|y base kb		receive, kb KB in all at most
 *
 * x: XMODEM, with CRC or checksum as the other end asks; 1: XMODEM with 1 KB
 * blocks; y: YMODEM batch; g: YMODEM too, streaming if the other end asks for
 * that (YMODEM-g), with no answer for each block: for connections that lose
 * nothing.  Received files are left as base.0, base.1 and so on, and the names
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

static void finish(int st)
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
static void cancel(void)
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

static void stop(void)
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
	k = c == STX ? 1024 : 128;
	for (n = 1; n < 3 + k + 1 + wantcrc; n++) {
		if ((c = get(3000L)) < 0)
			return TIMEOUT;
		blk[n] = c;
	}
	if ((u8)~blk[1] != blk[2] ||
	    (wantcrc ? crc(blk + 3, k) != (u16)(blk[3 + k] << 8 | blk[4 + k]) : sum(blk + 3, k) != blk[3 + k])) {
		quiet(300L);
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
	if (argv[1][0] == 's') {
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
		for (i = 0; i < 100; i++) {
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
