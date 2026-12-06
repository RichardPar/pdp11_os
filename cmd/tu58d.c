/* tu58d [-n] [-b baud] [-l line] [-t] [-f image0 [image1]]
 *
 * Serves the TU58 cartridges /dev/tu0 and /dev/tu1.  It reads the kernel's
 * transfer requests from /dev/tuctl and carries them out on the drive: by RSP,
 * the TU58's serial protocol, over a line (default /dev/ttyS3), or, with -f,
 * in image files.  The line's speed is set by the drive's switches and the
 * serial hardware, not here: -b (default 38400) tells tu58d how long to wait
 * for the drive.  tu58d goes into the background unless -n.  -t traces the
 * packets.  Take the line out of /etc/ttys first.  Root only. */
#include <libc.h>
#include <poll.h>
#include <fcntl.h>

/* RSP flags and operations */
#define F_DATA 1
#define F_CTRL 2
#define F_INIT 4
#define F_CONT 020
#define OP_READ 2
#define OP_WRITE 3
#define OP_END 0100

static int line = -1, trace;
static long baud = 38400;
static int img[2] = {-1, -1};

/* ---- the serial line ---- */

/* Wait up to ms for a byte: its value, or -1.  Bytes are read as they come, a
 * burst at a time: the line's queue is small, and a read for each byte would
 * not keep up with a drive that sends a packet at once. */
static int rx(long ms)
{
	static u8 buf[256];
	static int n, i;
	struct pollfd p;
	if (i == n) {
		p.fd = line;
		p.events = POLLIN;
		if (poll(&p, 1, (int)ms) <= 0 || (n = read(line, buf, sizeof buf)) <= 0) {
			n = i = 0;
			return -1;
		}
		i = 0;
	}
	return buf[i++];
}

static long wait_ms(int nbytes) { return 500 + (long)nbytes * 10000L / baud; }

static u16 sum(const u8 *p, int n)
{
	u32 s = 0;
	int i;
	for (i = 0; i < n; i += 2) {
		s += p[i] | (i + 1 < n ? (u32)p[i + 1] << 8 : 0);	/* an int is 16 bits */
		s = (s & 0xffff) + (s >> 16);
	}
	return s;
}

static void tx(u8 *p, int n)
{
	u16 k = sum(p, n);
	p[n] = k;
	p[n + 1] = k >> 8;
	if (trace)
		fdprintf(2, "tu58d: send flag %d, %d bytes\n", p[0], n + 2);
	write(line, p, n + 2);
}

static void command(int op, int unit, int count, int blk)
{
	u8 p[14];
	memset(p, 0, sizeof p);
	p[0] = F_CTRL;
	p[1] = 10;
	p[2] = op;
	p[4] = unit;
	p[8] = count;
	p[9] = count >> 8;
	p[10] = blk;
	p[11] = blk >> 8;
	tx(p, 12);
}

/* The rest of a packet whose flag has been read, into p: its length, or -1. */
static int packet(int flag, u8 *p)
{
	int i, n, c;
	p[0] = flag;
	if ((c = rx(wait_ms(4))) < 0)
		return -1;
	p[1] = n = c;
	if (n > 128 + 16)
		return -1;
	for (i = 0; i < n + 2; i++) {
		if ((c = rx(wait_ms(4))) < 0)
			return -1;
		p[2 + i] = c;
	}
	if (sum(p, n + 2) != (u16)(p[n + 2] | p[n + 3] << 8))
		return -1;
	return n + 4;
}

/* The drive's reply to INIT: CONTINUE.  Anything else in the way is dropped. */
static int init(void)
{
	static u8 init2[2] = {F_INIT, F_INIT};
	int c, i, n;
	for (i = 0; i < 3; i++) {
		for (n = 0; n < 1000 && rx(20) >= 0; n++)	/* let what the drive was sending finish */
			;
		if (trace)
			fdprintf(2, "tu58d: init %d: drained %d, sending INIT INIT\n", i, n);
		write(line, init2, 2);
		for (n = 0; n < 40 && (c = rx(1000)) >= 0; n++) {	/* a drive may chatter meanwhile */
			if (trace)
				fdprintf(2, "tu58d: init: got %d\n", c);
			if (c == F_CONT)
				return 0;
		}
	}
	return -1;
}

/* The END packet's success code: 0, or a UNIX error. */
static int ending(u8 *p)
{
	int code = (signed char)p[3];
	if (trace)
		fdprintf(2, "tu58d: end, code %d\n", code);
	return code >= 0 ? 0 : code == -11 ? EROFS : code == -8 || code == -9 ? ENXIO : EIO;	/* write protected; no unit, no cartridge */
}

static int rsp(int op, int unit, int blk, u8 *buf)
{
	static u8 p[160];
	int c, n, got = 0, i;
	command(op, unit, 512, blk);
	if (op == OP_WRITE) {
		for (i = 0; i < 512; i += 128) {
			do
				c = rx(15000L);
			while (c == F_INIT);
			if (c != F_CONT) {
				if (c == F_CTRL && packet(c, p) > 0)
					return ending(p);
				return EIO;
			}
			p[0] = F_DATA;
			p[1] = 128;
			memcpy(p + 2, buf + i, 128);
			tx(p, 130);
		}
	}
	for (;;) {
		if ((c = rx(op == OP_READ || got < 512 ? 15000L : wait_ms(16))) < 0)
			return EIO;
		if (c == F_CONT || c == F_INIT)
			continue;
		if ((n = packet(c, p)) < 0)
			return EIO;
		if (c == F_CTRL)
			return p[2] == OP_END ? ending(p) : EIO;
		if (c == F_DATA && got + p[1] <= 512 && op == OP_READ) {
			memcpy(buf + got, p + 2, p[1]);
			got += p[1];
		}
	}
}

static int serial(int op, int unit, int blk, u8 *buf)
{
	int err, i;
	for (i = 0; i < 3; i++) {
		if (!(err = rsp(op, unit, blk, buf)) || err == EROFS || err == ENXIO)
			return err;
		if (init() < 0)
			return EIO;
	}
	return err;
}

/* ---- image files ---- */

static int files(int op, int unit, int blk, u8 *buf)
{
	if (trace)
		fdprintf(2, "tu58d: op %d unit %d block %d\n", op, unit, blk);
	if (img[unit] < 0)
		return ENXIO;
	lseek(img[unit], blk * 512L, 0);
	if (op == OP_WRITE)
		return write(img[unit], buf, 512) == 512 ? 0 : EIO;
	return read(img[unit], buf, 512) == 512 ? 0 : (memset(buf, 0, 512), 0);
}

int main(int argc, char **argv)
{
	static union { struct tumsg m; u8 b[sizeof(struct tumsg) + 512]; } r;
	char *name = "/dev/ttyS3";
	int i, ch, fg = 0, fileio = 0, n, err;

	for (i = 1; i < argc && argv[i][0] == '-'; i++)
		switch (argv[i][1]) {
		case 'n': fg = 1; break;
		case 't': trace = 1; break;
		case 'b': baud = atol(argv[++i]); break;
		case 'l': name = argv[++i]; break;
		case 'f': fileio = 1; break;
		default: goto usage;
		}
	if (baud < 110 || baud > 115200L || (fileio ? argc - i < 1 || argc - i > 2 : i != argc)) {
usage:		fdprintf(2, "usage: tu58d [-n] [-t] [-b baud] [-l line] | -f image0 [image1]\n");
		return 1;
	}
	if (fileio) {
		int u;
		for (u = 0; u < argc - i; u++)
			if ((img[u] = open(argv[i + u], O_RDWR | O_CREAT, 0600)) < 0) {
				perror(argv[i + u]);
				return 1;
			}
	} else {
		if ((line = open(name, O_RDWR)) < 0) {
			perror(name);
			return 1;
		}
		stty(line, T_RAW);
	}
	if ((ch = open("/dev/tuctl", O_RDWR)) < 0) {
		perror("/dev/tuctl");
		return 1;
	}
	if (!fileio && init() < 0)
		fdprintf(2, "tu58d: the drive does not answer on %s\n", name);
	if (!fg && fork())
		return 0;
	while ((n = read(ch, r.b, sizeof r.b)) >= (int)sizeof r.m) {
		if (r.m.unit > 1)
			err = ENODEV;
		else
			err = (fileio ? files : serial)(r.m.op == TU_READ ? OP_READ : OP_WRITE, r.m.unit, (int)r.m.blk, r.b + sizeof r.m);
		r.m.err = err;
		write(ch, r.b, sizeof r.m + (r.m.op == TU_READ && !err ? 512 : 0));
	}
	return 0;
}
