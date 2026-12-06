/* TU58 cartridges, two drives, disk devices NRL+NRK+NRP+1 and +2 (tu0, tu1).
 * The kernel does not drive the serial line.  A user process, tu58d, owns it
 * (and the RSP protocol, and the baud rate) and holds /dev/tuctl, the
 * channel through which it is handed the blocks to transfer: one request
 * outstanding, because the drive can do only one.
 *
 *	read:	a struct tumsg, then a block of data if it is a write
 *	write:	the struct tumsg back with err set, then the block if it was
 *		a read
 *
 * A cartridge has 512 blocks, all reachable through /dev/tu0 as they are on
 * the tape, so that cartridges written by other systems can be read; a file
 * system starts at block 0 (FSB in kernel.h).  When the daemon closes the
 * channel every queued transfer fails. */
#include "../kern/kernel.h"

#define TUBLKS 512u

static struct buf *head, *tail;
static struct file *srv;
static u8 taken;		/* head has been read by the daemon */
static struct tumsg m;

int tuattach(struct file *f)
{
	if (srv)
		return -EBUSY;
	srv = f;
	taken = 0;
	f->mode |= F_TU;
	return 0;
}

int tuopen(int dev)
{
	return !srv ? -ENXIO : dev - TU0 >= NTU ? -ENODEV : 0;
}

u32 tusize(void) { return TUBLKS; }

static void done(int err)
{
	struct buf *b = head;
	if (err)
		b->flags |= B_ERR;
	b->flags &= ~B_IO;
	head = b->qnext;
	taken = 0;
	biodone(b);
	if (!head)
		wakeup_io(&head);
}

void tustart(struct buf *b)
{
	b->qnext = 0;
	if (!srv || b->blk >= TUBLKS) {
		head = b;	/* done() takes the head */
		done(1);
		return;
	}
	if (head) {
		tail->qnext = b;
		tail = b;
		return;
	}
	head = tail = b;
	wakeup(&srv);
}

void tuwait(void)
{
	u16 s = spl(0340);
	while (head)
		sleep(&head, 0);
	spl(s);
}

/* ---- the daemon's side ---- */

int turead(struct file *f, u32 pa, u16 n)
{
	u16 k;
	(void)f;
	while (!head || taken) {
		if (!srv)
			return 0;
		if (sleep(&srv, 1) < 0)
			return -EINTR;
	}
	k = head->flags & B_WRITE ? BLK : 0;
	if (n < sizeof m + k)
		return -EINVAL;
	m.op = head->flags & B_WRITE ? TU_WRITE : TU_READ;
	m.unit = head->dev - TU0;
	m.blk = head->blk;
	m.err = 0;
	pcopy(pa, kpa(&m), sizeof m);
	if (k)
		pcopy(pa + sizeof m, CPA(head->click), BLK);
	taken = 1;
	return sizeof m + k;
}

int tuwrite(struct file *f, u32 pa, u16 n)
{
	(void)f;
	if (!taken || n < sizeof m)
		return -EINVAL;
	pcopy(kpa(&m), pa, sizeof m);
	if (!m.err && !(head->flags & B_WRITE)) {
		if (n < sizeof m + BLK)
			return -EINVAL;
		pcopy(CPA(head->click), pa + sizeof m, BLK);
	}
	done(m.err != 0);
	if (head)
		wakeup(&srv);
	return n;
}

void tuclose(struct file *f)
{
	(void)f;
	srv = 0;
	while (head)
		done(1);
	wakeup(&srv);
}
