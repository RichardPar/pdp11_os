/**
 * @file fs.c
 * @brief The filesystem.
 *
 * Layout (blocks relative to FSBASE): superblock, free-block bitmap, inodes
 * (8 per block, inode 1 = root), data.  An inode has 9 direct blocks, one
 * indirect, one double indirect and one triple indirect, which is about 1 GB
 * a file.
 *
 * Inodes and directories on a remote mount (dev >= NDISK) are forwarded to
 * the server in rfs.c.
 */
#include "kernel.h"

#define MAGIC 0x50444631UL
#define NDIRECT 9
#define NIND (BLK / 4)
#define MAXBLK (NDIRECT + NIND + (u32)NIND * NIND + (u32)NIND * NIND * NIND)	/* in a file */
#define IPB (BLK / 64)

static struct fs {
	u32 magic, nblocks, ninodes, bmap, itab, data, time;	/* from disk */
	u32 state;		/* too: 0 clean, 1 in use, 2 needs fsck */
	u32 rotor;
	struct inode *on;	/* directory it is mounted on */
	u16 last;		/* last inode allocated */
	u8 busy;		/* mounted, or being mounted or unmounted */
	u8 nm;			/* its name, in names[nm - 1] */
} fs[NDISK];
#define NMNT 8		/* disks mounted at once: the names are kept apart, 32 bytes each */
static char names[NMNT][32];
#define SBSIZE 32
static struct inode inode[NINODE], *ihi = inode;	/* ihi: those from here on have never been used */
/* The rest of each inode, addr[1] on, outside kernel data: a click apiece,
 * laid out as on the disk with the part that struct inode has left unused. */
static u16 iclick;
#define ADDR(i) (16 + 4 * (i))		/* offset of addr[i] */
#define NREST (64 - ADDR(1))

/* Copy part of a block to or from kernel memory. */
static void bget(int dev, u32 blk, u16 off, void *k, u16 n)
{
	struct buf *b = bread(dev, blk);
	pcopy(kpa(k), CPA(b->click) + off, n);
	brelse(b);
}
static void bput(int dev, u32 blk, u16 off, const void *k, u16 n)
{
	struct buf *b = bread(dev, blk);
	pcopy(CPA(b->click) + off, kpa(k), n);
	b->flags |= B_DIRTY;
	brelse(b);
}

/* Record on the disk whether it is in use.  0 if that was written. */
static int mark(int dev, u32 state)
{
	fs[dev].state = state;
	bput(dev, 0, SBSIZE - 4, &fs[dev].state, 4);
	return bflush(dev);
}

void iinit(void) { iclick = memalloc(NINODE); }

/* Physical address of an in-core inode's addr[i]. */
static __attribute__((noinline)) u32 apa(struct inode *ip, int i)
{
	return i ? CPA(iclick + (u16)(ip - inode)) + (u16)ADDR(i) : kpa(ip->d.addr);
}

static u32 iblk(int dev, u16 ino) { return fs[dev].itab + ino / IPB; }

/* Read a local inode from its disk block, or write it there. */
static __attribute__((noinline)) void isync(struct inode *ip, int write)
{
	struct buf *b = bread(ip->dev, iblk(ip->dev, ip->ino));
	u32 pa = CPA(b->click) + ip->ino % IPB * 64, m = kpa(&ip->d);
	u16 n = ADDR(1);
	int i;

	for (i = 0; i < 2; i++) {	/* the part in kernel data, then the rest */
		if (write)
			pcopy(pa, m, n);
		else
			pcopy(m, pa, n);
		pa += n;
		m = apa(ip, 1);
		n = NREST;
	}
	if (write)
		b->flags |= B_DIRTY;
	brelse(b);
}

void fsinit(void)
{
	struct fs *f = &fs[rootdev];
	if (rootdev && packopen(rootdev, 1))
		panic("root disk not ready or write protected");
	bget(rootdev, 0, 0, f, SBSIZE);
	if (f->magic != MAGIC)
		panic("bad root filesystem");
	f->rotor = f->data;
	f->last = 1;
	f->busy = 1;
	if (now < f->time)
		now = f->time;	/* no TOY clock: start from image time */
	printf("root: %lu blocks, %lu inodes\n", f->nblocks, f->ninodes);
	mark(rootdev, f->state ? 2 : 1);	/* init runs fsck if 2 */
}

int fsbusy(int dev) { return fs[dev].busy; }

/* The bytes of a disk a raw write may not touch: up to the end of its
 * mounted filesystem, unless it is the root that fsck may fix at boot. */
u32 fsguard(int dev)
{
	return fs[dev].busy && !fixable(dev) ? (fs[dev].nblocks + FSB(dev)) << 9 : 0;
}

/* The directory a disk or remote mount is on; 0 if none. */
static struct inode *mnton(int dev) { return REMOTE(dev) ? rfson(dev) : fs[dev].on; }

int inuse(int dev)
{
	struct inode *ip;
	for (ip = inode; ip < inode + NINODE; ip++)
		if (ip->ref && ip->dev == dev)
			return 1;
	return 0;
}

/* Raw devices: minor 0-3 are the RL drives, 4-11 the RK drives, 12-18 RH70
 * units 1-7, 255 the root disk. */
int diskno(u16 minor) { return minor == 255 ? rootdev : (int)minor + 1; }
/* The whole drive: a partition after the filesystem is reached through it. */
u32 disksize(int dev) { return dev ? packsize(dev) : rpsize(0); }

/* The root disk may be written directly at boot, while only init and fsck
 * exist.  fsreload then picks up what was changed. */
int fixable(int dev) { return dev == rootdev && !cur->euid && nlive() <= 2; }

void fsreload(void)
{
	struct inode *ip;
	bflush(rootdev);
	for (ip = inode; ip < inode + NINODE; ip++)
		if (ip->ref && ip->dev == rootdev && ip->valid && !ip->lock)
			isync(ip, 0);
	bget(rootdev, 0, SBSIZE - 4, &fs[rootdev].state, 4);
	bget(rootdev, 0, 4, &fs[rootdev].nblocks, 4);	/* resizefs */
}

/* At halt, with nothing else running: write everything, then mark clean the
 * disks that were not waiting for fsck. */
void fsclean(void)
{
	int d;
	for (d = 0; d < NDISK; d++)
		if ((d == rootdev || fs[d].on) && !bflush(d) && fs[d].state == 1)
			mark(d, 0);
}

/* Mount RL disk dev on a directory, taking over the caller's reference. */
int fsmount(int dev, struct inode *on, const char *name)
{
	struct fs *f = &fs[dev];
	int err, n;

	if (f->busy || on->ref != 1 || on->mnt || on->ino == 1)
		return -EBUSY;
	f->busy = 1;
	on->mnt = dev;		/* keeps others from mounting here */
	bflush(dev);		/* before packopen accepts a changed pack */
	if ((err = packopen(dev, 1)))
		goto bad;
	binval(dev);
	bget(dev, 0, 0, f, SBSIZE);
	err = -EINVAL;
	if (f->magic != MAGIC || f->nblocks > packsize(dev) - FSB(dev) || f->bmap != 1 ||
	    f->itab < 1 + ((f->nblocks + 4095) >> 12) || f->ninodes < 8 ||
	    f->ninodes > 65528 || f->data != f->itab + f->ninodes / IPB ||
	    f->data >= f->nblocks)
		goto bad;
	err = -EUCLEAN;
	if (f->state)
		goto bad;
	err = -EBUSY;
	for (n = 0; n < NMNT && names[n][0]; n++)
		;
	if (n == NMNT)
		goto bad;
	err = -EIO;
	if (mark(dev, 1))
		goto bad;
	memcpy(names[n], name, 32);
	f->nm = n + 1;
	f->rotor = f->data;
	f->last = 1;
	f->on = on;
	return 0;
bad:
	on->mnt = 0;
	f->busy = 0;
	return err;
}

int fsumount(int dev)
{
	struct fs *f = &fs[dev];
	struct inode *on = f->on;
	int err;

	if (!on)
		return -EINVAL;
	if (inuse(dev))
		return -EBUSY;
	on->mnt = 0;
	f->on = 0;
	names[f->nm - 1][0] = 0;
	err = bflush(dev) || mark(dev, 0) ? -EIO : 0;
	binval(dev);
	f->busy = 0;
	iput(on);
	return err;
}

int mntinfo(int dev, struct mnt *m)
{
	memset(m, 0, sizeof *m);
	if (fs[dev].on) {
		m->nblocks = fs[dev].nblocks;
		memcpy(m->on, names[fs[dev].nm - 1], sizeof m->on);
	}
	return 0;
}

/* Space on the root or a mounted disk; counts the bitmap. */
int dfinfo(int dev, struct dfree *d)
{
	struct fs *f = &fs[dev];
	u16 w[32];
	u32 b;
	u16 o;
	int i;
	struct buf *bp;

	memset(d, 0, sizeof *d);
	if (dev != rootdev && !f->on)
		return -ENXIO;
	d->on[0] = '/';
	if (dev != rootdev)
		memcpy(d->on, names[f->nm - 1], sizeof d->on);
	d->nblocks = f->nblocks;
	for (b = f->bmap; b < f->bmap + ((f->nblocks + 4095) >> 12); b++) {	/* not a reserve */
		bp = bread(dev, b);
		if (badbuf(bp)) {
			brelse(bp);
			return -EIO;
		}
		for (o = 0; o < BLK; o += sizeof w) {
			pcopy(kpa(w), CPA(bp->click) + o, sizeof w);
			for (i = 0; i < 32; i++)
				if (!w[i])
					d->nfree += 16;
				else		/* drop the lowest clear bit each time */
					for (; w[i] != 0177777; w[i] |= w[i] + 1)
						d->nfree++;
		}
		brelse(bp);
	}
	return 0;
}

/* Allocate a zeroed block; 0 if the disk is full. */
static u32 balloc(int dev)
{
	struct fs *f = &fs[dev];
	u8 m[64];
	u32 blk = f->rotor & ~511UL, left = f->nblocks + 1024;
	struct buf *b;
	int i, j;

	while (left >= 512) {
		if (blk >= f->nblocks)
			blk = 0;
		b = bread(dev, f->bmap + (blk >> 12));
		if (badbuf(b)) {
			brelse(b);
			return 0;
		}
		pcopy(kpa(m), CPA(b->click) + ((u16)(blk >> 3) & 511), 64);
		for (i = 0; i < 64; i++)
			if (m[i] != 0377) {
				for (j = 0; m[i] & 1 << j; j++)
					;
				m[i] |= 1 << j;
				pcopy(CPA(b->click) + ((u16)(blk >> 3) & 511), kpa(m), 64);
				b->flags |= B_DIRTY;
				brelse(b);
				blk += i * 8 + j;
				f->rotor = blk;
				b = getblk(dev, blk);
				pzero(CPA(b->click), BLK);
				b->flags = (b->flags & ~B_ERR) | B_VALID | B_DIRTY;
				brelse(b);
				return blk;
			}
		brelse(b);
		blk += 512;
		left -= 512;
	}
	return 0;
}

static void bfree(int dev, u32 blk)
{
	struct fs *f = &fs[dev];
	u8 m;
	struct buf *b;

	if (blk < f->data || blk >= f->nblocks) {
		printf("fs: bad free %lu\n", blk);
		return;
	}
	b = bread(dev, f->bmap + (blk >> 12));
	pcopy(kpa(&m), CPA(b->click) + ((u16)(blk >> 3) & 511), 1);
	m &= ~(1 << ((u16)blk & 7));
	pcopy(CPA(b->click) + ((u16)(blk >> 3) & 511), kpa(&m), 1);
	b->flags |= B_DIRTY;
	brelse(b);
}

/* ---- in-core inodes ---- */

/**
 * @brief Find an inode in core, or take a free slot for it.
 * @return the inode, referenced but neither locked nor read (see ilock);
 *         0 if the table is full.
 */
struct inode *iget(int dev, u16 ino)
{
	struct inode *ip, *f = 0;
	for (ip = inode; ip < ihi; ip++) {
		if (ip->ref && ip->ino == ino && ip->dev == dev) {
			ip->ref++;
			return ip;
		}
		if (!ip->ref)
			f = ip;
	}
	if (!f && ihi < inode + NINODE)
		f = ihi++;
	if (f) {
		f->ino = ino;
		f->dev = dev;
		f->ref = 1;
		f->lock = f->valid = f->text = f->mnt = 0;
	}
	return f;
}

struct inode *idup(struct inode *ip)
{
	ip->ref++;
	return ip;
}

/** @brief Lock an inode, reading it from disk the first time.  May sleep. */
void ilock(struct inode *ip)
{
	while (ip->lock) {
		ip->lock |= 2;		/* bit 1: someone waits */
		sleep(ip, 0);
	}
	ip->lock = 1;
	if (!ip->valid) {
		if (REMOTE(ip->dev))
			rfsgetattr(ip);
		else
			isync(ip, 0);
		ip->valid = 1;
	}
}

void iunlock(struct inode *ip)
{
	u8 w = ip->lock & 2;
	ip->lock = 0;
	if (w)
		wakeup_io(ip);
}

/** @brief Write the in-core inode back to its block (the buffer is only dirtied). */
void iupdate(struct inode *ip)
{
	if (REMOTE(ip->dev))
		rfssetattr(ip);
	else
		isync(ip, 1);
}

/**
 * @brief Drop a reference.  The last one on an unlinked file frees it.
 */
void iput(struct inode *ip)
{
	if (REMOTE(ip->dev)) {		/* the server keeps or frees the file */
		if (ip->ref == 1) {
			ilock(ip);
			if (ip->ref == 1)
				rfsrelease(ip);
			iunlock(ip);
		}
		ip->ref--;
		return;
	}
	if (ip->ref == 1 && ip->valid && ip->d.nlink == 0) {
		ilock(ip);
		if (ip->ref == 1 && ip->d.mode) {
			if ((ip->d.mode & S_IFMT) != S_IFCHR)
				itrunc(ip);
			memset(&ip->d, 0, sizeof ip->d);
			iupdate(ip);
			ip->valid = 0;
		}
		iunlock(ip);
	}
	ip->ref--;
}

/* Claim a free inode.  Returned referenced, unlocked, nlink 0.  If it returns 0
 * for want of a slot in core, and not on the disk, *err is set to say so. */
struct inode *ialloc(int dev, int *err)
{
	struct fs *f = &fs[dev];
	u16 i, ino = f->last, m;
	struct inode *ip;
	struct buf *b;

	if (REMOTE(dev)) {
		if (!(ino = rfsalloc(dev)))
			return 0;
		if (!(ip = iget(dev, ino)))
			*err = -ENFILE;
		return ip;
	}
	for (i = 0; i < (u16)f->ninodes; i++) {
		if (++ino >= (u16)f->ninodes)
			ino = 2;
		b = bread(dev, iblk(dev, ino));
		if (badbuf(b)) {
			brelse(b);
			return 0;
		}
		pcopy(kpa(&m), CPA(b->click) + ino % IPB * 64, 2);
		if (!m) {
			m = S_IFREG;
			pcopy(CPA(b->click) + ino % IPB * 64, kpa(&m), 2);
			b->flags |= B_DIRTY;
			brelse(b);
			f->last = ino;
			if ((ip = iget(dev, ino)))
				return ip;
			*err = -ENFILE;
			m = 0;
			bput(dev, iblk(dev, ino), ino % IPB * 64, &m, 2);
			return 0;
		}
		brelse(b);
	}
	return 0;
}

/* ---- block mapping ---- */

static u32 indir(int dev, u32 blk, u16 i, int alloc)
{
	u32 a;
	bget(dev, blk, i * 4, &a, 4);
	if (!a && alloc && (a = balloc(dev)))
		bput(dev, blk, i * 4, &a, 4);
	return a;
}

static u32 slot(struct inode *ip, int i, int alloc)
{
	u32 a, pa = apa(ip, i);
	pcopy(kpa(&a), pa, 4);
	if (!a && alloc && (a = balloc(ip->dev)))
		pcopy(pa, kpa(&a), 4);
	return a;
}

/**
 * @brief Disk block holding file block n.
 * @param alloc  allocate it, and any indirect blocks on the way, if missing
 * @return the block, 0 for a hole, or (with alloc) a full disk
 */
static u32 bmap(struct inode *ip, u32 n, int alloc)
{
	u32 b, span = NIND;	/* span: blocks reached through slot i */
	int i = NDIRECT, sh = 0;

	if (n < NDIRECT)
		return slot(ip, (int)n, alloc);
	for (n -= NDIRECT; n >= span; n -= span, span <<= 7, sh += 7, i++)
		if (i == NDIRECT + 2)
			return 0;
	/* 7 bits of n choose a block at each level, the top ones first */
	for (b = slot(ip, i, alloc); b && sh >= 0; sh -= 7)
		b = indir(ip->dev, b, (u16)(n >> sh) & (NIND - 1), alloc);
	return b;
}

static void freeind(int dev, u32 blk, int depth)
{
	u32 a;
	u16 i;
	if (!blk)
		return;
	for (i = 0; i < NIND; i++) {
		bget(dev, blk, i * 4, &a, 4);
		if (a && depth)
			freeind(dev, a, depth - 1);
		else if (a)
			bfree(dev, a);
	}
	bfree(dev, blk);
	if (resched) {		/* a big file takes a while: let others run */
		cur->intr = 0;	/* quiesce() must wait for the rest */
		sched();
	}
}

void itrunc(struct inode *ip)
{
	u32 old[12], pa;
	int i;
	if (REMOTE(ip->dev)) {
		ip->d.size = 0;
		ip->d.mtime = now;
		ip->dirty = 1;
		rfssetattr(ip);
		return;
	}
	pa = apa(ip, 1);
	old[0] = ip->d.addr[0];
	ip->d.addr[0] = 0;
	pcopy(kpa(&old[1]), pa, NREST);
	pzero(pa, NREST);
	ip->d.size = 0;
	ip->d.mtime = now;
	iupdate(ip);		/* drop references before freeing blocks */
	for (i = 0; i < NDIRECT; i++)
		if (old[i])
			bfree(ip->dev, old[i]);
	for (i = 0; i < 3; i++)
		freeind(ip->dev, old[NDIRECT + i], i);
}

/**
 * @brief Read from a file into physical memory.  ip is locked.
 * @return bytes read (short at end of file) or -errno
 */
int readi(struct inode *ip, u32 pa, u32 off, u16 n)
{
	u16 done = 0, o, k;
	u32 blk;
	struct buf *b;

	if (REMOTE(ip->dev))
		return rfsio(ip, RFS_READ, pa, off, n);
	if (off >= ip->d.size)
		return 0;
	if (n > ip->d.size - off)
		n = (u16)(ip->d.size - off);
	while (done < n) {
		o = (u16)off & (BLK - 1);
		k = BLK - o;
		if (k > n - done)
			k = n - done;
		if ((blk = bmap(ip, off >> 9, 0))) {
			b = bread(ip->dev, blk);
			if (badbuf(b)) {
				brelse(b);
				return done ? (int)done : -EIO;
			}
			pcopy(pa, CPA(b->click) + o, k);
			brelse(b);
		} else
			pzero(pa, k);
		done += k;
		off += k;
		pa += k;
	}
	return done;
}

/** @brief Write physical memory into a file, growing it.  ip is locked.  See readi(). */
int writei(struct inode *ip, u32 pa, u32 off, u16 n)
{
	u16 done = 0, o, k;
	u32 blk;
	struct buf *b;
	int err = -ENOSPC;

	if (REMOTE(ip->dev))
		return rfsio(ip, RFS_WRITE, pa, off, n);
	while (done < n) {
		o = (u16)off & (BLK - 1);
		k = BLK - o;
		if (k > n - done)
			k = n - done;
		if (!(blk = bmap(ip, off >> 9, 1))) {
			if (off >= MAXBLK * BLK)
				err = -EFBIG;
			break;
		}
		if (k == BLK) {		/* all of it is replaced: no need to read it */
			b = getblk(ip->dev, blk);
			b->flags = (b->flags & ~B_ERR) | B_VALID;
		} else
			b = bread(ip->dev, blk);
		if (badbuf(b)) {
			brelse(b);
			err = -EIO;
			break;
		}
		pcopy(CPA(b->click) + o, pa, k);
		b->flags |= B_DIRTY;
		brelse(b);
		done += k;
		off += k;
		pa += k;
		if (off > ip->d.size)
			ip->d.size = off;
	}
	ip->d.mtime = now;
	iupdate(ip);
	return done || !n ? (int)done : err;
}

/**
 * @brief Permission check for the current process.
 * @param mode  4 read, 2 write, 1 execute/search
 * @return 0 if allowed, else -EACCES.  Root (euid 0) is always let in.
 */
int access(struct inode *ip, int mode)
{
	u16 m = ip->d.mode;
	if (cur->euid == 0)
		return 0;
	if (cur->euid == ip->d.uid)
		m >>= 6;
	else if (cur->egid == ip->d.gid)
		m >>= 3;
	return (m & mode) == (u16)mode ? 0 : -EACCES;
}

/* ---- directories (dp locked) ---- */

static int nameeq(const char *a, const char *b)
{
	int i;
	for (i = 0; i < DIRSIZ; i++) {
		if (a[i] != b[i])
			return 0;
		if (!a[i])
			break;
	}
	return 1;
}

/**
 * @brief Find name in directory dp.
 * @param off  if not 0, set to the entry's byte offset
 * @return its inode number, or 0
 */
u16 dirlookup(struct inode *dp, const char *name, u32 *off)
{
	struct dirent de[8];
	u32 o;
	int n, i;
	if (REMOTE(dp->dev))
		return rfslookup(dp, name);
	for (o = 0; (n = readi(dp, kpa(de), o, sizeof de)) > 0; o += n)
		for (i = 0; i < n / (int)sizeof de[0]; i++)
			if (de[i].d_ino && nameeq(de[i].d_name, name)) {
				if (off)
					*off = o + i * sizeof de[0];
				return de[i].d_ino;
			}
	return 0;
}

int dirlink(struct inode *dp, const char *name, u16 ino)
{
	struct dirent de, chunk[8];
	u32 o;
	int i, r, n;
	if (REMOTE(dp->dev)) {
		struct inode *ip = iget(dp->dev, ino);	/* in core already */
		r = ip ? rfslink(dp, name, ino, ip->d.mode) : -ENFILE;
		if (ip) {
			ip->dirty = 1;	/* even empty, a new file goes back */
			ip->ref--;
		}
		return r;
	}
	for (o = 0; o < dp->d.size;) {	/* the first free slot, 8 entries a read */
		n = readi(dp, kpa(chunk), o, sizeof chunk);
		if (n < (int)sizeof de) {
			o += sizeof de;
			continue;
		}
		n /= (int)sizeof de;
		for (i = 0; i < n && chunk[i].d_ino; i++)
			;
		o += i * sizeof de;
		if (i < n)
			break;
	}
	memset(&de, 0, sizeof de);
	de.d_ino = ino;
	for (i = 0; i < DIRSIZ && name[i]; i++)
		de.d_name[i] = name[i];
	r = writei(dp, kpa(&de), o, sizeof de);
	return r == sizeof de ? 0 : r < 0 ? r : -ENOSPC;
}

int dirempty(struct inode *dp)
{
	struct dirent de;
	u32 o;
	if (REMOTE(dp->dev))
		return 1;		/* the server refuses to remove a full one */
	for (o = 2 * sizeof de; o < dp->d.size; o += sizeof de)
		if (readi(dp, kpa(&de), o, sizeof de) == sizeof de && de.d_ino)
			return 0;
	return 1;
}

/* From a directory with a disk mounted on it to the root of that disk. */
struct inode *cross(struct inode *ip)
{
	struct inode *r;
	if (!ip->mnt || !mnton(ip->mnt))
		return ip;
	r = iget(ip->mnt, 1);
	iput(ip);
	return r;
}

/**
 * @brief Walk a path (the guts of namei and nameiparent).
 * @param name  if set, stop at the parent and copy the last component here
 * @param err   0, or why it returned NULL
 * @return the inode, referenced but not locked
 *
 * Crosses mount points going down (cross) and ".." going up out of one.
 */
static struct inode *walk(const char *p, char *name, int *err)
{
	char c[NAME_MAX + 1];	/* cut to DIRSIZ in this system's own directories */
	struct inode *ip, *np;
	u16 ino;
	int i;

	*err = -ENOENT;
	if (!*p)
		return 0;
	ip = *p == '/' ? iget(rootdev, 1) : idup(cur->cwd);
	if (!ip) {
		*err = -ENFILE;
		return 0;
	}
	for (;;) {
		while (*p == '/')
			p++;
		if (!*p) {
			if (name) {	/* "/" has no parent entry */
				iput(ip);
				*err = -EEXIST;
				return 0;
			}
			*err = 0;
			return ip;
		}
		for (i = 0; *p && *p != '/'; p++)
			if (i < NAME_MAX)
				c[i++] = *p;
		c[i] = 0;
		while (*p == '/')
			p++;
		if (ip->dev != rootdev && ip->ino == 1 && c[0] == '.' && c[1] == '.' && !c[2]) {
			np = idup(mnton(ip->dev));	/* up out of a mount */
			iput(ip);
			ip = np;
		}
		ilock(ip);
		np = 0;
		if ((ip->d.mode & S_IFMT) != S_IFDIR)
			*err = -ENOTDIR;
		else if ((*err = access(ip, 1)))
			;
		else if (name && !*p) {
			memcpy(name, c, sizeof c);
			iunlock(ip);
			return ip;
		} else if (!(ino = dirlookup(ip, c, 0)))
			*err = -ENOENT;
		else if (!(np = iget(ip->dev, ino)) || !(np = cross(np)))
			*err = -ENFILE;
		iunlock(ip);
		iput(ip);
		if (!np)
			return 0;
		ip = np;
	}
}

/** @brief Path to inode.  See walk(). */
struct inode *namei(const char *p, int *err) { return walk(p, 0, err); }
struct inode *nameiparent(const char *p, char *name, int *err) { return walk(p, name, err); }

void inodeinfo(struct minfo *m)
{
	struct inode *ip;
	m->ninode = NINODE;
	for (ip = inode; ip < inode + NINODE; ip++)
		m->inodes += ip->ref != 0;
}
