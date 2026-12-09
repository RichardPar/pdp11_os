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
 * controller reads it through Unibus map register 5, the data through 6;
 * with no map (a Q-bus machine) it uses physical addresses.
 *
 * One command is outstanding at a time: ONLINE and the setup are polled, a
 * read or write is started and ends in an interrupt. */
#include "../kern/kernel.h"

struct raregs { u16 ip, sa; };
#define RA ((volatile struct raregs *)0172150)
#define KDSA ((volatile u16 *)0172360)
#define WDST 0100000u
#define VECTOR 0154

#define NSLOT 4			/* entries in each ring */
#define RSPR 8			/* response ring; 8 bytes of interrupt flags before */
#define CMDR (RSPR + 4 * NSLOT)
#define PKT 64			/* the packets: slot 0 is the command, 1-4 responses */
#define PKTSZ 64
#define COMMSZ (PKT + 5 * PKTSZ)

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

static u8 up, iop, retries, ridx, cslot, onl, wp;
static u16 click, refno;
static u32 cpa, ca;		/* the area: physical, and as the controller sees it */
static struct buf *head, *tail;
static u32 size[NRA];

/* The end packet of the command in flight. */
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

/* Send a command and read IP so that the controller looks for it. */
static void send(int unit, u16 op, u16 w6, u16 w8, u16 w9, u32 lbn)
{
	u16 p[20];
	memset(p, 0, sizeof p);
	p[0] = op == OP_ONL ? 16 : op == OP_SCC ? 36 : 32;	/* after the header, as DEC's boot ROMs send */
	p[2] = ++refno;
	p[4] = unit;
	p[6] = op;
	p[8] = w6;			/* byte count, or the SCC's version */
	p[10] = w8;			/* buffer address */
	p[11] = w9;
	p[16] = (u16)lbn;
	p[17] = (u16)(lbn >> 16);
	pio(PKT, p, sizeof p, 1);
	rdone = 0;
	setdesc(CMDR + 4 * cslot, 0, OWN);
	cslot = (cslot + 1) % NSLOT;
	(void)RA->ip;
}

/* Collect the responses the controller has finished, and give the packets
 * back to it. */
static void reap(void)
{
	u16 d, r[22];
	for (;;) {
		pio(RSPR + 4 * ridx + 2, &d, 2, 0);
		if (d & OWN)
			return;
		pio(PKT + (1 + ridx) * PKTSZ, r, sizeof r, 0);
		if (r[6] & OP_END && r[2] == refno) {
			rsts = r[7];
			rflags = r[9];
			rsz = (u32)r[21] << 16 | r[20];
			rdone = 1;
		}
		setdesc(RSPR + 4 * ridx, 1 + ridx, OWN | FLAG);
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
	send(u, OP_ONL, 0, 0, 0, 0);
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
	u16 i;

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
	RA->sa = 0100000 | 2 << 11 | 2 << 8 | 0200 | VECTOR >> 2;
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
		setdesc(RSPR + 4 * i, 1 + i, OWN | FLAG);
	RA->sa = 1;				/* go */
	for (i = 0; i < 60000u && RA->sa; i++)
		;
	up = 1;
	send(0, OP_SCC, 0, 0, 0, 0);		/* set controller characteristics */
	if (await() || (rsts & 31)) {
		up = 0;
		goto bad;
	}
	return;
bad:
	printf("ra: no response, sa %o\n", RA->sa);
	memfree(click, CLICKS(COMMSZ));
}

/* Start the transfer at the head of the queue; 0 if it is under way. */
static int rago(struct buf *b, int u, u32 n)
{
	u32 a = dmamap(6, CPA(b->click));
	send(u, b->flags & B_WRITE ? OP_WR : OP_RD, BLK, (u16)a, (u16)(a >> 16) & 077, n);
	iop = 1;
	return 0;
}

static void done(int err)
{
	struct buf *b = head;
	if (err)
		b->flags |= B_ERR;
	b->flags &= ~B_IO;
	head = b->qnext;
	retries = 0;
	biodone(b);
	if (!head)
		wakeup_io(&head);
}

static void run(void)
{
	struct buf *b;
	while ((b = head)) {
		int u = b->dev - RA0;
		u32 n = b->blk + FSBASE;
		if (up && (onl >> u & 1 || !online(u)) && n < size[u] && !rago(b, u, n))
			return;
		done(1);
	}
}

/* Queue a buffer; called at spl 7. */
void rastart(struct buf *b)
{
	b->qnext = 0;
	if (head) {
		tail->qnext = b;
		tail = b;
		return;
	}
	head = tail = b;
	retries = 0;
	run();
}

void raintr(void)
{
	u16 st;
	if (!up)
		return;
	reap();
	if (RA->sa & 0100000) {			/* the controller gave up */
		printf("ra: controller error, sa %o\n", RA->sa);
		up = 0;
		iop = 0;
		while (head)
			done(1);
		return;
	}
	if (!iop || !rdone)
		return;
	iop = 0;
	st = rsts & 31;
	if (!st) {
		done(0);
	} else if ((st == ST_DAT || st == ST_CNT || st == ST_DRV) && ++retries < 4) {
		/* try again */
		struct buf *b = head;
		rago(b, b->dev - RA0, b->blk + FSBASE);
		return;
	} else {
		printf("ra%d: status %o\n", head->dev - RA0, rsts);
		if (st == ST_OFL || st == ST_AVL)
			onl &= ~(1 << (head->dev - RA0));
		done(1);
	}
	run();
}

/* Check a drive before use: it brings the drive online again, which is how a
 * changed pack is noticed. */
int raopen(int u, int write)
{
	u16 s;
	int e;
	if (!up || u < 0 || u >= NRA)
		return -ENODEV;
	s = spl(0340);
	while (head || iop)
		sleep(&head, 0);
	e = online(u);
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
	u16 s = spl(0340);
	while (head || iop)
		sleep(&head, 0);
	spl(s);
}
