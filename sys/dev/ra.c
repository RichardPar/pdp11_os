/* MSCP disks: a UDA50, UD33, KDA50, RQDX3 or anything else that speaks MSCP,
 * at 0172150, vector 0154.  One controller, drives 0-7: disk devices RA0 to
 * RA0 + 7.  Geometry is the controller's business; a drive is a run of
 * 512-byte logical blocks, as large as the drive says in its ONLINE reply.
 *
 * The host and the controller talk through a communications area in memory:
 * a ring of response descriptors, a ring of command descriptors, and the
 * packets they point at.  It sits in memory taken from memalloc, and is
 * reached through kernel D page 4 (the copy window), which this driver saves
 * and restores so that it may be used from the interrupt handler.  The
 * controller reads it through Unibus map register 5.  Data goes through map
 * registers 6-9, one for each command in flight, and 10-13 for a transfer
 * direct to or from a program's buffer; with no map (a Q-bus machine) the
 * controller uses physical addresses.
 *
 * Requests wait in a queue.  Up to NINFL commands are in flight at once,
 * within the credits the controller grants, and each is told apart by its
 * reference number.  The interrupt handler collects every finished response
 * and at once starts the next requests, so no process has to run in between.
 * ONLINE and the setup are polled, with nothing else in flight.
 *
 * A read or write of a whole number of blocks on /dev/ra* is a single command
 * for the whole run (raraw), not one per block.
 *
 * Priority: the controller may interrupt the moment it has seen a command, so
 * the level is raised to BR5 or above before the command goes on the ring and
 * IP is read, and is dropped only once the process is asleep (sleep() raises the
 * level itself and gives the caller's back on waking) or the response has been
 * seen.  Higher devices, the clock among them, are still served meanwhile. */
#include "../kern/kernel.h"

struct raregs { u16 ip, sa; };
#define RA ((volatile struct raregs *)0172150)
#define KDSA ((volatile u16 *)0172360)
#define WDST 0100000u
#define VECTOR 0154
#define SPL5 0240		/* the controller's interrupt level (BR5) and below are held off */

#define NSLOT 16		/* entries in each ring */
#define NINFL 4			/* commands in flight */
#define RSPR 8			/* response ring; 8 bytes of interrupt flags before */
#define CMDR (RSPR + 4 * NSLOT)
#define PKT 192			/* the packets: a command for each ring entry, then a response */
#define PKTSZ 64
#define CMDK(i) (PKT + (i) * PKTSZ)
#define RSPK(i) (PKT + (NSLOT + (i)) * PKTSZ)
#define COMMSZ (PKT + 2 * NSLOT * PKTSZ)
#define MAPD 6			/* map registers of the buffers in flight: 6-9 */
#define MAPR 10			/* of a direct transfer: 10-13, so up to 32 KB */

#define OWN 0x8000		/* in the high word of a descriptor: the controller's */
#define FLAG 0x4000		/* interrupt on the ring's change of state */

#define OP_ONL 9
#define OP_SCC 4
#define OP_RD 33
#define OP_WR 34
#define OP_END 0x80
#define ST_OFL 3
#define ST_AVL 4
#define ST_DAT 8
#define ST_CNT 10
#define ST_DRV 11
#define UF_WP 0x3000		/* unit flags: write protected, hardware or software */

static u8 up, ridx, cslot, onl, wp, nfl, cred, fin;
static u16 click, refno;
static u32 cpa, ca;		/* the area: physical, and as the controller sees it */
static struct buf *head, *tail;	/* requests not yet sent */
static u32 size[NRA];

/* The commands in flight: the request, its reference number, its end status
 * once it has come back, and how often it has been tried again. */
static struct buf *fb[NINFL];
static u16 fref[NINFL], fst[NINFL];
static u8 frt[NINFL];

/* The one direct transfer at a time: its request (static, because the
 * interrupt handler sees another process's kernel stack, not the caller's),
 * where the data is, and how much. */
static struct buf rb;
static u8 rawbusy;
static u32 rawpa;
static u16 rawn;

/* The end packet of a polled command. */
static u16 rdone, rsts, rflags;
static u32 rsz;

/* Words of the communications area, at byte offset off. */
static void pio(u16 off, void *k, u16 n, int w)
{
	u32 a = cpa + off;
	u16 s = KDSA[4];
	KDSA[4] = (u16)(a >> 6);
	if (w)
		memcpy((void *)(WDST + ((u16)a & 077)), k, n);
	else
		memcpy(k, (void *)(WDST + ((u16)a & 077)), n);
	KDSA[4] = s;
}

/* A descriptor: the address of a packet (its reference number) and flags. */
static void setdesc(u16 off, int slot, u16 flags)
{
	u32 a = ca + PKT + slot * PKTSZ + 4;
	u16 d[2];
	d[0] = (u16)a;
	d[1] = ((u16)(a >> 16) & 077) | flags;
	pio(off, &d[0], 2, 1);
	pio(off + 2, &d[1], 2, 1);	/* the ownership last */
}

static u16 nextref(void)
{
	if (!++refno)
		++refno;		/* 0 is the attention messages' */
	return refno;
}

/* Put a command in the next ring entry and give it to the controller.  The
 * caller must be at SPL5 or above, and read IP afterwards (the doorbell: the
 * controller notices a new command by a timer only otherwise). */
static void put(int unit, u16 op, u16 ref, u16 count, u16 w8, u16 w9, u32 lbn)
{
	u16 p[20];
	memset(p, 0, sizeof p);
	p[0] = op == OP_ONL ? 16 : op == OP_SCC ? 36 : 32;	/* after the header, as DEC's boot ROMs send */
	p[2] = ref;
	p[4] = unit;
	p[6] = op;
	p[8] = count;			/* byte count, or the SCC's version */
	p[10] = w8;			/* buffer address */
	p[11] = w9;
	p[16] = (u16)lbn;
	p[17] = (u16)(lbn >> 16);
	pio(CMDK(cslot), p, sizeof p, 1);
	setdesc(CMDR + 4 * cslot, cslot, OWN);
	cslot = (cslot + 1) % NSLOT;
	if (cred)
		cred--;
}

/* A polled command: it must be the only one, and the caller stays at SPL5 or
 * above until await() has the response. */
static void psend(int unit, u16 op)
{
	rdone = 0;
	put(unit, op, nextref(), 0, 0, 0, 0);
	(void)RA->ip;
}

/* Collect the responses the controller has finished, and give the packets
 * back to it.  An end packet is matched to its command by reference number,
 * and brings credits. */
static void reap(void)
{
	u16 d, r[22], c;
	int i;
	for (;;) {
		pio(RSPR + 4 * ridx + 2, &d, 2, 0);
		if (d & OWN)
			return;
		pio(RSPK(ridx), r, sizeof r, 0);
		if (r[6] & OP_END) {
			c = cred + (r[1] & 15);
			cred = c > 200 ? 200 : c;
			for (i = 0; i < NINFL; i++)
				if (fb[i] && fref[i] == r[2]) {
					fst[i] = r[7];
					fin |= 1 << i;
					break;
				}
			if (i == NINFL && r[2] == refno) {
				rsts = r[7];
				rflags = r[9];
				rsz = (u32)r[21] << 16 | r[20];
				rdone = 1;
			}
		}
		setdesc(RSPR + 4 * ridx, NSLOT + ridx, OWN | FLAG);
		ridx = (ridx + 1) % NSLOT;
	}
}

/* Wait for the end packet of a polled command. */
static int await(void)
{
	u16 i, n;
	for (i = 0; i < 100; i++)
		for (n = 0; n < 60000u; n++) {
			reap();
			if (rdone)
				return 0;
			if (RA->sa & 0100000)
				return -EIO;
		}
	return -EIO;
}

/* Bring a drive online and learn its size.  Polled, with the controller idle. */
static int online(int u)
{
	int e;
	psend(u, OP_ONL);
	if ((e = await()))
		return e;
	if (rsts & 31)
		return -ENXIO;
	size[u] = rsz;
	onl |= 1 << u;
	if (rflags & UF_WP)
		wp |= 1 << u;
	else
		wp &= ~(1 << u);
	return 0;
}

static int step(u16 bit)
{
	u16 i, n;
	for (i = 0; i < 200; i++)
		for (n = 0; n < 60000u; n++)
			if (RA->sa & bit)
				return 0;
	return -EIO;
}

void rainit(void)
{
	u32 base;
	u16 i, s;

	if (!probe(&RA->sa))
		return;
	if (!(click = memalloc(CLICKS(COMMSZ))))
		return;
	cpa = CPA(click);
	pzero(cpa, COMMSZ);
	ca = dmamap(5, cpa);
	base = ca + RSPR;
	RA->ip = 0;				/* initialise */
	if (step(04000))			/* step 1: ring sizes, vector, interrupts on */
		goto bad;
	RA->sa = 0100000 | 4 << 11 | 4 << 8 | 0200 | VECTOR >> 2;	/* 2^4 entries each */
	if (step(010000))			/* step 2: where the area is */
		goto bad;
	RA->sa = (u16)base & ~1;
	if (step(020000))
		goto bad;
	RA->sa = (u16)(base >> 16) & 077;
	if (step(040000))			/* step 4 */
		goto bad;
	/* the controller clears the area as it reaches step 4 */
	for (i = 0; i < NSLOT; i++)
		setdesc(RSPR + 4 * i, NSLOT + i, OWN | FLAG);
	s = spl(SPL5);				/* from here the controller may interrupt */
	RA->sa = 1;				/* go */
	for (i = 0; i < 60000u && RA->sa; i++)
		;
	up = 1;
	cred = 1;				/* the host starts with one credit */
	psend(0, OP_SCC);			/* set controller characteristics */
	if (await() || (rsts & 31)) {
		up = 0;
		spl(s);
		goto bad;
	}
	if (!cred)
		cred = 1;
	spl(s);
	return;
bad:
	printf("ra: no response, sa %o\n", RA->sa);
	memfree(click, CLICKS(COMMSZ));
}

/* The Unibus address of n bytes at pa: a run of map registers from reg, so
 * that the bytes are contiguous to the controller.  On Q-bus, pa itself. */
static u32 mapn(int reg, u32 pa, u16 n)
{
	u16 i;
	if (QBUS)
		return pa;
	for (i = 0; i < n; i += 8192)
		dmamap(reg + (i >> 13), pa + i);
	return (u32)reg << 13;
}

/* The request is over: wake whoever waits for it, or for the controller to be idle. */
static void done(struct buf *b, int err)
{
	if (err)
		b->flags |= B_ERR;
	b->flags &= ~B_IO;
	if (b == &rb)
		wakeup_io(b);
	else
		biodone(b);
	if (!head && !nfl)
		wakeup_io(&nfl);
}

/* Send b in the free in-flight entry i. */
static void issue(int i, struct buf *b)
{
	u32 a;
	u16 n = BLK;
	if (b == &rb) {
		n = rawn;
		a = mapn(MAPR, rawpa, n);
	} else
		a = dmamap(MAPD + i, CPA(b->click));
	fb[i] = b;
	fref[i] = nextref();
	nfl++;
	put(b->dev - RA0, b->flags & B_WRITE ? OP_WR : OP_RD, fref[i], n, (u16)a, (u16)(a >> 16) & 077, b->blk + FSBASE);
}

/* Start as many waiting requests as there are free entries and credits. */
static void fill(void)
{
	struct buf *b;
	int i, u, sent = 0;
	while ((b = head)) {
		u = b->dev - RA0;
		if (up) {
			if (nfl >= NINFL || (!cred && nfl))
				break;
			if (!(onl >> u & 1)) {		/* a drive that went away: ask again */
				if (nfl)
					break;		/* when the controller is idle */
				if (online(u))
					goto fail;
			}
			if (b != &rb && b->blk + FSBASE >= size[u])
				goto fail;
			head = b->qnext;
			for (i = 0; fb[i]; i++)
				;
			frt[i] = 0;
			issue(i, b);
			sent = 1;
			continue;
		}
fail:
		head = b->qnext;
		done(b, 1);
	}
	if (sent)
		(void)RA->ip;			/* the doorbell */
}

/* Queue a buffer; called at spl 7 (SPL5 or above is what it needs). */
void rastart(struct buf *b)
{
	b->qnext = 0;
	if (head)
		tail->qnext = b;
	else
		head = b;
	tail = b;
	fill();
}

/* The end packet of the command in entry i has come. */
static void complete(int i)
{
	struct buf *b = fb[i];
	u16 st = fst[i] & 31;
	if (st && (st == ST_DAT || st == ST_CNT || st == ST_DRV) && frt[i] + 1 < 4) {
		u8 t = frt[i] + 1;		/* try again, in the same entry */
		fb[i] = 0;
		nfl--;
		issue(i, b);
		frt[i] = t;
		(void)RA->ip;
		return;
	}
	if (st) {
		printf("ra%d: status %o\n", b->dev - RA0, fst[i]);
		if (st == ST_OFL || st == ST_AVL)
			onl &= ~(1 << (b->dev - RA0));
	}
	fb[i] = 0;
	nfl--;
	done(b, st != 0);
}

void raintr(void)
{
	int i;
	if (!up)
		return;
	reap();
	if (RA->sa & 0100000) {			/* the controller gave up */
		printf("ra: controller error, sa %o\n", RA->sa);
		up = 0;
		for (i = 0; i < NINFL; i++)
			if (fb[i]) {
				struct buf *b = fb[i];
				fb[i] = 0;
				nfl--;
				done(b, 1);
			}
		fin = 0;
		fill();				/* fails what is waiting */
		return;
	}
	for (i = 0; fin; i++)
		if (fin >> i & 1) {
			fin &= ~(1 << i);
			complete(i);
		}
	fill();					/* the next ones go now, not when a process runs */
}

/* Check a drive before use: it brings the drive online again, which is how a
 * changed pack is noticed. */
int raopen(int u, int write)
{
	u16 s;
	int e;
	if (!up || u < 0 || u >= NRA)
		return -ENODEV;
	s = spl(SPL5);
	while (head || nfl)
		sleep(&nfl, 0);
	e = online(u);			/* the response is seen before the level drops */
	spl(s);
	if (!e && write && (wp >> u & 1))
		e = -EROFS;
	return e;
}

u32 rasize(int u)
{
	return size[u];
}

/* Wait until the queue drains. */
void rawait(void)
{
	u16 s = spl(SPL5);
	while (head || nfl)
		sleep(&nfl, 0);
	spl(s);
}

/**
 * @brief Move n bytes between a disk and memory with one command.
 * @param dev    the disk device, RA0 and up
 * @param blk    the first block, counting from FSBASE as buffers do
 * @param pa     physical address of the data, even
 * @param n      a whole number of blocks, at most 30720 bytes
 * @return n, or -EIO.
 */
int raraw(int dev, u32 blk, u32 pa, u16 n, int write)
{
	int e;
	u16 s = spl(0340);
	while (rawbusy)
		sleep(&rawbusy, 0);
	rawbusy = 1;
	rawpa = pa;
	rawn = n;
	rb.dev = dev;
	rb.blk = blk;
	rb.flags = B_BUSY | B_IO | (write ? B_WRITE : 0);
	rastart(&rb);
	while (rb.flags & B_IO)
		sleep(&rb, 0);
	e = rb.flags & B_ERR;
	rawbusy = 0;
	wakeup_io(&rawbusy);
	spl(s);
	return e ? -EIO : (int)n;
}
