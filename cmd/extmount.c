/* /lib/extmount: serve an ext2, ext3 or ext4 filesystem for mount, which
 * runs it when the device holds one:
 *
 *	mount [-t] [-r] /dev/rootp2 /mnt	partition 2 of the root disk
 *	mount /dev/rl1 /mnt			a whole pack
 *	umount /mnt
 *
 * A disk's partitions are its MBR table's (see part), named as the disk with
 * p1-p4 after it; the disk itself is read and written, raw (O_PASTFS: on the
 * root disk the kernel lets nothing before the end of its own filesystem be
 * written).  The kernel's own format stays in the kernel: this is served
 * from here, in this process's memory, by way of a remote mount
 * (sys/kern/rfs.c).
 *
 * ext2, ext3 and ext4 can be written: files made, written, truncated and
 * removed, directories made and removed, links, modes, owners and times.
 * For ext4 as mke2fs makes it: extents (grown, split, cut; an unwritten
 * one split where it is written), 64-bit descriptors, flex_bg, and the
 * crc32c of metadata_csum on all that is written (uninit_bg's crc16 on
 * group descriptors); a group mke2fs left with no bitmaps has them made
 * when first used; a directory's htree index is let go when a name is
 * added, its blocks made plain.  ext3's and ext4's journal is written, as
 * Linux does with data=ordered (below), so a system that stops leaves a
 * filesystem the next mount makes whole.  Anything else is mounted read-only, saying why: -r (or -o ro),
 * a write-protected pack, features not written here (bigalloc, quotas,
 * MMP, inline data's), a journal that could not be replayed, or a
 * filesystem not unmounted cleanly (e2fsck it).  While mounted for writing
 * it is marked not clean, and clean again at umount.
 *
 * Read: checksums are not checked; inline data, encryption and meta_bg
 * are refused, and so is a block past 2^32.  A journal left with transactions in it (the system
 * stopped) is replayed at mount, as Linux does, unless the disk is not to
 * be written; then the files' orphan list is dealt with where it is
 * written.  Names are whole, to 255 characters: the kernel sends a
 * name after its request, and a listing is in the long form readdir()
 * knows (lib/libc/dir.c).  Symbolic links read as small files holding where they point; devices,
 * fifos and sockets are not shown, nor can they be made.  Set-user-ID bits
 * are not shown.  Inode numbers past 64511 are given numbers of their own
 * while there is room for them (1024).
 *
 * It runs as a daemon from the mount until umount; -t writes what it does to
 * /tmp/extmount.log. */
#include <libc.h>
#include <setjmp.h>

#define EXT_MAGIC 0xef53
#define I_FILETYPE 0x2
#define I_RECOVER 0x4
#define I_EXTENTS 0x40
#define I_64BIT 0x80
#define I_MMP 0x100
#define I_FLEX_BG 0x200
#define I_EA_INODE 0x400
#define I_CSUM_SEED 0x2000
#define I_LARGEDIR 0x4000
#define I_OK (I_FILETYPE | I_RECOVER | I_EXTENTS | I_64BIT | I_MMP | I_FLEX_BG | \
	      I_EA_INODE | I_CSUM_SEED | I_LARGEDIR)	/* all that matters to a reader */
#define I_WRITE (I_FILETYPE | I_FLEX_BG | I_EXTENTS | I_64BIT | I_CSUM_SEED | I_LARGEDIR)	/* and to a writer */
/* read-only features a writer keeps right: sparse_super, large_file,
 * huge_file, uninit_bg, dir_nlink, extra_isize, metadata_csum */
#define R_WRITE 0x47b
#define R_GDTCSUM 0x10		/* uninit_bg: group descriptors have a crc16 */
#define R_CSUM 0x400		/* metadata_csum: everything has a crc32c */
#define C_NOWRITE 0x1300	/* exclude_bitmap, sparse_super2, orphan_file: not written */
#define BG_INODE_UNINIT 1	/* a group's inode bitmap is not yet made */
#define BG_BLOCK_UNINIT 2	/* nor its block bitmap */
#define F_INDEX 0x1000		/* a directory has an htree index */
#define F_HUGE 0x40000		/* i_blocks counts filesystem blocks */
#define F_EXTENTS 0x80000	/* an inode's blocks are an extent tree */
#define X_MAGIC 0xf30a
#define XATTR_MAGIC 0xea020000UL

#define POOL 28672		/* block cache: 28, 14 or 7 blocks */
#define MOUNTPOOL 20480		/* while mounting: the rest is the journal replay's */
#define NI 16			/* inodes cached */
#define HIGH 0xfc00u		/* handles from here are for big inode numbers */
#define NHIGH 1024

static jmp_buf failed;
static int failerr, trace, fd, ch = -1;
#define REFUSE(e) (failerr = (e), longjmp(failed, 1))

static long part;			/* first block of the filesystem's partition */
static u8 lbs, rw, sbdirty;		/* log2 of the block size; writable */
static u16 bs, isz, dsz, extra;		/* block, inode, group descriptor size; i_extra_isize */
static u32 ninodes, ipg, gdt, nhigh;	/* gdt: the first group descriptor block */
static u32 nblocks, fdb, bpg, ngroups, firstino, irotor;
static u32 incompat;
static u8 csum;				/* 0, 1: crc16 on group descriptors (uninit_bg), 2: metadata_csum */
static u32 seed;			/* metadata_csum's: from the UUID */
static u8 jb[4096];			/* a block's worth, to make one in */
static u32 high[NHIGH];			/* the inode of handle HIGH + i */
static u8 sb[1024];			/* the superblock */

static u32 g32(const u8 *p)
{
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}
static u16 g16(const u8 *p) { return p[0] | p[1] << 8; }
static void p32(u8 *p, u32 v) { p[0] = v, p[1] = v >> 8, p[2] = v >> 16, p[3] = v >> 24; }
static void p16(u8 *p, u16 v) { p[0] = v, p[1] = v >> 8; }

static void say(const char *f, long a)
{
	if (trace) {
		fprintf(stderr, f, a);
		fputc('\n', stderr);
	}
}

/* ---- blocks ---- */

/* The cache.  With a journal (jon) a block changed is not written at once:
 * it stays here, dirty, until the transaction it is in is committed, and
 * only then is it written where it belongs. */
static u8 pool[POOL];
static u32 ctag[POOL / 1024];
static u16 cage[POOL / 1024], tick, nslot, ndirty;
static u8 cvalid[POOL / 1024], cdirty[POOL / 1024];
static u8 jon, incommit;
static void commit(int full);

static long where(u32 blk, u16 off) { return (part << 9) + ((long)blk << lbs) + off; }

static int rdat(u32 blk, u16 off, void *b, u16 n)
{
	long at = where(blk, off);
	return lseek(fd, at, 0) == at && read(fd, b, n) == (int)n ? 0 : -1;
}

static void wrat(u32 blk, u16 off, const void *b, u16 n)
{
	long at = where(blk, off);
	if (lseek(fd, at, 0) != at || write(fd, b, n) != (int)n) {
		say("write error, block %ld", (long)blk);
		REFUSE(EIO);
	}
}

/* Block blk, from the cache; read: from the disk if not there, else zeros.
 * A dirty one is not let go: if all are, what they hold is committed. */
static u8 *slot(u32 blk, int read)
{
	int i, n = nslot, old;
	u8 *p;
again:
	old = -1;
	for (i = 0; i < n; i++) {
		if (cvalid[i] && ctag[i] == blk) {
			cage[i] = ++tick;
			p = pool + ((u16)i << lbs);
			if (!read)
				memset(p, 0, bs);
			return p;
		}
		if (!cvalid[i]) {
			if (old < 0 || cvalid[old])
				old = i;
		} else if (!cdirty[i] && (old < 0 || (cvalid[old] && (u16)(tick - cage[i]) > (u16)(tick - cage[old]))))
			old = i;
	}
	if (old < 0) {
		if (incommit)
			REFUSE(EIO);
		say("the cache is full: committed early", 0L);
		commit(0);
		goto again;
	}
	p = pool + ((u16)old << lbs);
	cvalid[old] = 0;
	if (!read)
		memset(p, 0, bs);
	else if (rdat(blk, 0, p, bs) < 0) {
		say("read error, block %ld", (long)blk);
		REFUSE(EIO);
	}
	ctag[old] = blk;
	cvalid[old] = 1;
	cage[old] = ++tick;
	return p;
}
static u8 *block(u32 blk) { return slot(blk, 1); }

/* The cached block of metadata that p points into has changed.  Without a
 * journal it is written at once, so the cache is never ahead of the disk
 * (the kernel's own cache then holds it a while); with one it waits, in the
 * transaction. */
static void bput(u8 *p)
{
	u16 i = (u16)(p - pool) >> lbs;
	if (!jon)
		wrat(ctag[i], 0, pool + (i << lbs), bs);
	else if (!cdirty[i]) {
		cdirty[i] = 1;
		ndirty++;
	}
}

static int logged(u32 b);
static void ckpt(void);

/* A cached block of a file's data, changed: written at once, not journaled
 * (as Linux's data=ordered: it is on the disk before the transaction that
 * gives it to the file is committed).  Not over a copy of it in the journal
 * that a replay would put back. */
static void fput(u8 *p)
{
	u16 i = (u16)(p - pool) >> lbs;
	if (jon && logged(ctag[i]))
		ckpt();
	wrat(ctag[i], 0, pool + (i << lbs), bs);
}

/* Block b has been freed: what the cache has of it goes, dirty or not, so
 * it is not written over what b is used for next; nor may a replay put back
 * a copy of it from the journal. */
static void discard(u32 b)
{
	u16 i;
	for (i = 0; i < nslot; i++)
		if (cvalid[i] && ctag[i] == b) {
			if (cdirty[i]) {
				cdirty[i] = 0;
				ndirty--;
			}
			cvalid[i] = 0;
		}
	if (logged(b))
		ckpt();
}

/* ---- checksums ---- */

/* crc32c as ext4 and jbd2 use it: from crc, not inverted at the end (libc's
 * crc32c.s, in assembler: it was half of the time of writing). */
u32 crc32c(u32 c, const u8 *p, u16 n);

/* uninit_bg's crc16 (the ANSI one, reflected). */
static u16 crc16(u16 c, const u8 *p, u16 n)
{
	u8 k;
	while (n--)
		for (c ^= *p++, k = 0; k < 8; k++)
			c = c & 1 ? c >> 1 ^ 0xa001 : c >> 1;
	return c;
}

/* The superblock's checksum, where it has one: before it is written. */
static void sbsum(void)
{
	if (g32(sb + 100) & R_CSUM)
		p32(sb + 0x3fc, crc32c(0xffffffffUL, sb, 0x3fc));
}

static void sbput(void)
{
	long at = where(0, 1024);
	sbsum();
	if (lseek(fd, at, 0) != at || write(fd, sb, sizeof sb) != sizeof sb)
		REFUSE(EIO);
	sbdirty = 0;
}

/* Group g's descriptor. */
static u8 *gd(u32 g)
{
	u32 at = g * dsz;
	return block(gdt + (at >> lbs)) + ((u16)at & (bs - 1));
}

static void far(void)
{
	say("a block number past 2^32", 0L);
	REFUSE(EIO);
}

/* Group descriptors changed in this request, their checksums (and their
 * bitmaps') to be made at the end of it: once, not at each bit. */
static u32 gdirt[8];
static u8 ngd;

static void gsum(u32 g)
{
	u8 *p, t[4], d[64];
	u32 c;
	u16 fl;
	memcpy(d, gd(g), dsz);
	fl = g16(d + 0x12);
	if (csum == 2) {
		if (!(fl & BG_BLOCK_UNINIT)) {
			c = crc32c(seed, block(g32(d)), (u16)(bpg >> 3));
			p16(d + 0x18, c);
			if (dsz >= 64)
				p16(d + 0x38, c >> 16);
		}
		if (!(fl & BG_INODE_UNINIT)) {
			c = crc32c(seed, block(g32(d + 4)), (u16)(ipg >> 3));
			p16(d + 0x1a, c);
			if (dsz >= 64)
				p16(d + 0x3a, c >> 16);
		}
	}
	p32(t, g);
	p16(d + 0x1e, 0);
	if (csum == 2)
		c = crc32c(crc32c(seed, t, 4), d, dsz);
	else {
		c = crc16(crc16(crc16(0xffff, sb + 0x68, 16), t, 4), d, 0x1e);
		if (incompat & I_64BIT && dsz > 0x20)
			c = crc16(c, d + 0x20, dsz - 0x20);
	}
	p16(d + 0x1e, c);
	p = gd(g);
	memcpy(p, d, dsz);
	bput(p);
}

static void gflush(void)
{
	u8 i, n = ngd;
	ngd = 0;
	for (i = 0; i < n; i++)
		gsum(gdirt[i]);
}

static void gmark(u32 g)
{
	u8 i;
	if (!csum)
		return;
	for (i = 0; i < ngd; i++)
		if (gdirt[i] == g)
			return;
	if (ngd == sizeof gdirt / sizeof gdirt[0])
		gflush();
	gdirt[ngd++] = g;
}

/* Does group g hold a copy of the superblock and descriptors? */
static int hassuper(u32 g)
{
	u32 b, p;
	if (g <= 1 || !(g32(sb + 100) & 1))
		return 1;
	for (b = 3; b <= 7; b += 2) {
		for (p = b; p < g; p *= b)
			;
		if (p == g)
			return 1;
	}
	return 0;
}

/* Bits of m for the blocks from..from+n that are in the group from start, of len. */
static void mark(u8 *m, u32 from, u32 n, u32 start, u32 len)
{
	u32 a = from < start ? start : from, z = from + n > start + len ? start + len : from + n;
	for (; a < z; a++)
		m[(u16)((a - start) >> 3)] |= 1 << ((u16)(a - start) & 7);
}

/* A group mke2fs left with its bitmaps not made (uninit_bg, metadata_csum):
 * make them, as the kernel does, before its first block or inode is taken.
 * Its block bitmap has what is there already: a copy of the superblock and
 * descriptors, and any group's bitmaps and inode table (flex_bg puts them
 * together), and the bits past its end. */
static void ginit(u32 g)
{
	u8 *p;
	u16 fl;
	u32 i, h, start = fdb + g * bpg, len, itb, end = (u32)bs << 3;
	p = gd(g);
	fl = g16(p + 0x12);
	if (!csum || !(fl & (BG_INODE_UNINIT | BG_BLOCK_UNINIT)))
		return;
	if (fl & BG_INODE_UNINIT) {
		memset(jb, 0, bs);
		for (i = ipg; i < end; i++)
			jb[(u16)(i >> 3)] |= 1 << ((u16)i & 7);
		i = g32(gd(g) + 4);
		memcpy(p = slot(i, 0), jb, bs);
		bput(p);
	}
	if (fl & BG_BLOCK_UNINIT) {
		len = g == ngroups - 1 ? nblocks - start : bpg;
		itb = (ipg * isz + bs - 1) >> lbs;
		memset(jb, 0, bs);
		if (hassuper(g))
			mark(jb, start, 1 + ((ngroups * dsz + bs - 1) >> lbs) +
			     (g32(sb + 92) & 0x10 ? g16(sb + 0xce) : 0), start, len);
		for (h = 0; h < ngroups; h++) {
			p = gd(h);
			mark(jb, g32(p), 1, start, len);
			mark(jb, g32(p + 4), 1, start, len);
			mark(jb, g32(p + 8), itb, start, len);
		}
		for (i = len; i < end; i++)
			jb[(u16)(i >> 3)] |= 1 << ((u16)i & 7);
		i = g32(gd(g));
		memcpy(p = slot(i, 0), jb, bs);
		bput(p);
	}
	p = gd(g);
	p16(p + 0x12, fl & ~(BG_INODE_UNINIT | BG_BLOCK_UNINIT));
	bput(p);
	gmark(g);
	say("group %ld made", (long)g);
}

/* Find a clear bit in group g's bitmap at block bm, of n, from lo; set it. */
static int takebit(u32 bm, u32 n, u32 lo)
{
	u8 *b = block(bm);
	u32 i;
	for (i = lo; i < n; i++) {
		if (b[i >> 3] == 0xff && !(i & 7)) {
			i += 7;
			continue;
		}
		if (!(b[i >> 3] >> (i & 7) & 1)) {
			b[i >> 3] |= 1 << (i & 7);
			bput(b);
			return (int)i;
		}
	}
	return -1;
}

static void dropbit(u32 bm, u32 i)
{
	u8 *b = block(bm);
	if (!(b[i >> 3] >> (i & 7) & 1))
		say("freeing what is free: %ld", (long)i);
	b[i >> 3] &= ~(1 << (i & 7));
	bput(b);
}

/* Count field o (2 bytes) of group g's descriptor, and the superblock's at so, by d. */
static void count(u32 g, u16 o, u16 so, int d)
{
	u8 *p = gd(g);
	p16(p + o, g16(p + o) + d);
	bput(p);
	gmark(g);
	if (so) {
		p32(sb + so, g32(sb + so) + d);
		sbdirty = 1;
	}
}

/* A new block, at disk block goal or after it if it can be, else in the
 * groups after; 0s in the cache, not yet written. */
static u32 balloc(u32 goal)
{
	u32 k, g, n, g0, lo;
	int i;
	if (goal < fdb || goal >= nblocks)
		goal = fdb;
	g0 = (goal - fdb) / bpg;
	for (k = 0; k < ngroups; k++) {
		g = g0 + k < ngroups ? g0 + k : g0 + k - ngroups;
		if (!g16(gd(g) + 12))
			continue;
		ginit(g);
		n = g == ngroups - 1 ? nblocks - fdb - g * bpg : bpg;
		lo = k ? 0 : goal - fdb - g * bpg;
		if ((i = takebit(g32(gd(g)), n, lo)) < 0 && (!lo || (i = takebit(g32(gd(g)), lo, 0)) < 0))
			continue;
		count(g, 12, 12, -1);
		slot(fdb + g * bpg + i, 0);
		return fdb + g * bpg + i;
	}
	REFUSE(ENOSPC);
	return 0;
}

static void bfree(u32 b)
{
	u32 g;
	if (b < fdb || b >= nblocks) {
		say("freeing block %ld, not in the filesystem", (long)b);
		return;
	}
	if (jon)
		discard(b);
	g = (b - fdb) / bpg;
	dropbit(g32(gd(g)), b - fdb - g * bpg);
	count(g, 12, 12, 1);
}

/* ---- inodes ---- */

static struct ino {
	u32 e;				/* 0: slot free */
	u16 mode, uid, gid, nlink, age;
	u32 size, mtime, nblk, acl, flags, dtime, gen;
	u8 ib[60];			/* i_block: 15 addresses, an extent tree's root, or a short link */
	u32 xl, xn, xp;			/* the extent last used: from file block xl, xn blocks at xp (0: unwritten) */
	u32 iblk;			/* where it is */
	u16 ioff;
	u8 big;				/* 4 GB or more */
} ic[NI];
static u16 iage;

/* Handles: the root is RFS_ROOT; an inode number that fits is its own. */
static u16 handle(u32 e)
{
	u32 i;
	if (e == 2)
		return RFS_ROOT;
	if (e < HIGH)
		return (u16)e;
	for (i = 0; i < nhigh; i++)
		if (high[i] == e)
			return HIGH + i;
	if (nhigh == NHIGH)
		return 0;		/* no room: not shown */
	high[nhigh] = e;
	return HIGH + nhigh++;
}

static u32 inum(u16 h)
{
	u32 e = h == RFS_ROOT ? 2 : h < HIGH ? h : h - HIGH < nhigh ? high[h - HIGH] : 0;
	if (h == 2 || !e || e > ninodes)
		REFUSE(ENOENT);
	return e;
}

static struct ino *iget(u32 e)
{
	struct ino *ip, *old = ic;
	u32 g, idx, at;
	u8 *p;
	for (ip = ic; ip < ic + NI; ip++) {
		if (ip->e == e) {
			ip->age = ++iage;
			return ip;
		}
		if ((u16)(iage - ip->age) > (u16)(iage - old->age))
			old = ip;
	}
	ip = old;
	ip->e = 0;
	g = (e - 1) / ipg;
	idx = (e - 1) - g * ipg;
	p = gd(g);
	if (dsz >= 64 && g32(p + 40))
		far();			/* the inode table past 2^32 */
	at = idx * isz;
	ip->iblk = g32(p + 8) + (at >> lbs);
	ip->ioff = (u16)at & (bs - 1);
	p = block(ip->iblk) + ip->ioff;
	ip->mode = g16(p);
	ip->uid = g16(p + 2);
	ip->size = g32(p + 4);
	ip->mtime = g32(p + 16);
	ip->dtime = g32(p + 20);
	ip->gid = g16(p + 24);
	ip->nlink = g16(p + 26);
	ip->nblk = g32(p + 28);
	ip->acl = g32(p + 104);
	ip->flags = g32(p + 32);
	ip->gen = g32(p + 0x64);
	ip->big = (ip->mode & 0xf000) == 0x8000 && g32(p + 108);
	if (ip->big)
		ip->size = 0xffffffffUL;	/* 4 GB or more: what of it fits */
	memcpy(ip->ib, p + 40, 60);
	ip->xn = 0;
	ip->e = e;
	ip->age = ++iage;
	return ip;
}

/* metadata_csum: inode e's checksum, of its isz bytes at p. */
static void isum(u32 e, u8 *p)
{
	u8 t[4];
	u32 c;
	int hi;
	if (csum != 2)
		return;
	hi = isz > 128 && 128 + g16(p + 0x80) >= 0x84;
	p16(p + 0x7c, 0);
	if (hi)
		p16(p + 0x82, 0);
	p32(t, e);
	c = crc32c(crc32c(crc32c(seed, t, 4), p + 0x64, 4), p, isz);
	p16(p + 0x7c, c);
	if (hi)
		p16(p + 0x82, c >> 16);
}

/* What the checksums of an inode's blocks (extents, directories) start from. */
static u32 iseed(struct ino *ip)
{
	u8 t[4];
	u32 c;
	p32(t, ip->e);
	c = crc32c(seed, t, 4);
	p32(t, ip->gen);
	return crc32c(c, t, 4);
}

/* Write an inode back: what is kept here; the rest as it was. */
static void iput(struct ino *ip)
{
	u8 *p = block(ip->iblk) + ip->ioff;
	u32 t = time(0);
	p16(p, ip->mode);
	p16(p + 2, ip->uid);
	p32(p + 4, ip->size);
	p32(p + 12, t);			/* ctime */
	p32(p + 16, ip->mtime);
	p32(p + 20, ip->dtime);
	p16(p + 24, ip->gid);
	p16(p + 26, ip->nlink);
	p32(p + 28, ip->nblk);
	p32(p + 32, ip->flags);
	memcpy(p + 40, ip->ib, 60);
	p32(p + 104, ip->acl);
	isum(ip->e, p);
	bput(p);
}

/* A new inode, all 0s: no links yet (RFS_ALLOC, then RFS_LINK names it). */
static u32 ialloc(void)
{
	static u32 igen;
	u32 k, g, e, u;
	struct ino *ip;
	u8 *p;
	int i;
	for (k = 0; k < ngroups; k++) {
		g = irotor + k < ngroups ? irotor + k : irotor + k - ngroups;
		if (!g16(gd(g) + 14))
			continue;
		ginit(g);
		if ((i = takebit(g32(gd(g) + 4), ipg, g ? 0 : firstino - 1)) < 0)
			continue;
		count(g, 14, 16, -1);
		if (csum) {		/* the inode table's unused end, which e2fsck does not look at */
			p = gd(g);
			u = g16(p + 0x1c) | (dsz >= 64 ? (u32)g16(p + 0x32) << 16 : 0);
			if ((u32)i >= ipg - u) {
				u = ipg - i - 1;
				p16(p + 0x1c, u);
				if (dsz >= 64)
					p16(p + 0x32, u >> 16);
				bput(p);
			}
		}
		irotor = g;
		e = g * ipg + i + 1;
		for (ip = ic; ip < ic + NI; ip++)
			if (ip->e == e)
				ip->e = 0;
		ip = iget(e);
		p = block(ip->iblk) + ip->ioff;
		memset(p, 0, isz);
		if (isz > 128)
			p16(p + 128, extra);
		p32(p + 8, time(0));
		p32(p + 16, time(0));
		p32(p + 0x64, time(0) + ++igen);	/* i_generation */
		isum(e, p);
		bput(p);
		ip->e = 0;		/* read it again */
		return e;
	}
	REFUSE(ENOSPC);
	return 0;
}

static void ifree(struct ino *ip)
{
	u32 g = (ip->e - 1) / ipg;
	dropbit(g32(gd(g) + 4), ip->e - 1 - g * ipg);
	count(g, 14, 16, 1);
	if ((ip->mode & 0xf000) == 0x4000)
		count(g, 16, 0, -1);
	ip->nlink = 0;
	ip->dtime = time(0);
	iput(ip);
}

/* A short symbolic link keeps its target in i_block. */
static int fastlink(struct ino *ip)
{
	return (ip->mode & 0xf000) == 0xa000 && !(ip->flags & F_EXTENTS) &&
	       ip->nblk == (ip->acl ? (u32)bs >> 9 : 0);
}

static u32 ind(u32 b, u32 i) { return b ? g32(block(b) + ((u16)i << 2)) : 0; }

/* ext4: the disk block of file block lb, from the extent tree: a node is a
 * header (magic, entries, most, depth) then 12-byte entries, in order of
 * file block.  A leaf's entries are extents; an index's, the nodes below. */
static u32 xmap(struct ino *ip, u32 lb)
{
	u8 *n = ip->ib, *e, *c;
	u16 k, i, len, depth = 0;
	if (ip->xn && lb - ip->xl < ip->xn)
		return ip->xp ? ip->xp + (lb - ip->xl) : 0;
	for (;;) {
		k = g16(n + 2);
		if (g16(n) != X_MAGIC || ++depth > 6 || k > (n == ip->ib ? 4 : (bs - 12) / 12)) {
			say("bad extent tree, inode %ld", (long)ip->e);
			REFUSE(EIO);
		}
		e = n + 12;
		if (!g16(n + 6)) {		/* a leaf */
			for (i = 0; i < k; i++, e += 12) {
				len = g16(e + 4);
				if (lb < g32(e) || lb - g32(e) >= (len > 32768 ? len - 32768u : len))
					continue;
				if (g16(e + 6))
					far();
				ip->xl = g32(e);
				ip->xn = len > 32768 ? len - 32768u : len;
				ip->xp = len > 32768 ? 0 : g32(e + 8);	/* unwritten: reads as zeros */
				return ip->xp ? ip->xp + (lb - ip->xl) : 0;
			}
			return 0;		/* a hole */
		}
		for (c = 0, i = 0; i < k && g32(e) <= lb; i++, e += 12)
			c = e;
		if (!c)
			return 0;
		if (g16(c + 8))
			far();
		n = block(g32(c + 4));
	}
}

/* ---- extents, written ----
 *
 * A path from the root to the leaf for a file block: each level's node
 * (its disk block; 0 for the root, in i_block) and the entry taken there,
 * in the leaf the extent at or before it (0xffff: none).  Keys are each
 * entry's first file block; a node's entries in order of them; an index
 * entry's key at most the first below it.  A node changed is written at
 * once, its checksum made (the root goes with its inode, by the caller). */
static u32 xpb[6];
static u16 xpi[6], xdep;
static u32 newblk(struct ino *ip, int indirect);

static u8 *xnode(struct ino *ip, u16 l) { return l ? block(xpb[l]) : ip->ib; }

static void xsumb(struct ino *ip, u8 *n)
{
	u16 o = 12 + 12 * g16(n + 4);
	if (csum == 2 && o + 4 <= bs)
		p32(n + o, crc32c(iseed(ip), n, o));
}

static void xput(struct ino *ip, u16 l)
{
	u8 *n;
	if (l) {
		xsumb(ip, n = block(xpb[l]));
		bput(n);
	}
}

/* A new file's (or directory's) i_block: an empty tree. */
static void xinit(struct ino *ip)
{
	memset(ip->ib, 0, 60);
	p16(ip->ib, X_MAGIC);
	p16(ip->ib + 4, 4);
	ip->flags |= F_EXTENTS;
}

static void xfind(struct ino *ip, u32 lb)
{
	u8 *n;
	u16 l = 0, k, i, c;
	ip->xn = 0;
	for (;;) {
		n = xnode(ip, l);
		k = g16(n + 2);
		if (g16(n) != X_MAGIC || l > 4 || k > g16(n + 4)) {
			say("bad extent tree, inode %ld", (long)ip->e);
			REFUSE(EIO);
		}
		for (c = 0xffff, i = 0; i < k && g32(n + 12 + 12 * i) <= lb; i++)
			c = i;
		if (!g16(n + 6)) {
			xpi[xdep = l] = c;
			return;
		}
		if (!k)
			REFUSE(EIO);
		xpi[l] = c = c == 0xffff ? 0 : c;
		if (g16(n + 20 + 12 * c))
			far();
		xpb[++l] = g32(n + 16 + 12 * c);
	}
}

/* Level l's node took a key smaller than its first: so do those above. */
static void xlow(struct ino *ip, u16 l, u32 key)
{
	u8 *e;
	while (l--) {
		e = xnode(ip, l) + 12 + 12 * xpi[l];
		if (g32(e) <= key)
			return;
		p32(e, key);
		xput(ip, l);
		if (xpi[l])
			return;
	}
}

/* Put entry ent (12 bytes) in the node at level l of the path, in order.
 * A full root moves down into a block of its own, the tree a level deeper;
 * a full block is split, the new one entered in the level above. */
static void xadd(struct ino *ip, u16 l, const u8 *ent)
{
	u8 *n, *q, *t, up[12];
	u16 k, m, pos, tp, tk;
	u32 key = g32(ent), nb;
	n = xnode(ip, l);
	k = g16(n + 2);
	for (pos = 0; pos < k && g32(n + 12 + 12 * pos) < key; pos++)
		;
	if (k < g16(n + 4)) {
		memmove(n + 24 + 12 * pos, n + 12 + 12 * pos, 12 * (k - pos));
		memcpy(n + 12 + 12 * pos, ent, 12);
		p16(n + 2, k + 1);
		xput(ip, l);
		if (!pos)
			xlow(ip, l, key);
		return;
	}
	nb = newblk(ip, 0);
	q = slot(nb, 0);
	if (!l) {
		memcpy(q, ip->ib, 12 + 12 * k);
		p16(q + 4, (bs - 12) / 12);
		xsumb(ip, q);
		bput(q);
		n = ip->ib;
		p16(n + 2, 1);
		p16(n + 6, g16(n + 6) + 1);
		memset(n + 12, 0, 48);
		p32(n + 12, g32(q + 12) < key ? g32(q + 12) : key);
		p32(n + 16, nb);
		xfind(ip, key);
		xadd(ip, 1, ent);
		return;
	}
	n = block(xpb[l]);
	m = pos == k ? k : k / 2;	/* added at the end: a new block for what follows */
	memcpy(q, n, 12);
	memcpy(q + 12, n + 12 + 12 * m, 12 * (k - m));
	p16(q + 2, k - m);
	p16(n + 2, m);
	t = pos >= m ? q : n;
	tp = pos >= m ? pos - m : pos;
	tk = g16(t + 2);
	memmove(t + 24 + 12 * tp, t + 12 + 12 * tp, 12 * (tk - tp));
	memcpy(t + 12 + 12 * tp, ent, 12);
	p16(t + 2, tk + 1);
	memset(up, 0, 12);
	p32(up, g32(q + 12));
	p32(up + 4, nb);
	xsumb(ip, n);
	bput(n);
	xsumb(ip, q);
	bput(q);
	if (t == n && !tp)
		xlow(ip, l, key);
	xadd(ip, l - 1, up);
}

/* As bmapw, for an extent tree: a block in an extent; else a new one, the
 * extent before it made longer if it lies just after that, or a new extent.
 * A block of an unwritten extent (fallocate's) is split out of it, written,
 * the rest of it left unwritten, as Linux does. */
static u32 xbmapw(struct ino *ip, u32 lb, u8 *fresh)
{
	u8 *e, ent[12];
	u32 s = 0, p = 0, b, i, goal = fdb + (ip->e - 1) / ipg * bpg;
	u16 len = 0, un = 0, have = 0;
	xfind(ip, lb);
	*fresh = 1;
	if (xpi[xdep] != 0xffff) {
		e = xnode(ip, xdep) + 12 + 12 * xpi[xdep];
		s = g32(e);
		len = g16(e + 4);
		if ((un = len > 32768))
			len -= 32768;
		if (g16(e + 6))
			far();
		p = g32(e + 8);
		have = 1;
		if (lb - s < len) {
			if (!un) {
				*fresh = 0;
				return p + (lb - s);
			}
			b = p + (lb - s);
			e = xnode(ip, xdep) + 12 + 12 * xpi[xdep];
			p16(e + 4, lb > s ? (u16)(lb - s) + 32768u : 1);
			xput(ip, xdep);
			memset(ent, 0, 12);
			if (lb > s) {
				xfind(ip, lb);
				p32(ent, lb);
				p16(ent + 4, 1);
				p32(ent + 8, b);
				xadd(ip, xdep, ent);
			}
			if ((i = s + len - lb - 1)) {
				xfind(ip, lb + 1);
				p32(ent, lb + 1);
				p16(ent + 4, (u16)i + 32768u);
				p32(ent + 8, b + 1);
				xadd(ip, xdep, ent);
			}
			ip->xn = 0;
			return b;
		}
		goal = p + (lb - s);
	}
	b = balloc(goal);
	ip->nblk += bs >> 9;
	if (have && !un && lb == s + len && b == p + len && len < 32768) {
		e = xnode(ip, xdep) + 12 + 12 * xpi[xdep];
		p16(e + 4, len + 1);
		xput(ip, xdep);
	} else {
		memset(ent, 0, 12);
		p32(ent, lb);
		p16(ent + 4, 1);
		p32(ent + 8, b);
		xadd(ip, xdep, ent);
	}
	ip->xn = 0;
	return b;
}

/* Free what of the tree below node nb (0: the root) holds file blocks from
 * keep on: entries go from the end; the node's entries left. */
static u16 xcut(struct ino *ip, u32 nb, u32 keep)
{
	u8 *n, *e;
	u16 k, len, un, left;
	u32 s, p, c, j;
	for (;;) {
		n = nb ? block(nb) : ip->ib;
		if (g16(n) != X_MAGIC)
			REFUSE(EIO);
		if (!(k = g16(n + 2)))
			return 0;
		e = n + 12 + 12 * (k - 1);
		s = g32(e);
		if (!g16(n + 6)) {
			len = g16(e + 4);
			un = len > 32768 ? 32768 : 0;
			len -= un;
			p = g32(e + 8);
			if (s + len <= keep)
				return k;
			j = s >= keep ? 0 : keep - s;	/* blocks kept */
			if (j)
				p16(e + 4, j + un);
			else
				p16(n + 2, --k);
			if (nb) {
				xsumb(ip, n);
				bput(n);
			}
			for (c = j; c < len; c++) {
				bfree(p + c);
				ip->nblk -= bs >> 9;
			}
			if (j)
				return k;
		} else {
			c = g32(e + 4);
			if (g16(e + 8))
				far();
			if (!(left = xcut(ip, c, keep))) {
				bfree(c);
				ip->nblk -= bs >> 9;
				n = nb ? block(nb) : ip->ib;
				p16(n + 2, --k);
				if (nb) {
					xsumb(ip, n);
					bput(n);
				}
			}
			if (s < keep)
				return k;
		}
	}
}

/* Where file block lb is found: the depth of indirection (0-3), the i_block
 * entry it starts from, and the index at each level after. */
static int path(u32 lb, u16 *top, u16 idx[3])
{
	u8 sh = lbs - 2;
	u32 m = ((u32)1 << sh) - 1;
	if (lb < 12) {
		*top = lb;
		return 0;
	}
	lb -= 12;
	if (lb <= m) {
		*top = 12, idx[0] = lb;
		return 1;
	}
	lb -= m + 1;
	if (lb < (u32)1 << 2 * sh) {
		*top = 13, idx[0] = lb >> sh, idx[1] = lb & m;
		return 2;
	}
	lb -= (u32)1 << 2 * sh;
	*top = 14, idx[0] = lb >> 2 * sh, idx[1] = lb >> sh & m, idx[2] = lb & m;
	return 3;
}

/* The disk block of a file's block lb; 0 for a hole. */
static u32 bmap(struct ino *ip, u32 lb)
{
	u16 top, idx[3];
	u32 b;
	int n, i;
	if (ip->flags & F_EXTENTS)
		return xmap(ip, lb);
	n = path(lb, &top, idx);
	b = g32(ip->ib + 4 * top);
	for (i = 0; i < n; i++)
		b = ind(b, idx[i]);
	return b;
}

/* A new block for a file: counted in it; an indirect one is written now. */
static u32 lastb, laste;	/* the block last made, for inode laste */

/* After the file's last block if it has just had one, so that what is
 * written in order is in order, and the bitmap is not searched from its
 * group's start again for each (a third of the time of writing ext3). */
static u32 newblk(struct ino *ip, int indirect)
{
	u32 b = balloc(laste == ip->e && lastb ? lastb + 1 : fdb + (ip->e - 1) / ipg * bpg);
	lastb = b;
	laste = ip->e;
	if (indirect)
		bput(slot(b, 0));
	ip->nblk += bs >> 9;
	return b;
}

/* As bmap, making the block (zeros, in the cache only) and the indirect
 * blocks to it if there are none.  The inode is to be written after. */
static u32 bmapw(struct ino *ip, u32 lb, u8 *fresh)
{
	u16 top, idx[3];
	u32 b, c;
	u8 *p;
	int n, i;
	if (ip->flags & F_EXTENTS)
		return xbmapw(ip, lb, fresh);
	n = path(lb, &top, idx);
	*fresh = 0;
	if (!(b = g32(ip->ib + 4 * top))) {
		b = newblk(ip, n > 0);
		p32(ip->ib + 4 * top, b);
		*fresh = !n;
	}
	for (i = 0; i < n; i++) {
		if (!(c = g32(block(b) + 4 * idx[i]))) {
			c = newblk(ip, i < n - 1);
			p = block(b) + 4 * idx[i];
			p32(p, c);
			bput(p);
			*fresh = i == n - 1;
		}
		b = c;
	}
	return b;
}

/* Free what of the tree under b (depth level, from file block base) holds
 * file blocks keep on; 1 if b itself went. */
static int ftree(struct ino *ip, u32 b, int level, u32 base, u32 keep)
{
	u32 span, i, c, ppb = (u32)bs >> 2;
	u8 *p;
	if (level) {
		span = (u32)1 << (lbs - 2) * (level - 1);
		for (i = 0; i < ppb; i++) {
			if (!(c = g32(block(b) + 4 * i)) || base + (i + 1) * span <= keep)
				continue;
			if (ftree(ip, c, level - 1, base + i * span, keep) && base < keep) {
				p = block(b) + 4 * i;
				p32(p, 0);
				bput(p);
			}
		}
	}
	if (base < keep)
		return 0;
	bfree(b);
	ip->nblk -= bs >> 9;
	return 1;
}

/* Cut a file down to size bytes. */
static void trunc(struct ino *ip, u32 size)
{
	u32 keep = (size + bs - 1) >> lbs, base = 12, span = (u32)bs >> 2, b;
	u16 i, w = (u16)size & (bs - 1);
	u8 *p;
	ip->xn = 0;
	if (ip->flags & F_EXTENTS) {
		if (!xcut(ip, 0, keep))
			p16(ip->ib + 6, 0);	/* none left: the root a leaf again */
		ip->xn = 0;
		if (w && (b = bmap(ip, size >> lbs))) {
			p = block(b);
			memset(p + w, 0, bs - w);
			fput(p);
		}
	} else if (!fastlink(ip)) {
		for (i = 0; i < 15; i++) {
			if (!(b = g32(ip->ib + 4 * i)))
				;
			else if (i < 12 ? i >= keep && (bfree(b), ip->nblk -= bs >> 9, 1) :
				 ftree(ip, b, i - 11, base, keep))
				p32(ip->ib + 4 * i, 0);
			if (i >= 12) {
				base += span;
				span <<= lbs - 2;
			}
		}
		if (w && (b = bmap(ip, size >> lbs))) {	/* what follows the end reads as 0s */
			p = block(b);
			memset(p + w, 0, bs - w);
			fput(p);
		}
	}
	ip->size = size;
	ip->xn = 0;
}

/* The last link has gone: its blocks, its attribute block and itself. */
static void destroy(struct ino *ip)
{
	u8 *p, t[8];
	trunc(ip, 0);
	if (ip->acl) {
		p = block(ip->acl);
		if (g32(p) == XATTR_MAGIC && g32(p + 4) > 1) {
			p32(p + 4, g32(p + 4) - 1);
			if (csum == 2) {	/* from the block's number, 64 bits */
				memset(t, 0, 8);
				p32(t, ip->acl);
				p32(p + 0x10, 0);
				p32(p + 0x10, crc32c(crc32c(seed, t, 8), p, bs));
			}
			bput(p);
		} else {
			bfree(ip->acl);
			ip->nblk -= bs >> 9;
		}
		ip->acl = 0;
	}
	ifree(ip);
}

/* ---- directories ---- */

static u16 mode(struct ino *ip)
{
	u16 t = ip->mode & 0xf000;
	return t == 0x4000 ? S_IFDIR | (ip->mode & 0777) :
	       t == 0xa000 ? S_IFREG | 0444 : S_IFREG | (ip->mode & 01777);
}

/* The entry of directory dp at byte *pos (moved on past it), in the cache,
 * and its disk block; 0 at the end. */
static u8 *dent(struct ino *dp, u32 *pos, u32 *blk)
{
	u8 *p;
	u16 o, len;
	while (*pos < dp->size) {
		o = (u16)*pos & (bs - 1);
		if (!(*blk = bmap(dp, *pos >> lbs))) {	/* a hole: none here */
			*pos = (*pos | (bs - 1)) + 1;
			continue;
		}
		p = block(*blk) + o;
		len = g16(p + 4);
		if (len < 8 || len & 3 || o + len > bs || (u16)p[6] + 8 > len) {
			say("bad directory entry, inode %ld", (long)dp->e);
			REFUSE(EIO);
		}
		*pos += len;
		return p;
	}
	return 0;
}

/* The next entry of directory dp from byte *pos on that is shown: its
 * handle (and its name, with a 0), or 0 at the end. */
static u16 dnext(struct ino *dp, u32 *pos, char *name)
{
	u8 *p;
	u32 e, b;
	u16 h;
	while ((p = dent(dp, pos, &b))) {
		e = g32(p);
		if (!e || e > ninodes || (incompat & I_FILETYPE && p[7] > 2 && p[7] != 7))
			continue;
		memcpy(name, p + 8, p[6]);	/* before handle(): p may go */
		name[p[6]] = 0;
		if (!(h = handle(e)))
			continue;
		return h;
	}
	return 0;
}

/* Where a listing left off, to go on from there. */
static u32 ldir, loff, lpos;

/* The inode of name in dp; 0 if none.  *at: where its entry starts,
 * *prev: the one before it in its block, or ~0. */
static u32 dfind(struct ino *dp, const char *name, u32 *at, u32 *prev)
{
	u32 pos = 0, here, b, last = ~0UL;
	u16 n = strlen(name);
	u8 *p;
	for (;;) {
		here = pos;
		if (!(p = dent(dp, &pos, &b)))
			return 0;
		if (!(here & (bs - 1)))
			last = ~0UL;
		if (g32(p) && p[6] == n && !memcmp(p + 8, name, n)) {
			*at = here, *prev = last;
			return g32(p);
		}
		last = here;
	}
}

static u8 *dat(struct ino *dp, u32 pos) { return block(bmap(dp, pos >> lbs)) + ((u16)pos & (bs - 1)); }

/* Write an entry for inode e, of type t (an ext file type), at q. */
static void dset(u8 *q, u32 e, const char *name, u16 n, u16 rec, int t)
{
	p32(q, e);
	p16(q + 4, rec);
	q[6] = n;
	q[7] = incompat & I_FILETYPE ? t : 0;
	memcpy(q + 8, name, n);
}

/* metadata_csum: a directory block ends in a 12-byte entry holding its
 * checksum, which nothing is to be put in. */
static int istail(const u8 *p) { return !g32(p) && g16(p + 4) == 12 && !p[6] && p[7] == 0xde; }
static u16 dend(void) { return csum == 2 ? bs - 12 : bs; }	/* where a block's entries end */

static void dtail(u8 *blk)
{
	memset(blk + bs - 12, 0, 12);
	p16(blk + bs - 8, 12);
	blk[bs - 5] = 0xde;
}

/* Write directory dp's block that p points into, its checksum made. */
static void dput(struct ino *dp, u8 *p)
{
	u8 *blk = pool + ((u16)(p - pool) & ~(bs - 1));
	if (csum == 2 && istail(blk + bs - 12))
		p32(blk + bs - 4, crc32c(iseed(dp), blk, bs - 12));
	bput(blk);
}

/* A directory's htree index (F_INDEX) no longer says where all are once a
 * name is put where it does not hash to: it is let go, and its blocks are
 * then plain ones.  Without checksums they read as such already; with them,
 * each needs its tail. */
static void unindex(struct ino *dp)
{
	u32 b, c;
	u16 i, k;
	u8 *p;
	if (csum == 2) {
		p = block(b = bmap(dp, 0));
		if (p[29] != 8 || p[30] > 1)
			REFUSE(EROFS);	/* not an index this knows, or three levels */
		k = p[30] ? g16(p + 34) : 0;
		for (i = 0; i < k; i++) {	/* the index's own blocks below the root */
			c = g32(block(b) + 36 + 8 * i);
			p = block(bmap(dp, c));
			if (!g32(p) && g16(p + 4) == bs) {
				p16(p + 4, bs - 12);
				dtail(p);
				dput(dp, p);
			}
		}
		p = block(b);
		if (g16(p + 16) == bs - 12) {	/* .., over the root's index */
			p16(p + 16, bs - 24);
			dtail(p);
			dput(dp, p);
		}
	}
	dp->flags &= ~F_INDEX;
}

/* Name inode e (type t) in directory dp. */
static void dlink(struct ino *dp, const char *name, u32 e, int t)
{
	u16 n = strlen(name), need = (8 + n + 3) & ~3, used, len;
	u32 pos = 0, b;
	u8 *p, fresh;
	if (dp->flags & F_INDEX)
		unindex(dp);
	while ((p = dent(dp, &pos, &b))) {
		len = g16(p + 4);
		used = g32(p) ? (8 + p[6] + 3) & ~3 : 0;
		if (len - used < need || istail(p))
			continue;
		if (used)
			p16(p + 4, used);
		dset(p + used, e, name, n, len - used, t);
		dput(dp, p);
		goto done;
	}
	b = bmapw(dp, dp->size >> lbs, &fresh);	/* a new block at the end */
	p = slot(b, 0);
	dset(p, e, name, n, dend(), t);
	if (csum == 2)
		dtail(p);
	dput(dp, p);
	dp->size += bs;
done:
	dp->mtime = time(0);
	iput(dp);
	ldir = 0;
}

/* Is directory dp empty but for . and ..? */
static int dempty(struct ino *dp)
{
	u32 pos = 0, b;
	u8 *p;
	while ((p = dent(dp, &pos, &b)))
		if (g32(p) && !(p[6] == 1 && p[8] == '.') && !(p[6] == 2 && p[8] == '.' && p[9] == '.'))
			return 0;
	return 1;
}

/* ---- requests ---- */

static u8 buf[sizeof(struct rfsmsg) + RFSMAX];
static u8 rep[sizeof(struct rfsmsg) + RFSMAX];

static void attrs(struct ino *ip, struct rfsmsg *r)
{
	r->mode = mode(ip);
	r->uid = ip->uid;
	r->gid = ip->gid;
	r->nlink = ip->nlink;
	r->size = ip->size;
	r->mtime = ip->mtime;
}

/* An inode to change: there, and not one removed while the kernel held it. */
static struct ino *mine(u16 h)
{
	struct ino *ip;
	if (!rw)
		REFUSE(EROFS);
	ip = iget(inum(h));
	if (!ip->nlink && ip->dtime)
		REFUSE(ENOENT);
	return ip;
}

static struct ino *dir(u16 h, int write)
{
	struct ino *ip = write ? mine(h) : iget(inum(h));
	if ((ip->mode & 0xf000) != 0x4000)
		REFUSE(ENOTDIR);
	return ip;
}

static int writes(struct rfsmsg *q, struct rfsmsg *r, u8 *data)
{
	struct ino *ip = mine(q->ino);
	u32 at = q->off, b;
	u16 o, c, w;
	u8 *p, fresh;
	if ((ip->mode & 0xf000) != 0x8000)
		REFUSE((ip->mode & 0xf000) == 0x4000 ? EISDIR : EPERM);
	if (ip->big || ip->flags & F_HUGE)
		REFUSE(EFBIG);
	for (o = 0; o < q->n; o += c, at += c) {
		w = (u16)at & (bs - 1);
		c = bs - w < q->n - o ? bs - w : q->n - o;
		b = bmapw(ip, at >> lbs, &fresh);
		p = fresh || c == bs ? slot(b, 0) : block(b);
		memcpy(p + w, data + o, c);
		fput(p);
	}
	if (at > ip->size)
		ip->size = at;
	ip->mtime = time(0);
	iput(ip);
	r->n = q->n;
	r->size = ip->size;
	return 0;
}

static int setattr(struct rfsmsg *q)
{
	struct ino *ip = mine(q->ino);
	u16 m;
	if (!ip->nlink && !q->nlink) {	/* made, never named: a create that failed */
		ifree(ip);
		return 0;
	}
	m = ip->mode & 0xf000 ? ip->mode & 0xf000 : (q->mode & S_IFMT) == S_IFDIR ? 0x4000 : 0x8000;
	m |= q->mode & 07777;
	if ((ip->mode & 0xf000) == 0x8000 && q->size != ip->size) {
		if (ip->big || ip->flags & F_HUGE)
			REFUSE(EFBIG);
		if (q->size < ip->size)
			trunc(ip, q->size);
		else
			ip->size = q->size;
	} else if (m == ip->mode && q->uid == ip->uid && q->gid == ip->gid && q->mtime == ip->mtime)
		return 0;
	ip->mode = m;
	ip->uid = q->uid;
	ip->gid = q->gid;
	ip->mtime = q->mtime;
	iput(ip);
	return 0;
}

/* LINK: a new file or directory (made by ALLOC, no links yet), or another
 * name for a file. */
static int rlink(struct rfsmsg *q, const char *nm)
{
	struct ino *dp = dir(q->ino, 1), *ip;
	u32 e, at, prev, pe = dp->e;
	u8 *p, fresh;
	int t;
	if (!*nm || strchr(nm, '/'))
		REFUSE(EINVAL);
	if (dfind(dp, nm, &at, &prev))
		REFUSE(EEXIST);
	ip = mine((u16)q->off);
	e = ip->e;
	if (!ip->nlink) {
		if ((q->mode & S_IFMT) != S_IFDIR && (q->mode & S_IFMT) != S_IFREG)
			REFUSE(EPERM);		/* no devices here */
		t = (q->mode & S_IFMT) == S_IFDIR ? 2 : 1;
		ip->mode = (t == 2 ? 0x4000 : 0x8000) | (q->mode & 07777);
		ip->nlink = 1;
		if (incompat & I_EXTENTS)
			xinit(ip);
		if (t == 2) {			/* its . and .. */
			ip->nlink = 2;
			p = slot(bmapw(ip, 0, &fresh), 0);
			dset(p, e, ".", 1, 12, 2);
			dset(p + 12, pe, "..", 2, dend() - 12, 2);
			if (csum == 2)
				dtail(p);
			dput(ip, p);
			ip->size = bs;
			count((e - 1) / ipg, 16, 0, 1);
		}
		iput(ip);
		if (t == 2 && (dp = iget(pe))->nlink < 65000) {
			dp->nlink++;
			iput(dp);
		}
	} else {
		if ((ip->mode & 0xf000) == 0x4000 || ip->nlink >= 65000)
			REFUSE(EPERM);
		t = (ip->mode & 0xf000) == 0xa000 ? 7 : 1;
		ip->nlink++;
		iput(ip);
	}
	dlink(iget(pe), nm, e, t);
	return 0;
}

static int runlink(struct rfsmsg *q, const char *nm)
{
	struct ino *dp = dir(q->ino, 1), *ip;
	u32 e, at, prev, pe = dp->e;
	u8 *p;
	if (!(e = dfind(dp, nm, &at, &prev)))
		REFUSE(ENOENT);
	ip = iget(e);
	if ((ip->mode & 0xf000) == 0x4000) {
		if ((q->mode & S_IFMT) != S_IFDIR)
			REFUSE(EISDIR);
		if (!dempty(ip))
			REFUSE(ENOTEMPTY);
	} else if ((q->mode & S_IFMT) == S_IFDIR)
		REFUSE(ENOTDIR);
	dp = iget(pe);
	if (prev != ~0UL) {		/* the one before takes its room */
		p = dat(dp, prev);
		p16(p + 4, g16(p + 4) + g16(dat(dp, at) + 4));
		p = dat(dp, prev);
	} else {
		p = dat(dp, at);
		p32(p, 0);
	}
	dput(dp, p);
	if ((ip = iget(e))->mode >> 12 == 4) {
		if ((dp = iget(pe))->nlink > 2)
			dp->nlink--;
		dp->mtime = time(0);
		iput(dp);
		destroy(iget(e));
	} else {
		(dp = iget(pe))->mtime = time(0);
		iput(dp);
		if (!--(ip = iget(e))->nlink)
			destroy(ip);
		else
			iput(ip);
	}
	ldir = 0;
	return 0;
}

/* One entry of a listing (see readdir), at p; its length. */
static u16 lent(u8 *p, u16 h, const char *name)
{
	u16 n = strlen(name);
	p16(p, h);
	p[2] = n;
	memcpy(p + 3, name, n);
	return (3 + n + 1) & ~1;
}
#define LHEAD 16		/* the listing's first: a struct dirent, inode 0, "\377L" */

/* Answer q, with nd bytes of data after it, into r, with data after it;
 * the length of the data. */
static int answer(struct rfsmsg *q, u16 nd, struct rfsmsg *r, u8 *rd)
{
	struct ino *ip;
	static char nm[NAME_MAX + 1], s[NAME_MAX + 1];
	u32 pos, at, e, was;
	u16 h, k, o, c;
	if (q->op != RFS_WRITE && nd && nd <= NAME_MAX) {	/* the whole name */
		memcpy(nm, q + 1, nd);
		nm[nd] = 0;
	} else {
		memcpy(nm, q->name, DIRSIZ);
		nm[DIRSIZ] = 0;
	}
	switch (q->op) {
	case RFS_GETATTR:
		attrs(iget(inum(q->ino)), r);
		return 0;
	case RFS_LOOKUP:
		ip = dir(q->ino, 0);
		pos = 0;
		while ((h = dnext(ip, &pos, s)))
			if (!strcmp(s, nm)) {
				r->ino = h;
				return 0;
			}
		REFUSE(ENOENT);
		return 0;
	case RFS_READ:
		e = inum(q->ino);
		ip = iget(e);
		if ((ip->mode & 0xf000) == 0x4000) {	/* a listing, the long form */
			k = 0;
			pos = 0;
			if (!q->off) {
				if (q->n < LHEAD)
					REFUSE(EINVAL);
				memset(rd, 0, LHEAD);
				rd[2] = 0377, rd[3] = 'L';
				k = at = LHEAD;
			} else if (ldir == e && loff == q->off)
				pos = lpos, at = q->off;
			else
				for (at = LHEAD; at < q->off && (h = dnext(ip, &pos, s)); at += (3 + strlen(s) + 1) & ~1)
					;
			for (;;) {
				was = pos;
				if (!(h = dnext(iget(e), &pos, s)))
					break;
				if (k + ((3 + strlen(s) + 1) & ~1) > q->n) {
					pos = was;	/* the next time */
					break;
				}
				k += lent(rd + k, h, s);
			}
			ldir = e, loff = q->off + k, lpos = pos;
			r->n = k;
			r->size = iget(e)->size;
			return k;
		}
		r->size = ip->size;
		if (q->off >= ip->size) {
			r->n = 0;
			return 0;
		}
		k = ip->size - q->off < q->n ? (u16)(ip->size - q->off) : q->n;
		if (fastlink(ip)) {
			memcpy(rd, ip->ib + (u16)q->off, k);
			r->n = k;
			return k;
		}
		for (at = q->off, o = 0; o < k; o += c, at += c) {
			u16 w = (u16)at & (bs - 1);
			c = bs - w < k - o ? bs - w : k - o;
			if ((e = bmap(ip, at >> lbs)))
				memcpy(rd + o, block(e) + w, c);
			else
				memset(rd + o, 0, c);
		}
		r->n = k;
		return k;
	case RFS_WRITE:
		return writes(q, r, (u8 *)(q + 1));
	case RFS_SETATTR:
		return setattr(q);
	case RFS_ALLOC:
		if (!rw)
			REFUSE(EROFS);
		if (!(r->ino = handle(e = ialloc()))) {
			ifree(iget(e));
			REFUSE(ENFILE);
		}
		return 0;
	case RFS_LINK:
		return rlink(q, nm);
	case RFS_UNLINK:
		return runlink(q, nm);
	case RFS_RELEASE:
		return 0;
	}
	REFUSE(EINVAL);
	return 0;
}

/* The checksums of the group descriptors and bitmaps a request changed, and
 * the superblock, made and written at its end.  Not after each of a run of
 * WRITEs, though: with metadata_csum that is a bitmap's and a superblock's
 * crc32c (2 KB of 1 KB blocks) at every block, more than half of the time
 * of writing.  Then they wait until another request, or a second with none
 * (an alarm breaks the wait for one), so a file copied in is done once. */
static u8 late;
static volatile u8 rang;

static void ding(int s)
{
	(void)s;
	rang = 1;
	signal(SIGALRM, ding);
}

static void later(void)
{
	if (!late) {
		late = 1;
		rang = 0;
		alarm(1);
	}
}

/* What waits, written; with a journal, committed. */
static void meta(void)
{
	if (late) {
		alarm(0);
		late = 0;
	}
	rang = 0;
	if (jon) {
		if (setjmp(failed))
			incommit = 0;
		else
			commit(1);
		return;
	}
	if (ngd && !setjmp(failed))
		gflush();
	if (sbdirty && !setjmp(failed))
		sbput();
}

static void serve(void)
{
	struct rfsmsg *q = (struct rfsmsg *)buf, *r = (struct rfsmsg *)rep;
	static int k, n;
	signal(SIGALRM, ding);
	for (;;) {
		if (rang && late)
			meta();		/* a second since */
		if ((n = read(ch, buf, sizeof buf)) < 0 && errno == EINTR)
			continue;	/* the alarm, with nothing asked */
		if (n < (int)sizeof *q)
			return;		/* unmounted */
		if (trace)
			fprintf(stderr, "request %d on %u, %.*s\n", q->op, q->ino,
				q->op == RFS_WRITE ? 0 : n - (int)sizeof *q, (char *)(q + 1));
		*r = *q;
		r->err = r->n = 0;
		if (setjmp(failed)) {
			r->err = failerr;
			r->n = 0;
			k = 0;
			incommit = 0;
			if (trace)
				fprintf(stderr, "request %d on %u: error %d\n", q->op, q->ino, failerr);
		} else
			k = answer(q, n - sizeof *q, r, rep + sizeof *r);
		if (jon) {		/* a transaction: committed in a second, or now if the cache is nearly all of it */
			if (ndirty >= nslot - 2)
				meta();
			else if (ndirty || ngd || sbdirty)
				later();
		} else if (q->op == RFS_WRITE && !r->err && (ngd || sbdirty))
			later();
		else
			meta();
		write(ch, rep, sizeof *r + k);
	}
}

/* ---- the journal (jbd2), replayed at mount ----
 *
 * The journal is a file (s_journal_inum), its blocks a ring from s_first to
 * s_maxlen; its own superblock is the first, and everything in it is big-
 * endian.  From s_start, with s_sequence: a descriptor block lists the
 * filesystem blocks whose new contents follow it, one per tag; a commit
 * block ends a transaction; a revoke block says that earlier copies of the
 * blocks it lists are not to be written.  Three passes, as Linux's: find
 * the last transaction with its commit, gather the revokes, write the
 * blocks.  Checksums in the journal are not checked; the ones written are
 * made right. */

#define J_MAGIC 0xc03b3998UL
#define JF_64BIT 0x2
#define JF_CSUM2 0x8
#define JF_CSUM3 0x10
#define JF_KNOWN 0x1f		/* revoke, 64bit, async commit, checksums v2 and v3 */
#define T_ESCAPE 1		/* tag flags */
#define T_SAMEUUID 2
#define T_LAST 8
#define NREV 512

static const char *super(void);
static u8 jsb[1024];
static u32 jino, jfirst, jlen, jfeat, jseq, jend, jstart, jcount;
static u16 nrev;
/* Replay's, in the cache's top 8 KB: it is not used for the cache until the
 * filesystem is mounted (nslot). */
#define rblk ((u32 *)(pool + MOUNTPOOL))
#define rseq (rblk + NREV)
#define jd (pool + MOUNTPOOL + 4096)

static u32 b32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void pb32(u8 *p, u32 v) { p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v; }

/* Block n of the journal, into b. */
static void jread(u32 n, u8 *b)
{
	u32 d = bmap(iget(jino), n);
	if (!d || rdat(d, 0, b, bs) < 0)
		REFUSE(EIO);
}
static u32 jnext(u32 n) { return n + 1 >= jlen ? jfirst : n + 1; }

static int revoked(u32 b, u32 seq)
{
	u16 i;
	for (i = 0; i < nrev; i++)
		if (rblk[i] == b && (long)(rseq[i] - seq) >= 0)
			return 1;
	return 0;
}

static void revoke(u32 b, u32 seq)
{
	u16 i;
	for (i = 0; i < nrev && rblk[i] != b; i++)
		;
	if (i == nrev) {
		if (nrev == NREV)
			REFUSE(ENOSPC);
		rblk[nrev++] = b;
	} else if ((long)(seq - rseq[i]) <= 0)
		return;
	rseq[i] = seq;
}

/* Pass 0 finds jend, the first transaction not complete; 1 gathers the
 * revokes; 2 writes the blocks. */
static void jpass(int pass)
{
	u32 n = jstart, seq = jseq, b, fl, k, walked = 0;
	u16 tsz = jfeat & JF_CSUM3 ? 16 : (jfeat & JF_64BIT ? 12 : 8) + (jfeat & JF_CSUM2 ? 2 : 0);
	u16 end = bs - (jfeat & (JF_CSUM2 | JF_CSUM3) ? 4 : 0), off;
	u8 *t;
	for (;;) {
		if (pass && seq == jend)
			return;
		if (walked++ > jlen)		/* round and round: damaged */
			REFUSE(EIO);
		jread(n, jd);
		if (b32(jd) != J_MAGIC || b32(jd + 8) != seq) {
			if (pass)
				REFUSE(EIO);	/* it was there in pass 0 */
			jend = seq;
			return;
		}
		n = jnext(n);
		switch (b32(jd + 4)) {
		case 1:				/* descriptor: its blocks follow it */
			for (off = 12; off + tsz <= end;) {
				t = jd + off;
				b = b32(t);
				fl = jfeat & JF_CSUM3 ? b32(t + 4) : (u32)(t[6] << 8 | t[7]);
				if (jfeat & JF_64BIT && b32(t + 8))
					far();
				off += tsz + (fl & T_SAMEUUID ? 0 : 16);
				if (pass == 2 && !revoked(b, seq)) {
					if (b >= nblocks)
						REFUSE(EIO);
					jread(n, jb);
					if (fl & T_ESCAPE)	/* its first word was the magic number */
						pb32(jb, J_MAGIC);
					wrat(b, 0, jb, bs);
					jcount++;
				}
				n = jnext(n);
				walked++;
				if (fl & T_LAST)
					break;
			}
			break;
		case 2:				/* commit */
			seq++;
			break;
		case 5:				/* revoke */
			if (pass == 1) {
				k = b32(jd + 12);
				if (k > end)
					k = end;
				for (off = 16; off + (jfeat & JF_64BIT ? 8 : 4) <= k; off += 4) {
					if (jfeat & JF_64BIT) {
						if (b32(jd + off))
							far();
						off += 4;
					}
					revoke(b32(jd + off), seq);
				}
			}
			break;
		default:			/* not a transaction's: the end */
			if (pass)
				REFUSE(EIO);
			jend = seq;
			return;
		}
	}
}

/* Replay the journal: 0, or why it cannot be.  The filesystem is then
 * read again, its superblock perhaps among what was written. */
static const char *replay(void)
{
	u16 i;
	if (setjmp(failed))
		return failerr == ENOSPC ? "too many blocks revoked" : "it cannot be read, or is damaged";
	if (!(g32(sb + 92) & 4) || !(jino = g32(sb + 0xe0)) || jino > ninodes)
		return "it has no journal of its own";
	jread(0, jsb);
	if (b32(jsb) != J_MAGIC || (b32(jsb + 4) != 3 && b32(jsb + 4) != 4) || b32(jsb + 12) != bs)
		return "its journal's superblock is damaged";
	jlen = b32(jsb + 16);
	jfirst = b32(jsb + 20);
	jseq = b32(jsb + 24);
	jstart = b32(jsb + 28);
	jfeat = b32(jsb + 4) == 4 ? b32(jsb + 40) : 0;
	if (jfeat & ~JF_KNOWN)
		return "its journal has features this does not know (fast commits)";
	if (!jfirst || jfirst >= jlen || (jstart && (jstart < jfirst || jstart >= jlen)))
		return "its journal's superblock is damaged";
	jend = jseq;
	if (jstart) {
		jpass(0);
		jpass(1);
		jpass(2);
	}
	say("journal: transactions %ld", (long)jseq);
	say("  to %ld replayed", (long)jend - 1);
	pb32(jsb + 28, 0);		/* empty */
	pb32(jsb + 24, jend);		/* and on from there */
	if (jfeat & (JF_CSUM2 | JF_CSUM3)) {
		pb32(jsb + 0xfc, 0);
		pb32(jsb + 0xfc, crc32c(0xffffffffUL, jsb, sizeof jsb));
	}
	wrat(bmap(iget(jino), 0), 0, jsb, sizeof jsb);
	if (rdat(0, 1024, sb, sizeof sb) < 0)
		REFUSE(EIO);
	p32(sb + 96, g32(sb + 96) & ~I_RECOVER);
	sbput();
	for (i = 0; i < POOL / 1024; i++)	/* what was read may have changed */
		cvalid[i] = cdirty[i] = 0;
	for (i = 0; i < NI; i++)
		ic[i].e = 0;
	return super();
}

/* ---- the journal, written ----
 *
 * As Linux's ext3 and ext4 (data=ordered).  What a request changes of the
 * metadata (bitmaps, descriptors, inodes, directories, the extent and
 * indirect blocks, the superblock) stays in the cache, a transaction, until
 * it is committed: after a second with nothing asked, or when the cache
 * fills, or at umount.  Then: a descriptor block naming the blocks and a
 * copy of each, in the journal; sync; a commit block; sync; and only then
 * each block where it belongs.  If the system stops, a replay at the next
 * mount (above; Linux's and e2fsck's too) puts back each transaction
 * committed, and the filesystem is as it was at one of those ends: whole,
 * not half of a change.  A file's data is not journaled, but written first.
 *
 * The journal's blocks are used from its start, and the journal emptied (a
 * checkpoint: sync, its superblock says empty, sync) before they run out;
 * so too before a block in it is freed or written as data, so that a
 * replay never puts an old copy over what that block holds now.  That is
 * instead of revoke records.  Only the first 1024 blocks are used.
 *
 * While mounted, the superblock says needs_recovery, as Linux's does, and
 * not unclean: the journal makes it whole. */

#define NJX 8			/* runs of the journal's blocks */
#define NLG 256			/* blocks in the journal since it was last empty */
static u32 jxl[NJX], jxn[NJX], jxp[NJX], jlim, jhead, jcs;
static u32 lg[NLG];
static u8 lgh[32], njx, jlive, jsum;	/* lgh: a hash of lg; jsum: checksums v2 or v3 */
static u16 nlg;
static u8 jcb[1024];			/* a descriptor or commit block being made */
static const u8 z64[64];

static u32 jmap(u32 n)
{
	u8 k;
	for (k = 0; k < njx; k++)
		if (n - jxl[k] < jxn[k])
			return jxp[k] + (n - jxl[k]);
	REFUSE(EIO);
	return 0;
}

static int logged(u32 b)
{
	u16 i;
	if (!(lgh[(u8)b >> 3] >> ((u8)b & 7) & 1))
		return 0;
	for (i = 0; i < nlg; i++)
		if (lg[i] == b)
			return 1;
	return 0;
}

static void addlg(u32 b)
{
	if (logged(b))
		return;
	lg[nlg++] = b;
	lgh[(u8)b >> 3] |= 1 << ((u8)b & 7);
}

/* The journal's superblock, saying it starts at start (0: empty). */
static void jsbput(u32 start)
{
	pb32(jsb + 28, start);
	pb32(jsb + 24, jseq);
	if (jsum) {
		pb32(jsb + 0xfc, 0);
		pb32(jsb + 0xfc, crc32c(0xffffffffUL, jsb, sizeof jsb));
	}
	wrat(jmap(0), 0, jsb, sizeof jsb);
}

/* Journal block n: jcb, then 0s to the block's end; sum 1, a descriptor's
 * checksum in its last word; 2, a commit block's in h_chksum[0]. */
static void jput(u32 n, u8 sum)
{
	u32 c = 0, d = jmap(n);
	u16 o;
	if (jsum && sum) {
		c = crc32c(jcs, jcb, sizeof jcb);
		for (o = sizeof jcb; o < bs; o += sizeof z64)
			c = crc32c(c, z64, sizeof z64);
		if (sum == 2)
			pb32(jcb + 16, c);
		else if (bs == sizeof jcb)
			pb32(jcb + sizeof jcb - 4, c);
	}
	wrat(d, 0, jcb, sizeof jcb);
	if (bs > sizeof jcb) {
		memset(jcb, 0, sizeof jcb);
		for (o = sizeof jcb; o < bs; o += sizeof jcb) {
			if (o + sizeof jcb == bs && jsum && sum == 1)
				pb32(jcb + sizeof jcb - 4, c);
			wrat(d, o, jcb, sizeof jcb);
		}
	}
}

static void jhdr(u32 type)
{
	memset(jcb, 0, sizeof jcb);
	pb32(jcb, J_MAGIC);
	pb32(jcb + 4, type);
	pb32(jcb + 8, jseq);
}

/* Empty the journal: what it holds is where it belongs by now. */
static void ckpt(void)
{
	if (!jlive)
		return;
	sync();
	jlive = 0;
	nlg = 0;
	memset(lgh, 0, sizeof lgh);
	jhead = jfirst;
	jsbput(0);
	sync();
	say("journal emptied", 0L);
}

/* Commit what is dirty in the cache; full: the group descriptors' checksums
 * and the superblock with it (not when the cache filled: that is in the
 * middle of a change, with no room for them). */
static void commit(int full)
{
	u16 i, k = 0, off = 12, fl;
	u16 tsz = jfeat & JF_CSUM3 ? 16 : (jfeat & JF_64BIT ? 12 : 8) + (jfeat & JF_CSUM2 ? 2 : 0);
	u8 *p, *t = 0, sq[4], w[4];
	u32 at, c;
	if (!jon || incommit)
		return;
	incommit = 1;
	if (full) {
		gflush();
		if (sbdirty) {
			sbsum();
			p = block(bs == 1024 ? 1 : 0);
			memcpy(p + (bs == 1024 ? 0 : 1024), sb, sizeof sb);
			bput(p);
			sbdirty = 0;
		}
	}
	if (!ndirty) {
		incommit = 0;
		return;
	}
	if (jhead + ndirty + 2 > jlim || nlg + ndirty > NLG)
		ckpt();
	if (!jlive)
		jsbput(jhead);
	jhdr(1);
	pb32(sq, jseq);
	at = jhead + 1;
	for (i = 0; i < nslot; i++) {
		if (!cdirty[i])
			continue;
		p = pool + ((u16)i << lbs);
		t = jcb + off;
		fl = k ? T_SAMEUUID : 0;
		memcpy(w, p, 4);
		if (b32(p) == J_MAGIC) {	/* escaped: its first word 0 in the journal */
			fl |= T_ESCAPE;
			memset(p, 0, 4);
		}
		pb32(t, ctag[i]);
		c = jsum ? crc32c(crc32c(jcs, sq, 4), p, bs) : 0;
		if (jfeat & JF_CSUM3) {
			pb32(t + 4, fl);
			pb32(t + 12, c);
		} else {
			t[4] = (u8)(c >> 8), t[5] = (u8)c;
			t[6] = fl >> 8, t[7] = (u8)fl;
		}
		off += tsz;
		if (!k++) {
			memcpy(jcb + off, jsb + 48, 16);	/* the journal's UUID */
			off += 16;
		}
		wrat(jmap(at++), 0, p, bs);
		memcpy(p, w, 4);
	}
	if (jfeat & JF_CSUM3)
		pb32(t + 4, b32(t + 4) | T_LAST);
	else
		t[7] |= T_LAST;
	jput(jhead, 1);
	sync();
	jhdr(2);
	pb32(jcb + 52, time(0));		/* h_commit_sec */
	jput(at, 2);
	sync();
	for (i = 0; i < nslot; i++)
		if (cdirty[i]) {
			wrat(ctag[i], 0, pool + ((u16)i << lbs), bs);
			cdirty[i] = 0;
			addlg(ctag[i]);
		}
	say("transaction %ld committed", (long)jseq);
	say("  of %ld blocks", (long)k);
	ndirty = 0;
	jhead = at + 1;
	jseq++;
	jlive = 1;
	incommit = 0;
}

/* Start writing the journal: 0, or why it cannot be, and the filesystem is
 * then written without it (as by an ext2 driver, as before). */
static const char *jinit(void)
{
	struct ino *ip;
	u32 n, d;
	if (!(g32(sb + 92) & 4))
		return 0;			/* no journal: ext2 */
	if (setjmp(failed))
		return "it cannot be read";
	if (!(jino = g32(sb + 0xe0)) || jino > ninodes)
		return "it is not a file of this filesystem";
	ip = iget(jino);
	if (!(d = bmap(ip, 0)) || rdat(d, 0, jsb, sizeof jsb) < 0)
		REFUSE(EIO);
	if (b32(jsb) != J_MAGIC || (b32(jsb + 4) != 3 && b32(jsb + 4) != 4) || b32(jsb + 12) != bs)
		return "its superblock is damaged";
	jlen = b32(jsb + 16);
	jfirst = b32(jsb + 20);
	jseq = b32(jsb + 24);
	jfeat = b32(jsb + 4) == 4 ? b32(jsb + 40) : 0;
	if (jfeat & ~JF_KNOWN || (b32(jsb + 4) == 4 && b32(jsb + 36) & 1))
		return "it has features this does not write (fast commits, old checksums)";
	if (b32(jsb + 28))
		return "it is not empty";
	jsum = jfeat & (JF_CSUM2 | JF_CSUM3) ? 1 : 0;
	jlim = jlen < jfirst + 1024 ? jlen : jfirst + 1024;
	if (!jfirst || jlim < jfirst + 64)
		return "it is too small";
	for (njx = 0, n = 0; n < jlim; n = n ? n + 1 : jfirst) {
		if (!(d = bmap(ip, n)))
			return "it has holes";
		if (njx && n == jxl[njx - 1] + jxn[njx - 1] && d == jxp[njx - 1] + jxn[njx - 1])
			jxn[njx - 1]++;
		else if (njx == NJX)
			return "it is in too many pieces";
		else {
			jxl[njx] = n, jxp[njx] = d, jxn[njx++] = 1;
		}
	}
	jcs = crc32c(0xffffffffUL, jsb + 48, 16);
	jhead = jfirst;
	return 0;
}

/* Files left on the orphan list: unlinked while open, or cut short, when
 * the system stopped.  Done as Linux does at mount. */
static void orphans(void)
{
	struct ino *ip;
	u32 e;
	u16 n = 0;
	while ((e = g32(sb + 0xe8)) && e <= ninodes && n++ < 1000) {
		ip = iget(e);
		p32(sb + 0xe8, ip->dtime);	/* the next */
		ip->dtime = 0;
		if (!ip->nlink)
			destroy(ip);
		else {
			trunc(ip, ip->size);
			iput(ip);
		}
		gflush();
		sbput();
		say("orphan %ld done", (long)e);
	}
}

/* ---- starting ---- */

/* Read and check the superblock: 0, or why not. */
static const char *super(void)
{
	u32 log, compat;
	if (rdat(0, 1024, sb, sizeof sb) < 0)
		return "cannot read it";
	if (g16(sb + 56) != EXT_MAGIC)
		return "not an ext2, ext3 or ext4 filesystem";
	ninodes = g32(sb);
	nblocks = g32(sb + 4);
	fdb = g32(sb + 20);
	log = g32(sb + 24);
	bpg = g32(sb + 32);
	ipg = g32(sb + 40);
	isz = g32(sb + 76) ? g16(sb + 88) : 128;
	firstino = g32(sb + 76) ? g32(sb + 84) : 11;
	incompat = g32(sb + 76) ? g32(sb + 96) : 0;
	compat = g32(sb + 92);
	if (log > 2)
		return "blocks bigger than 4 KB";
	if (!ipg || !bpg || isz < 128 || isz & (isz - 1) || fdb >= nblocks || firstino < 2)
		return "its superblock is damaged";
	if (incompat & ~I_OK)
		return "it uses features this cannot read (inline data, encryption, meta_bg)";
	lbs = 10 + log;
	bs = 1 << lbs;
	nslot = MOUNTPOOL >> lbs;
	dsz = incompat & I_64BIT ? g16(sb + 254) : 32;
	if (dsz < 32 || dsz > bs || dsz & (dsz - 1))
		return "its superblock is damaged";
	gdt = fdb + 1;
	ngroups = (nblocks - fdb + bpg - 1) / bpg;
	csum = g32(sb + 100) & R_CSUM ? 2 : g32(sb + 100) & R_GDTCSUM ? 1 : 0;
	seed = incompat & I_CSUM_SEED ? g32(sb + 0x270) : crc32c(0xffffffffUL, sb + 0x68, 16);
	extra = isz > 128 ? g16(sb + 0x15e) : 0;	/* s_want_extra_isize */
	if (extra > isz - 128)
		extra = 0;
	say("ext%d", incompat & I_EXTENTS ? 4 : compat & 4 ? 3 : 2);
	return 0;
}

/* Why it cannot be written; 0 if it can. */
static const char *readonly(void)
{
	if (incompat & I_RECOVER)
		return "its journal needs replaying (e2fsck it elsewhere)";
	if (incompat & ~I_WRITE || g32(sb + 100) & ~R_WRITE || g32(sb + 92) & C_NOWRITE || dsz > 64)
		return "it has features this does not write (bigalloc, quotas, MMP, or others)";
	if (!(g16(sb + 58) & 1) || g16(sb + 58) & 2)
		return "it was not unmounted cleanly, or has errors (e2fsck it)";
	return 0;
}

int main(int argc, char **argv)
{
	char from[48];
	const char *why;
	static int i = 1, ro;
	int n;
	for (; i < argc && argv[i][0] == '-'; i++)
		if (!strcmp(argv[i], "-t"))
			trace = 1;
		else if (!strcmp(argv[i], "-r"))
			ro = 1;
		else if (!strcmp(argv[i], "-o") && i + 1 < argc && (!strcmp(argv[i + 1], "ro") || !strcmp(argv[i + 1], "rw")))
			ro = argv[++i][1] == 'o';
		else
			break;
	if (argc - i != 2) {
		fprintf(stderr, "usage: mount [-t] [-r] device[p1-4] /dir\n");
		return 2;
	}
	if (argv[i + 1][0] != '/') {
		fprintf(stderr, "extmount: %s: give the directory's full path\n", argv[i + 1]);
		return 2;
	}
	if ((fd = partopen(argv[i], ro ? O_RDONLY : O_RDWR | O_PASTFS, &part)) < 0 && !ro && errno == EROFS) {
		fprintf(stderr, "extmount: %s: write protected: read-only\n", argv[i]);
		ro = 1;
		fd = partopen(argv[i], O_RDONLY, &part);
	}
	if (fd < 0) {
		fprintf(stderr, "extmount: %s: %s\n", argv[i],
			errno == ENXIO ? "the disk has no such partition" : strerror(errno));
		return 1;
	}
	if ((why = super())) {
		fprintf(stderr, "extmount: %s: %s\n", argv[i], why);
		return 1;
	}
	if (incompat & I_RECOVER) {	/* not unmounted cleanly: as Linux, replay its journal */
		if (ro)
			fprintf(stderr, "extmount: %s: warning: the journal was not replayed (read-only); "
					"what was written last may be missing\n", argv[i]);
		else if ((why = replay())) {
			fprintf(stderr, "extmount: %s: the journal cannot be replayed: %s\n", argv[i], why);
			if (incompat & I_RECOVER)
				fprintf(stderr, "extmount: %s: warning: what was written last may be missing\n", argv[i]);
			else
				return 1;	/* replayed, but now unreadable */
		} else
			fprintf(stderr, "extmount: %s: journal replayed, %ld block%s\n", argv[i], (long)jcount,
				jcount == 1 ? "" : "s");
	}
	nslot = POOL >> lbs;		/* replay's room is the cache's now */
	if (!ro && (why = readonly()))
		fprintf(stderr, "extmount: %s: read-only: %s\n", argv[i], why);
	rw = !ro && !why;
	if (rw && g32(sb + 0xe8)) {
		if (setjmp(failed)) {
			fprintf(stderr, "extmount: %s: its orphan files cannot be dealt with: read-only\n", argv[i]);
			rw = 0;
		} else
			orphans();
	}
	if (rw && (why = jinit()))
		fprintf(stderr, "extmount: %s: warning: its journal is not written: %s\n", argv[i], why);
	jon = rw && g32(sb + 92) & 4 && !why;
	if (setjmp(failed)) {
		fprintf(stderr, "extmount: %s: cannot read its root directory\n", argv[i]);
		return 1;
	}
	if ((iget(2)->mode & 0xf000) != 0x4000) {
		fprintf(stderr, "extmount: %s: its root is not a directory\n", argv[i]);
		return 1;
	}
	snprintf(from, sizeof from, "%s", argv[i]);
	if ((ch = rfsmount(argv[i + 1], from)) < 0) {
		fprintf(stderr, "extmount: %s: %s\n", argv[i + 1], strerror(errno));
		return 1;
	}
	if (rw) {			/* in use: not clean until umount */
		if (setjmp(failed)) {
			fprintf(stderr, "extmount: %s: cannot write it\n", argv[i]);
			return 1;
		}
		if (jon)		/* a replay makes it whole, if it stops */
			p32(sb + 96, g32(sb + 96) | I_RECOVER);
		else
			p16(sb + 58, g16(sb + 58) & ~1);
		p16(sb + 52, g16(sb + 52) + 1);	/* mounts */
		p32(sb + 44, time(0));		/* when */
		sbput();
		sync();
	}
	if ((n = fork()) < 0) {
		perror("extmount: fork");
		return 1;
	}
	if (n)
		return 0;		/* the mount stays; the child serves it */
	setpgrp();
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	chdir("/");
	if (trace) {			/* a daemon's trace goes to a file */
		int t = open("/tmp/extmount.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (t >= 0) {
			dup2(t, 2);
			close(t);
		}
		fprintf(stderr, "serving %s on %s%s\n", from, argv[i + 1], rw ? "" : ", read-only");
	}
	serve();
	meta();
	if (rw && !setjmp(failed)) {	/* unmounted: clean */
		if (jon) {
			ckpt();
			jon = 0;
			p32(sb + 96, g32(sb + 96) & ~I_RECOVER);
		}
		gflush();
		p16(sb + 58, g16(sb + 58) | 1);
		p32(sb + 48, time(0));
		sbput();
		sync();
	}
	return 0;
}
