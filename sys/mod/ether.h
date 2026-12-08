/* What the Ethernet drivers share: up to NOPEN opens, each with its own queue
 * of received frames (QSZ bytes, outside kernel data).  Whichever opener reads
 * first takes the frames off the card's ring and gives every opener a copy.  A
 * full queue loses frames for its own opener only.  The card runs while
 * anything has it open.
 *
 * A driver gives cardopen() and cardclose() for the first open and the last
 * close, and drain(), which hands each frame the card has to deliver(). */
#include "../kern/kernel.h"

#define MAXFRAME 1514

static int cardopen(void);
static void cardclose(void);
static void drain(void);

static u8 mac[6], dmac[6];	/* the address, and the card's own */
static u32 nrx, ntx, nerr;

#define NOPEN 4
#define QSZ 32768u		/* a power of two: offsets wrap with % */
static struct q {
	u8 used, seen;		/* seen: ptyout when last looked */
	u16 click, head, tail, len;	/* bytes queued; records are len, frame */
} q[NOPEN];
static u8 users;

static int open(void)
{
	struct q *o;
	int err;

	for (o = q; o < q + NOPEN && o->used; o++)
		;
	if (o == q + NOPEN)
		return -EBUSY;
	if (!(o->click = memalloc(CLICKS(QSZ))))
		return -ENOMEM;
	if (!users && (err = cardopen())) {
		memfree(o->click, CLICKS(QSZ));
		return err;
	}
	users++;
	o->used = 1;
	o->head = o->tail = o->len = 0;
	o->seen = ptyout;
	return o - q;
}

static void close(int slot)
{
	struct q *o = &q[slot];
	o->used = 0;
	memfree(o->click, CLICKS(QSZ));
	if (!--users)
		cardclose();
}

/* Copy n bytes into, or out of, a queue's ring at offset at. */
static void qput(struct q *o, u16 at, u32 from, u16 n)
{
	u16 k = QSZ - at < n ? QSZ - at : n;
	pcopy(CPA(o->click) + at, from, k);
	if (k < n)
		pcopy(CPA(o->click), from + k, n - k);
}
static void qget(struct q *o, u16 at, u32 to, u16 n)
{
	u16 k = QSZ - at < n ? QSZ - at : n;
	pcopy(to, CPA(o->click) + at, k);
	if (k < n)
		pcopy(to + k, CPA(o->click), n - k);
}

/* A received frame, into every queue.  Called at spl 7, from drain(). */
static void deliver(u32 from, u16 len)
{
	u16 need = 2 + ((len + 1) & ~1);
	struct q *o;

	nrx++;
	for (o = q; o < q + NOPEN; o++) {
		if (!o->used)
			continue;
		if (QSZ - o->len < need) {
			nerr++;		/* its reader is behind */
			continue;
		}
		qput(o, o->tail, kpa(&len), 2);
		qput(o, (o->tail + 2) % QSZ, from, len);
		o->tail = (o->tail + need) % QSZ;
		o->len += need;
	}
	wakeup(&ptyout);	/* other readers have frames now */
}

static int ready(int slot)
{
	u16 s = spl(0340);
	int r;
	drain();
	r = q[slot].len != 0;
	spl(s);
	return r;
}

/* One frame, without its CRC; 0 if a pseudo-terminal has had output since
 * this opener last looked. */
static int read(int slot, u32 to, u16 n)
{
	struct q *o = &q[slot];
	u16 len, s = spl(0340);

	for (;;) {
		drain();
		if (o->len)
			break;
		if (o->seen != ptyout) {
			o->seen = ptyout;
			spl(s);
			return 0;
		}
		if (sleep(&ptyout, 1) < 0) {
			spl(s);
			return -EINTR;
		}
	}
	qget(o, o->head, kpa(&len), 2);
	qget(o, (o->head + 2) % QSZ, to, len < n ? len : n);
	n = 2 + ((len + 1) & ~1);
	o->head = (o->head + n) % QSZ;
	o->len -= n;
	spl(s);
	return len;
}

static void info(struct modinfo *m)
{
	memcpy(m->mac, mac, 6);
	m->rx = nrx;
	m->tx = ntx;
	m->err = nerr;
	m->open = users;
}
