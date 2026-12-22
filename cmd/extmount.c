/* /lib/extmount: serve an ext2 or ext3 filesystem, read-only, for mount,
 * which runs it when the device holds one:
 *
 *	mount [-t] /dev/rootp2 /mnt	partition 2 of the root disk
 *	mount /dev/rl1 /mnt		a whole pack
 *	umount /mnt
 *
 * A disk's partitions are its MBR table's (see part), named as the disk with
 * p1-p4 after it; the disk itself is read, raw.  The filesystem stays in the
 * kernel's own format only on partition 1: anything else is served from
 * here, in this process's memory, by way of a remote mount (sys/kern/rfs.c).
 *
 * Nothing is written.  ext3's journal is not replayed: a filesystem not
 * unmounted cleanly elsewhere is mounted with a warning, and may lack what
 * was written last.  ext4 (extents, 64-bit) is refused.  Names longer than
 * 14 characters are shortened, keeping the extension, with ~ and three
 * characters made from the whole name.  Symbolic links read as small files
 * holding where they point; devices, fifos and sockets are not shown.
 * Set-user-ID bits are dropped.  Inode numbers past 64511 are given
 * numbers of their own while there is room for them (1024).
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
#define I_FLEX_BG 0x200
#define I_CSUM_SEED 0x2000
#define I_OK (I_FILETYPE | I_RECOVER | I_FLEX_BG | I_CSUM_SEED)

#define POOL 16384		/* block cache: 16, 8 or 4 blocks */
#define NI 16			/* inodes cached */
#define HIGH 0xfc00u		/* handles from here are for big inode numbers */
#define NHIGH 1024

static jmp_buf failed;
static int failerr, trace, fd, ch = -1;
#define REFUSE(e) (failerr = (e), longjmp(failed, 1))

static long part;			/* first block of the filesystem's partition */
static u8 lbs;				/* log2 of the block size */
static u16 bs, isz;			/* block size, inode size */
static u32 ninodes, ipg, gdt, nhigh;	/* gdt: the first group descriptor block */
static u32 incompat;
static u32 high[NHIGH];			/* the inode of handle HIGH + i */

static u32 g32(const u8 *p)
{
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}
static u16 g16(const u8 *p) { return p[0] | p[1] << 8; }

static void say(const char *f, long a)
{
	if (trace) {
		fprintf(stderr, f, a);
		fputc('\n', stderr);
	}
}

/* ---- blocks ---- */

static u8 pool[POOL];
static u32 ctag[POOL / 1024];
static u16 cage[POOL / 1024], tick;
static u8 cvalid[POOL / 1024];

static int rdat(u32 blk, u16 off, void *b, u16 n)
{
	long at = (part << 9) + ((long)blk << lbs) + off;
	return lseek(fd, at, 0) == at && read(fd, b, n) == (int)n ? 0 : -1;
}

/* Block blk, from the cache. */
static u8 *block(u32 blk)
{
	int i, n = POOL >> lbs, old = 0;
	for (i = 0; i < n; i++) {
		if (cvalid[i] && ctag[i] == blk) {
			cage[i] = ++tick;
			return pool + ((u16)i << lbs);
		}
		if (!cvalid[i] || (u16)(tick - cage[i]) > (u16)(tick - cage[old]))
			old = i;
		if (!cvalid[i])
			break;
	}
	cvalid[old] = 0;
	if (rdat(blk, 0, pool + ((u16)old << lbs), bs) < 0) {
		say("read error, block %ld", (long)blk);
		REFUSE(EIO);
	}
	ctag[old] = blk;
	cvalid[old] = 1;
	cage[old] = ++tick;
	return pool + ((u16)old << lbs);
}

/* ---- inodes ---- */

static struct ino {
	u32 e;				/* 0: slot free */
	u16 mode, uid, gid, nlink, age;
	u32 size, mtime, nblk, acl;
	u8 ib[60];			/* i_block: 15 addresses, or a short link */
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
	g = (e - 1) / ipg;
	idx = (e - 1) - g * ipg;
	at = g * 32;			/* its group's descriptor */
	p = block(gdt + (at >> lbs)) + ((u16)at & (bs - 1));
	at = idx * isz;
	p = block(g32(p + 8) + (at >> lbs)) + ((u16)at & (bs - 1));
	ip->e = e;
	ip->mode = g16(p);
	ip->uid = g16(p + 2);
	ip->size = g32(p + 4);
	ip->mtime = g32(p + 16);
	ip->gid = g16(p + 24);
	ip->nlink = g16(p + 26);
	ip->nblk = g32(p + 28);
	ip->acl = g32(p + 104);
	memcpy(ip->ib, p + 40, 60);
	ip->age = ++iage;
	return ip;
}

/* A short symbolic link keeps its target in i_block. */
static int fastlink(struct ino *ip)
{
	return (ip->mode & 0xf000) == 0xa000 && ip->nblk == (ip->acl ? (u32)bs >> 9 : 0);
}

static u32 ind(u32 b, u32 i) { return b ? g32(block(b) + ((u16)i << 2)) : 0; }

/* The disk block of a file's block lb; 0 for a hole. */
static u32 bmap(struct ino *ip, u32 lb)
{
	u8 sh = lbs - 2;
	u32 m = ((u32)1 << sh) - 1;
	if (lb < 12)
		return g32(ip->ib + 4 * (u16)lb);
	lb -= 12;
	if (lb <= m)
		return ind(g32(ip->ib + 48), lb);
	lb -= m + 1;
	if (lb < (u32)1 << 2 * sh)
		return ind(ind(g32(ip->ib + 52), lb >> sh), lb & m);
	lb -= (u32)1 << 2 * sh;
	return ind(ind(ind(g32(ip->ib + 56), lb >> 2 * sh), lb >> sh & m), lb & m);
}

/* ---- directories ---- */

static u16 mode(struct ino *ip)
{
	u16 t = ip->mode & 0xf000;
	return t == 0x4000 ? S_IFDIR | (ip->mode & 0777) :
	       t == 0xa000 ? S_IFREG | 0444 : S_IFREG | (ip->mode & 01777);
}

/* The name shown for an ext one of n bytes. */
static void shorten(const u8 *name, u16 n, char *out)
{
	static const char d36[] = "0123456789abcdefghijklmnopqrstuvwxyz";
	u16 h = 5381, i, e = 0, keep;
	if (n <= DIRSIZ) {
		memcpy(out, name, n);
		out[n] = 0;
		return;
	}
	for (i = 0; i < n; i++)
		h = (h << 5) + h + name[i];
	for (i = n - 1; i > 0 && n - i <= 5; i--)
		if (name[i] == '.') {
			e = n - i;
			break;
		}
	keep = DIRSIZ - 4 - e;
	memcpy(out, name, keep);
	out[keep] = '~';
	out[keep + 1] = d36[h % 36];
	out[keep + 2] = d36[h / 36 % 36];
	out[keep + 3] = d36[h / 1296 % 36];
	memcpy(out + keep + 4, name + n - e, e);
	out[DIRSIZ] = 0;
}

/* The next entry of directory dp from byte *pos on that is shown: its
 * handle (and name), or 0 at the end. */
static u16 dnext(struct ino *dp, u32 *pos, char *name)
{
	u8 *p;
	u16 o, len, h;
	u32 e;
	while (*pos < dp->size) {
		o = (u16)*pos & (bs - 1);
		e = bmap(dp, *pos >> lbs);
		if (!e) {		/* a hole: none here */
			*pos = (*pos | (bs - 1)) + 1;
			continue;
		}
		p = block(e) + o;
		len = g16(p + 4);
		if (len < 8 || len & 3 || o + len > bs || (u16)p[6] + 8 > len) {
			say("bad directory entry, inode %ld", (long)dp->e);
			REFUSE(EIO);
		}
		*pos += len;
		e = g32(p);
		if (!e || e > ninodes || (incompat & I_FILETYPE && p[7] > 2 && p[7] != 7))
			continue;
		if (!(h = handle(e)))
			continue;
		shorten(p + 8, p[6], name);
		return h;
	}
	return 0;
}

/* Where a listing left off, to go on from there. */
static u32 ldir, loff, lpos;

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

/* Answer q into r, with data after it; the length of the data. */
static int answer(struct rfsmsg *q, struct rfsmsg *r, u8 *rd)
{
	struct ino *ip;
	char nm[DIRSIZ + 1], s[DIRSIZ + 1];
	u32 pos, at, e;
	u16 h, k, o, c;
	switch (q->op) {
	case RFS_GETATTR:
		attrs(iget(inum(q->ino)), r);
		return 0;
	case RFS_LOOKUP:
		ip = iget(inum(q->ino));
		if ((ip->mode & 0xf000) != 0x4000)
			REFUSE(ENOTDIR);
		memcpy(nm, q->name, DIRSIZ);
		nm[DIRSIZ] = 0;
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
		if ((ip->mode & 0xf000) == 0x4000) {	/* a listing: struct dirents */
			struct dirent de;
			if (ldir == e && loff == q->off)
				pos = lpos, at = q->off;
			else
				for (pos = at = 0; at < q->off && dnext(ip, &pos, s); at += sizeof de)
					;
			for (k = 0; k + sizeof de <= q->n; k += sizeof de) {
				memset(&de, 0, sizeof de);
				if (!(de.d_ino = dnext(ip, &pos, s)))
					break;
				memcpy(de.d_name, s, DIRSIZ);
				memcpy(rd + k, &de, sizeof de);
			}
			ldir = e, loff = at + k, lpos = pos;
			r->n = k;
			r->size = ip->size;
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
	case RFS_RELEASE:
		return 0;
	}
	REFUSE(EROFS);
	return 0;
}

static void serve(void)
{
	struct rfsmsg *q = (struct rfsmsg *)buf, *r = (struct rfsmsg *)rep;
	int k;
	for (;;) {
		if (read(ch, buf, sizeof buf) <= 0)
			return;		/* unmounted */
		if (trace)
			fprintf(stderr, "request %d on %u, %.14s\n", q->op, q->ino, q->name);
		*r = *q;
		r->err = r->n = 0;
		if (setjmp(failed)) {
			r->err = failerr;
			r->n = 0;
			k = 0;
			if (trace)
				fprintf(stderr, "request %d on %u: error %d\n", q->op, q->ino, failerr);
		} else
			k = answer(q, r, rep + sizeof *r);
		write(ch, rep, sizeof *r + k);
	}
}

/* ---- starting ---- */

/* Read and check the superblock: 0, or why not. */
static const char *super(void)
{
	static u8 sb[256];
	u32 log, compat;
	if (rdat(0, 1024, sb, sizeof sb) < 0)
		return "cannot read it";
	if (g16(sb + 56) != EXT_MAGIC)
		return "not an ext2 or ext3 filesystem";
	ninodes = g32(sb);
	log = g32(sb + 24);
	ipg = g32(sb + 40);
	isz = g32(sb + 76) ? g16(sb + 88) : 128;
	incompat = g32(sb + 76) ? g32(sb + 96) : 0;
	compat = g32(sb + 92);
	if (log > 2)
		return "blocks bigger than 4 KB";
	if (!ipg || isz < 128 || isz & (isz - 1))
		return "its superblock is damaged";
	if (incompat & (I_EXTENTS | I_64BIT))
		return "ext4 is not supported";
	if (incompat & ~I_OK)
		return "it uses features this cannot read";
	lbs = 10 + log;
	bs = 1 << lbs;
	gdt = g32(sb + 20) + 1;
	if (incompat & I_RECOVER)
		fprintf(stderr, "extmount: warning: the journal was not replayed (not unmounted cleanly); "
				"what was written last may be missing\n");
	say("ext%d", compat & 4 ? 3 : 2);
	return 0;
}

int main(int argc, char **argv)
{
	char from[48];
	const char *why;
	static int i = 1;
	int n;
	if (i < argc && !strcmp(argv[i], "-t"))
		trace = 1, i++;
	if (argc - i != 2) {
		fprintf(stderr, "usage: mount [-t] device[p1-4] /dir\n");
		return 2;
	}
	if (argv[i + 1][0] != '/') {
		fprintf(stderr, "extmount: %s: give the directory's full path\n", argv[i + 1]);
		return 2;
	}
	if ((fd = partopen(argv[i], &part)) < 0) {
		fprintf(stderr, "extmount: %s: %s\n", argv[i],
			errno == ENXIO ? "the disk has no such partition" : strerror(errno));
		return 1;
	}
	if ((why = super())) {
		fprintf(stderr, "extmount: %s: %s\n", argv[i], why);
		return 1;
	}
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
		fprintf(stderr, "serving %s on %s\n", from, argv[i + 1]);
	}
	serve();
	return 0;
}
