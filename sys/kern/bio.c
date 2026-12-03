/* Buffer cache.  Data lives outside kernel D space; use pcopy. */
#include "kernel.h"

#define NHASH 64
static struct buf buf[NBUF], *hash[NHASH];

void binit(void)
{
	u16 c = memalloc(NBUF * (BLK / 64));
	int i;
	for (i = 0; i < NBUF; i++)
		buf[i].click = c + i * (BLK / 64);
}

/* Start I/O on a busy buffer and wait for it. */
static void bio(struct buf *b, int write)
{
	u16 s = spl(0340);
	b->flags = (b->flags & ~(B_WRITE | B_ERR)) | B_IO | (write ? B_WRITE : 0);
	rpstart(b);
	while (b->flags & B_IO)
		sleep(b, 0);
	spl(s);
	if (b->flags & B_ERR)
		printf("rp0: hard error, block %lu %s\n", b->blk, write ? "write" : "read");
	else if (write)
		b->flags &= ~B_DIRTY;
}

struct buf *getblk(u32 blk)
{
	static int hand;
	struct buf *b, **pp;
	int i, h = (u16)blk & (NHASH - 1);
again:
	for (b = hash[h]; b; b = b->hash)
		if (b->blk == blk) {
			if (b->flags & B_BUSY) {
				sleep(b, 0);
				goto again;
			}
			b->flags |= B_BUSY;
			b->ref = 1;
			return b;
		}
	for (i = 0; i < 2 * NBUF; i++) {
		if (++hand >= NBUF)
			hand = 0;
		b = &buf[hand];
		if (b->flags & B_BUSY)
			continue;
		if (b->ref) {
			b->ref = 0;
			continue;
		}
		if (b->flags & B_DIRTY) {
			b->flags |= B_BUSY;
			bio(b, 1);
			if (b->flags & B_ERR)	/* reported: drop the data */
				b->flags &= ~(B_DIRTY | B_VALID | B_ERR);
			brelse(b);
			goto again;	/* we slept; the block may exist now */
		}
		for (pp = &hash[(u16)b->blk & (NHASH - 1)]; *pp; pp = &(*pp)->hash)
			if (*pp == b) {
				*pp = b->hash;
				break;
			}
		b->blk = blk;
		b->flags = B_BUSY;
		b->ref = 1;
		b->hash = hash[h];
		hash[h] = b;
		return b;
	}
	sleep(buf, 0);		/* everything busy */
	goto again;
}

struct buf *bread(u32 blk)
{
	struct buf *b = getblk(blk);
	if (!(b->flags & B_VALID)) {
		bio(b, 0);
		if (b->flags & B_ERR) {
			pzero(CPA(b->click), BLK);
			b->flags &= ~B_ERR;	/* retried on next bread */
		} else
			b->flags |= B_VALID;
	}
	return b;
}

void brelse(struct buf *b)
{
	b->flags &= ~B_BUSY;
	wakeup(b);
	wakeup(buf);
}

void bflush(void)
{
	struct buf *b;
	for (b = buf; b < buf + NBUF; b++)
		if ((b->flags & (B_DIRTY | B_BUSY)) == B_DIRTY) {
			b->flags |= B_BUSY;
			bio(b, 1);
			brelse(b);
		}
}

void binfo(struct minfo *m)
{
	struct buf *b;
	m->bufs = NBUF;
	m->cache = NBUF / (1024 / BLK);
	for (b = buf; b < buf + NBUF; b++) {
		m->valid += (b->flags & B_VALID) != 0;
		m->dirty += (b->flags & B_DIRTY) != 0;
	}
}
