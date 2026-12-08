/* RP04, RP05 and RP06 drives on an RH70 or RH11, units 0-7.  Unit 0 holds the root
 * filesystem (disk device 0) when the system is booted from it; units 1-7 are
 * packs to mount, disk devices NRL + NRK + 1 and up.  With the root elsewhere,
 * unit 0 is a pack to mount too, disk device RP0.  The controller does one transfer at a time, so there is one
 * queue; each command selects its unit first.  The RH70 takes 22-bit addresses; an
 * RH11 has 18 and no bae register, and goes through Unibus map register 2. */
#include "../kern/kernel.h"

struct rpregs {
	u16 cs1, wc, ba, da, cs2, ds, er1, as, la, db, mr, dt, sn, of, dc, cc;
	u16 er2, er3, ec1, ec2, bae, cs3;
};
#define RP ((volatile struct rpregs *)0176700)
#define NSECT 22
#define NTRK 19

#define DS_MOL 010000		/* medium online */
#define DS_WRL 04000		/* write locked */
#define DS_DPR 0400		/* drive present */
#define CS2_NED 010000		/* no such drive */

static struct buf *head, *tail;
static int retries;
static u8 found, bae;		/* bae: an RH70 */
static u16 cyls[NRP];		/* 0: no drive known */

int rpunit(int dev) { return dev && dev != RP0 ? dev - NRL - NRK : 0; }

/* Drive command that completes at once.  Registers must not be written
 * while GO is still set. */
static void rpcmd(u16 c)
{
	u16 n;
	RP->cs1 = c;
	for (n = 0; n < 60000u && RP->cs1 & 1; n++)
		;
}

/* Select a unit and make its pack ready to use: read-in preset sets volume
 * valid.  Its status, or 0 if there is no such drive.  Controller idle. */
static u16 ready(int u)
{
	u16 ds, dt;
	RP->cs2 = 040;			/* controller clear */
	RP->cs2 = u;
	ds = RP->ds;
	dt = RP->dt & 0777;
	if (RP->cs2 & CS2_NED || !(ds & DS_DPR)) {
		RP->cs2 = 040;
		cyls[u] = 0;
		return 0;
	}
	cyls[u] = dt == 022 ? 815 : dt == 020 || dt == 021 ? 411 : 0;
	if (!cyls[u])
		return 0;		/* not a drive this driver knows */
	if (ds & DS_MOL) {
		rpcmd(021);
		RP->of = 010000;	/* 16-bit format */
	}
	return RP->ds;
}

void rpinit(void)
{
	int u;
	u16 ds;
	if (!probe(&RP->cs1))	/* booted from an RL pack, no controller */
		return;
	bae = probe(&RP->bae);
	if (!bae && QBUS && topclick > 010000) {
		printf("rp: 18-bit controller, not used\n");
		return;
	}
	found = 1;
	for (u = 0; u < NRP; u++)
		if ((ds = ready(u)) && (u || rootdev))
			printf("rp%d: RP0%c%s\n", u, cyls[u] == 815 ? '6' : '4',
			       ds & DS_MOL ? "" : ", no pack");
	RP->cs2 = 0;
}

static void rpgo(void)
{
	struct buf *b = head;
	u32 pa = CPA(b->click), n = b->blk + FSBASE;
	u16 left, sect, cyl = div32((u16)(n >> 16), (u16)n, NSECT * NTRK, &left);
	u16 trk = div32(0, left, NSECT, &sect);
	u32 a = bae ? pa : dmamap(2, pa);

	RP->cs2 = rpunit(b->dev);
	RP->dc = cyl;
	RP->da = trk << 8 | sect;
	RP->wc = -(BLK / 2);
	RP->ba = (u16)a;
	if (bae)
		RP->bae = (u16)(a >> 16);
	/* cs1 bits 8-9 are address bits 16-17 */
	RP->cs1 = ((u16)(a >> 16) & 3) << 8 | (b->flags & B_WRITE ? 0161 : 0171);
}

/* Queue a buffer; called at spl 7. */
void rpstart(struct buf *b)
{
	b->qnext = 0;
	if (b->dev && b->blk + FSBASE >= rpsize(rpunit(b->dev))) {
		b->flags = (b->flags & ~B_IO) | B_ERR;
		biodone(b);
		return;
	}
	if (head) {
		tail->qnext = b;
		tail = b;
		return;
	}
	head = tail = b;
	retries = 0;
	rpgo();
}

void rpintr(void)
{
	struct buf *b = head;

	if (!(RP->cs1 & 0200))
		return;
	if (RP->as)
		RP->as = 0377;
	if (!b)
		return;
	if (RP->cs1 & 040000) {
		u16 er = RP->er1, cs2 = RP->cs2;
		RP->cs2 = 040;
		RP->cs2 = rpunit(b->dev);
		rpcmd(011);		/* drive clear */
		rpcmd(021);
		RP->of = 010000;
		if (++retries < 8 && !(cs2 & CS2_NED)) {
			rpgo();
			return;
		}
		printf("rp%d: er1 %o cs2 %o\n", rpunit(b->dev), er, cs2);
		b->flags |= B_ERR;
	}
	b->flags &= ~B_IO;
	head = b->qnext;
	biodone(b);
	retries = 0;
	if (head)
		rpgo();
	else
		wakeup_io(&head);
}

/* Wait until the queue drains. */
void rpwait(void)
{
	u16 s = spl(0340);
	while (head)
		sleep(&head, 0);
	spl(s);
}

/* Check a pack drive before use; unit 0 is busy if it is the root.  Accepts whatever pack is in it. */
int rpopen(int u, int write)
{
	u16 s, ds;
	if (!found || u < 0 || u >= NRP)
		return -ENODEV;
	if (!u && !rootdev)
		return -EBUSY;
	s = spl(0340);
	while (head)
		sleep(&head, 0);
	ds = ready(u);
	spl(s);
	if (!ds)
		return -ENODEV;
	if (!(ds & DS_MOL))
		return -ENXIO;
	return write && ds & DS_WRL ? -EROFS : 0;
}

u32 rpsize(int u) { return (u32)cyls[u] * NSECT * NTRK; }
