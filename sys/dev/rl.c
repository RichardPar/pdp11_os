/* RL11 with up to four RL01/RL02 drives, at 0174400, vector 160.
 * Disk device numbers 1-4 are drives 0-3.  A sector is 256 bytes, so a block
 * is two; 20 blocks to a track.  Seeks are relative to the current track.
 * The RL11 has an 18-bit address: transfers go through Unibus map register 0.
 * With no map, an RLV12 takes the 22-bit address itself.
 * The last track of a pack holds its bad-sector list and is not used. */
#include "../kern/kernel.h"

struct rlregs { u16 cs, ba, da, mp; };
#define RL ((volatile struct rlregs *)0174400)
#define RLBAE (*(volatile u16 *)0174410)	/* RLV12: address bits 16-21 */
#define BPT 20			/* blocks per track */

#define C_STATUS 04
#define C_SEEK 06
#define C_HEADER 010
#define C_WRITE 012
#define C_READ 014

#define S_VCHECK 01000		/* pack changed since last reset */
#define S_LOCKED 020000		/* write protected */
#define S_RL02 0200

static u8 found, retries, bae;
static u8 known[NRL];		/* pos is valid */
static u16 pos[NRL];		/* cylinder and head, as in da */
static u32 size[NRL];		/* usable blocks */
static struct buf *head, *tail;

/* Polled command.  The controller must be idle.  0 if it worked. */
static int rlcmd(int u, u16 c)
{
	u16 n;
	RL->cs = u << 8 | c;
	for (n = 0; n < 60000u; n++)
		if (RL->cs & 0200)
			return RL->cs & 0100000 ? -EIO : 0;
	return -EIO;
}

static u16 status(int u, int reset)
{
	RL->da = reset ? 013 : 03;
	rlcmd(u, C_STATUS);
	return RL->mp;
}

static void setsize(int u, u16 st)
{
	size[u] = (st & S_RL02 ? 20480 : 10240) - BPT;
}

/* Start the transfer at the head of the queue. */
static int rlgo(void)
{
	struct buf *b = head;
	int u = b->dev - 1, d;
	u32 pa = CPA(b->click), n = b->blk + FSBASE;
	u16 da;
	u32 a;

	if (n >= size[u])
		return -EIO;
	da = (u16)n / BPT << 6;
	if (!known[u]) {
		if (rlcmd(u, C_HEADER))
			return -EIO;
		pos[u] = RL->mp & 0177700;
		known[u] = 1;
	}
	if (pos[u] != da) {
		d = (int)(da >> 7) - (int)(pos[u] >> 7);
		RL->da = (d < 0 ? -d : d) << 7 | (da & 0100) >> 2 | (d > 0 ? 5 : 1);
		known[u] = 0;
		if (rlcmd(u, C_SEEK))
			return -EIO;
		pos[u] = da;
		known[u] = 1;
	}
	/* the controller holds the transfer until the seek is over */
	a = dmamap(0, pa);
	RL->ba = (u16)a;
	if (bae)
		RLBAE = (u16)(a >> 16);
	RL->da = da | (u16)n % BPT << 1;
	RL->mp = -(BLK / 2);
	/* cs bits 4-5 are address bits 16-17 */
	RL->cs = u << 8 | ((u16)(a >> 16) & 3) << 4 | 0100 | (b->flags & B_WRITE ? C_WRITE : C_READ);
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

/* Handle a failed attempt: clear the drive unless its pack was changed, in
 * which case the request was meant for another pack. */
static void failed(void)
{
	int u = head->dev - 1;
	u16 cs = RL->cs, st = status(u, 0);

	known[u] = 0;
	if (st & S_VCHECK || ++retries >= 8) {
		printf("rl%d: cs %o status %o\n", u, cs, st);
		done(1);
	} else
		status(u, 1);
}

static void run(void)
{
	while (head && rlgo())
		failed();
}

/* Queue a buffer; called at spl 7. */
void rlstart(struct buf *b)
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

void rlintr(void)
{
	if (!head || !(RL->cs & 0200))
		return;
	if (RL->cs & 0100000)
		failed();
	else
		done(0);
	run();
}

void rlwait(void)
{
	u16 s = spl(0340);
	while (head)
		sleep(&head, 0);
	spl(s);
}

/* Check a drive before use.  Accepts whatever pack is in it. */
int rlopen(int u, int write)
{
	u16 s, st;

	if (!found || u >= NRL)
		return -ENODEV;
	s = spl(0340);
	while (head)
		sleep(&head, 0);
	status(u, 1);
	st = status(u, 0);
	known[u] = 0;
	setsize(u, st);
	spl(s);
	if ((st & 7) != 5)	/* heads not locked on */
		return -ENXIO;
	return write && st & S_LOCKED ? -EROFS : 0;
}

u32 rlsize(int u) { return size[u]; }

void rlinit(void)
{
	int u;
	u16 st;

	if (!probe(&RL->cs))
		return;
	if (QBUS && !(bae = probe(&RLBAE)) && topclick > 010000) {
		printf("rl: 18-bit controller, not used\n");
		return;
	}
	found = 1;
	for (u = 0; u < NRL; u++) {
		st = status(u, 1);
		if (!(RL->cs & 0100000) && (st & 7) == 5)
			printf("rl%d: RL0%d\n", u, st & S_RL02 ? 2 : 1);
	}
}
