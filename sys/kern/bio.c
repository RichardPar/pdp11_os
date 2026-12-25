/**
 * @file bio.c
 * @brief Buffer cache.
 *
 * Data lives outside kernel D space, so use pcopy() on CPA(b->click).
 * Buffers are found through a small hash on (dev, blk) and recycled with a
 * clock hand, not an LRU list: B_REF is the "used recently" bit.
 */
#include "kernel.h"

#define NHASH 64
static struct buf buf[NBUF], *hash[NHASH];
static u8 bufwant;	/* someone waits for any buffer to come free */
static u8 asyncerr;	/* write-behind failures not yet reported to a flush */

/** @brief Carve the buffers' memory out of the free list.  Call after memfree(). */
void binit(void)
{
	u16 c = memalloc(NBUF * (BLK / 64));
	int i;
	for (i = 0; i < NBUF; i++)
		buf[i].click = c + i * (BLK / 64);
}

static void ioerr(struct buf *b, int write)
{
	int d = b->dev;
	printf("%s%d: hard error, block %lu %s\n", ISRA(d) ? "ra" : ISTU(d) ? "tu" : !d || d > NRL + NRK ? "rp" : d <= NRL ? "rl" : "rk",
	       ISRA(d) ? d - RA0 : ISTU(d) ? d - TU0 : !d || d > NRL + NRK ? rpunit(d) : d <= NRL ? d - 1 : d - 1 - NRL, b->blk + FSB(d), write ? "write" : "read");
}

/* Start I/O on a busy buffer and sleep until the driver says it is done. */
static void bio(struct buf *b, int write)
{
	u16 s = spl(0340);
	b->flags = (b->flags & ~(B_WRITE | B_ERR)) | B_IO | (write ? B_WRITE : 0);
	packstart(b);
	while (b->flags & B_IO)
		sleep(b, 0);
	spl(s);
	if (b->flags & B_ERR)
		ioerr(b, write);
	else if (write)
		b->flags &= ~B_DIRTY;
}

/**
 * @brief Called by a disk driver, at interrupt level, when a transfer ends.
 *
 * A buffer being written back for its eviction (B_WRITE but no longer
 * B_DIRTY) has no one waiting: it is released here.  Any other has a
 * process asleep in bio().
 */
void biodone(struct buf *b)
{
	rndevent((u16)b->blk);
	if ((b->flags & (B_WRITE | B_DIRTY)) != B_WRITE) {
		wakeup_io(b);
		return;
	}
	if (b->flags & B_ERR) {	/* reported: drop the data */
		ioerr(b, 1);
		b->flags &= ~(B_VALID | B_ERR);
		asyncerr++;
	}
	b->flags &= ~(B_WRITE | B_BUSY);
	if (b->flags & B_WANT) {
		b->flags &= ~B_WANT;
		wakeup_io(b);
	}
	if (bufwant) {
		bufwant = 0;
		wakeup_io(buf);
	}
}

/**
 * @brief Find or claim the buffer for a block, returned busy.
 *
 * Does not read anything: the contents are valid only if B_VALID is set.
 * If a victim has to be flushed first, up to four dirty buffers are started
 * on their way to disk per call and the scan moves on to the next, so write
 * behind never makes the caller wait on a single slow write.
 * May sleep if the buffer is busy or every buffer is.
 */
struct buf *getblk(int dev, u32 blk)
{
	static int hand;
	struct buf *b, **pp;
	int i, started = 0, h = ((u16)blk + dev) & (NHASH - 1);
again:
	for (b = hash[h]; b; b = b->hash)
		if (b->blk == blk && b->dev == dev) {
			if (b->flags & B_BUSY) {
				b->flags |= B_WANT;
				sleep(b, 0);
				goto again;
			}
			b->flags |= B_BUSY | B_REF;
			return b;
		}
	for (i = 0; i < 2 * NBUF; i++) {
		if (++hand >= NBUF)
			hand = 0;
		b = &buf[hand];
		if (b->flags & B_BUSY)
			continue;
		if (b->flags & B_REF) {
			b->flags &= ~B_REF;
			continue;
		}
		if (b->flags & B_DIRTY) {	/* write it back, and look on */
			if (started++ < 4) {
				u16 s = spl(0340);
				b->flags = (b->flags & ~(B_DIRTY | B_ERR)) | B_BUSY | B_IO | B_WRITE;
				packstart(b);
				spl(s);
			}
			continue;
		}
		for (pp = &hash[((u16)b->blk + b->dev) & (NHASH - 1)]; *pp; pp = &(*pp)->hash)
			if (*pp == b) {
				*pp = b->hash;
				break;
			}
		b->blk = blk;
		b->dev = dev;
		b->flags = B_BUSY | B_REF;
		b->hash = hash[h];
		hash[h] = b;
		return b;
	}
	bufwant = 1;
	sleep(buf, 0);		/* everything busy */
	goto again;
}

/**
 * @brief getblk() and read it in if it is not cached.
 *
 * After a failed read the buffer is zeroed and badbuf() is true; changes to
 * it are not written back.  The next bread tries again.
 */
struct buf *bread(int dev, u32 blk)
{
	struct buf *b = getblk(dev, blk);
	if (!(b->flags & B_VALID)) {
		bio(b, 0);
		if (b->flags & B_ERR)
			pzero(CPA(b->click), BLK);
		else
			b->flags |= B_VALID;
	}
	return b;
}

int badbuf(struct buf *b) { return (b->flags & (B_ERR | B_VALID)) == B_ERR; }

/** @brief Release a buffer from bread()/getblk() and wake anyone who wanted it. */
void brelse(struct buf *b)
{
	if (badbuf(b))
		b->flags &= ~B_DIRTY;
	b->flags &= ~B_BUSY;
	if (b->flags & B_WANT) {
		b->flags &= ~B_WANT;
		wakeup_io(b);
	}
	if (bufwant) {
		bufwant = 0;
		wakeup_io(buf);
	}
}

/**
 * @brief Write back one disk, or all of them (dev -1), and wait for the drivers.
 * @return the number of blocks that could not be written.
 */
int bflush(int dev)
{
	struct buf *b;
	int bad = 0;
	for (b = buf; b < buf + NBUF; b++) {
		if (dev >= 0)
			while (b->dev == dev && b->flags & B_BUSY) {
				b->flags |= B_WANT;
				sleep(b, 0);
			}
		if ((dev < 0 || b->dev == dev) && (b->flags & (B_DIRTY | B_BUSY)) == B_DIRTY) {
			b->flags |= B_BUSY;
			bio(b, 1);
			if (b->flags & B_DIRTY)
				bad++;
			brelse(b);
		}
	}
	rpwait();		/* write-behind may still be queued */
	rawait();
	rlwait();
	rkwait();
	tuwait();
	bad += asyncerr;
	asyncerr = 0;
	return bad;
}

/* Forget everything cached from a disk. */
void binval(int dev)
{
	struct buf *b;
	for (b = buf; b < buf + NBUF; b++) {
		while (b->dev == dev && b->flags & B_BUSY) {
			b->flags |= B_WANT;
			sleep(b, 0);
		}
		if (b->dev == dev)
			b->flags = 0;
	}
}

/**
 * @brief Read or write a raw disk by byte offset, through the cache.
 * @param pa  physical address of the user's buffer
 * @return bytes moved, 0 at the end of the disk, or -errno if nothing moved.
 *
 * A write of a whole block skips the read it would only overwrite.  On an
 * MSCP disk the whole blocks of a request of more than 4 KB, from a block
 * boundary and an even address, go as one command straight to or from the
 * caller's memory; the cache is flushed first, and a write drops what it
 * held, to stay in step.  Smaller ones (a filesystem's blocks, as extmount
 * writes them) stay in the cache, written later, as on any other disk.
 * A write to a mounted filesystem, or what is before it, is refused with
 * -EBUSY unless fixable() says it is the fsck case (see fsguard()).
 */
int rawio(int dev, u32 pa, u32 off, u16 n, int write)
{
	u32 size = disksize(dev) << 9, blk;
	u16 done = 0, o, k;
	struct buf *b;

	if (write && off < fsguard(dev))
		return -EBUSY;
	if (off >= size)
		return write ? -ENOSPC : 0;
	if (n > size - off)
		n = (u16)(size - off);
	if (ISRA(dev) && n > 8 * BLK && !((u16)off & (BLK - 1)) && !((u16)pa & 1)) {
		int r;
		k = n & ~(BLK - 1);
		bflush(dev);
		r = raraw(dev, (off >> 9) - FSB(dev), pa, k, write);
		if (write)
			binval(dev);
		if (r < 0)
			return r;
		done = k;
		off += k;
		pa += k;
	}
	while (done < n) {
		o = (u16)off & (BLK - 1);
		k = BLK - o;
		if (k > n - done)
			k = n - done;
		blk = (off >> 9) - FSB(dev);
		b = write && k == BLK ? getblk(dev, blk) : bread(dev, blk);
		if (write && k == BLK)
			b->flags = (b->flags & ~B_ERR) | B_VALID;
		if (badbuf(b)) {
			brelse(b);
			return done ? (int)done : -EIO;
		}
		if (write) {
			pcopy(CPA(b->click) + o, pa, k);
			b->flags |= B_DIRTY;
		} else
			pcopy(pa, CPA(b->click) + o, k);
		brelse(b);
		done += k;
		off += k;
		pa += k;
	}
	return done;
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
