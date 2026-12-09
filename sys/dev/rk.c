/* RK11 with up to eight RK05 drives, at 0177400, vector 220.  Disk device
 * numbers 5-12 are drives 0-7.  4872 blocks of 512 bytes: 203 cylinders, two
 * surfaces, 12 sectors.  The controller seeks by itself.  It has an 18-bit
 * address: transfers go through Unibus map register 1, register 0 being the
 * RL11's, so both can be busy at once.  With no map it is used only if all of
 * memory is within its reach.
 *
 * Also the removable packs as a whole: RL, RK and RP alike. */
#include "../kern/kernel.h"

struct rkregs { u16 ds, er, cs, wc, ba, da; };
#define RK ((volatile struct rkregs *)0177400)
#define RKBLK 4872u

#define F_RESET 0
#define F_WRITE 2		/* function << 1 */
#define F_READ 4
#define GO 1
#define IDE 0100
#define RDY 0200
#define ERR 0100000

#define DS_DRY 0200		/* drive ready: a pack is loaded */
#define DS_WPS 040		/* write protected */
#define ER_NXD 0200		/* no such drive */

static u8 found, retries;
static struct buf *head, *tail;

static int rkpoll(void)
{
	u16 n;
	for (n = 0; n < 60000u; n++)
		if (RK->cs & RDY)
			return RK->cs & ERR ? -EIO : 0;
	return -EIO;
}

static void reset(void)
{
	RK->cs = F_RESET | GO;
	rkpoll();
}

static int rkgo(void)
{
	struct buf *b = head;
	u32 pa = CPA(b->click), n = b->blk + FSBASE;
	u16 c, r;
	u32 a;

	if (n >= RKBLK)
		return -EIO;
	c = (u16)n / 24;
	r = (u16)n % 24;
	a = dmamap(1, pa);
	RK->ba = (u16)a;
	RK->wc = -(BLK / 2);
	RK->da = (b->dev - 1 - NRL) << 13 | c << 5 | (r >= 12) << 4 | r % 12;
	RK->cs = ((u16)(a >> 16) & 3) << 4 | IDE | (b->flags & B_WRITE ? F_WRITE : F_READ) | GO;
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

static void failed(void)
{
	u16 cs = RK->cs, er = RK->er;
	if (er & ER_NXD || ++retries >= 8) {
		printf("rk%d: cs %o er %o\n", head->dev - 1 - NRL, cs, er);
		done(1);
	}
	reset();
}

static void run(void)
{
	while (head && rkgo())
		failed();
}

static void rkstart(struct buf *b)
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

void rkintr(void)
{
	if (!head || !(RK->cs & RDY))
		return;
	if (RK->cs & ERR)
		failed();
	else
		done(0);
	run();
}

void rkwait(void)
{
	u16 s = spl(0340);
	while (head)
		sleep(&head, 0);
	spl(s);
}

/* A drive's status, the controller being idle. */
static u16 drive(int u)
{
	RK->da = u << 13;
	return RK->ds;
}

static int rkopen(int u, int write)
{
	u16 s, ds;
	if (!found || u >= NRK)
		return -ENODEV;
	s = spl(0340);
	while (head)
		sleep(&head, 0);
	ds = drive(u);
	spl(s);
	if (!(ds & DS_DRY))
		return -ENXIO;
	return write && ds & DS_WPS ? -EROFS : 0;
}

void rkinit(void)
{
	int u;
	if (!probe(&RK->cs))
		return;
	if (QBUS && topclick > 010000) {
		printf("rk: needs a Unibus map, not used\n");
		return;
	}
	found = 1;
	reset();
	for (u = 0; u < NRK; u++)
		if (drive(u) & DS_DRY)
			printf("rk%d: RK05\n", u);
}

/* ---- packs: disk devices 1 and up ---- */

int packopen(int dev, int write)
{
	return ISTU(dev) ? tuopen(dev) : ISRA(dev) ? raopen(dev - RA0, write) : dev <= NRL ? rlopen(dev - 1, write) :
	       dev <= NRL + NRK ? rkopen(dev - 1 - NRL, write) : rpopen(rpunit(dev), write);
}

u32 packsize(int dev)
{
	return ISTU(dev) ? tusize() : ISRA(dev) ? rasize(dev - RA0) : dev <= NRL ? rlsize(dev - 1) : dev <= NRL + NRK ? RKBLK : rpsize(rpunit(dev));
}

/* Any disk device, the root's included. */
void packstart(struct buf *b)
{
	if (ISTU(b->dev))
		tustart(b);
	else if (ISRA(b->dev))
		rastart(b);
	else if (!b->dev || b->dev > NRL + NRK)
		rpstart(b);
	else if (b->dev <= NRL)
		rlstart(b);
	else
		rkstart(b);
}
