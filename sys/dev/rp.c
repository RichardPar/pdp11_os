/* RP06 on an RH70, unit 0. */
#include "../kern/kernel.h"

struct rpregs {
	u16 cs1, wc, ba, da, cs2, ds, er1, as, la, db, mr, dt, sn, of, dc, cc;
	u16 er2, er3, ec1, ec2, bae, cs3;
};
#define RP ((volatile struct rpregs *)0176700)
#define NSECT 22
#define NTRK 19

static struct buf *head, *tail;
static int retries;

/* Drive command that completes at once.  Registers must not be written
 * while GO is still set. */
static void rpcmd(u16 c)
{
	u16 n;
	RP->cs1 = c;
	for (n = 0; n < 60000u && RP->cs1 & 1; n++)
		;
}

void rpinit(void)
{
	if (!probe(&RP->cs1))	/* booted from an RL pack, no RH70 */
		return;
	RP->cs2 = 040;		/* controller clear; unit 0 */
	rpcmd(021);		/* read-in preset: sets volume valid */
	RP->of = 010000;	/* 16-bit format */
}

static void rpgo(void)
{
	struct buf *b = head;
	u32 pa = CPA(b->click), n = b->blk + FSBASE;
	u16 cyl = (u16)(n / (NSECT * NTRK)), r = (u16)(n % (NSECT * NTRK));

	RP->dc = cyl;
	RP->da = r / NSECT << 8 | r % NSECT;
	RP->wc = -(BLK / 2);
	RP->ba = (u16)pa;
	RP->bae = (u16)(pa >> 16);
	/* cs1 bits 8-9 alias the low bits of bae */
	RP->cs1 = ((u16)(pa >> 16) & 3) << 8 | (b->flags & B_WRITE ? 0161 : 0171);
}

/* Queue a buffer; called at spl 7. */
void rpstart(struct buf *b)
{
	b->qnext = 0;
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
		rpcmd(011);		/* drive clear */
		rpcmd(021);
		RP->of = 010000;
		if (++retries < 8) {
			rpgo();
			return;
		}
		printf("rp0: er1 %o cs2 %o\n", er, cs2);
		b->flags |= B_ERR;
	}
	b->flags &= ~B_IO;
	head = b->qnext;
	wakeup(b);
	retries = 0;
	if (head)
		rpgo();
}

/* Wait until the queue drains (halt). */
void rpwait(void)
{
	while (head)
		sleep(&now, 0);
}
