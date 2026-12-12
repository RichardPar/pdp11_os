/* fsck [-y | -p] device: check a filesystem.  -y repairs it.  -p repairs it
 * only if it was not shut down or unmounted cleanly (used at boot).
 * /dev/root is the running system's disk, which can be repaired only at boot.
 *
 * Repairing repeats the whole check until a round finds nothing.
 * Status 0 no problems left, 1 problems left, 2 could not check. */
#include <libc.h>

#define MAGIC 0x50444631L
#define WORK 16384u			/* bytes; a block slice or link counts */
#define SLICE (WORK * 8L)
#define LSLICE (WORK / 2)
#define MAXSIZE ((9 + 128 + 128L * 128 + 128L * 128 * 128) * 512)
#define T_REG 1
#define T_DIR 2
#define T_CHR 3
#define TYPE 3
#define REACHED 4
#define DONE 010
#define CHILD 020

struct dinode { u16 mode, nlink, uid, gid; u32 size, mtime, addr[12]; };
extern char end[];

static int fd, fix, root, base;
static char *dev;
static unsigned nprob, ninodes, nfiles;
static u32 nblocks, itab, data, nused;
static u8 *work, *st;
static u32 sb[128], ind[3][128], mapb[128];
static struct dinode ib[8];
static u32 ibn;
static struct dirent db[32], cb[32];

#define PROB (nprob++, printf)

/* What is known of each inode, in 4 bits: the type, and for a directory whether
 * it was reached; a reached one then has DONE, one not yet reached CHILD, which
 * never go together, so they share a bit.  Half a byte an inode lets a
 * filesystem have as many as the kernel allows. */
static unsigned stget(unsigned i)
{
	unsigned n = st[i >> 1] >> (i & 1 ? 4 : 0) & 15, v = n & (TYPE | REACHED);
	if (n & 8)
		v |= n & REACHED ? DONE : CHILD;
	return v;
}

static void stput(unsigned i, unsigned v)
{
	unsigned n = v & TYPE;
	if (v & REACHED)
		n |= REACHED | (v & DONE ? 8 : 0);
	else if (v & CHILD)
		n |= 8;
	if (i & 1)
		st[i >> 1] = (st[i >> 1] & 15) | n << 4;
	else
		st[i >> 1] = (st[i >> 1] & 0360) | n;
}

static void fatal(const char *s)
{
	printf("%s: %s\n", dev, s);
	exit(2);
}
static void rdb(u32 b, void *p)
{
	lseek(fd, (base + b) * 512, 0);
	if (read(fd, p, 512) != 512) {
		printf("%s: cannot read block %lu; giving up\n", dev, b);
		exit(2);
	}
}
static void wrb(u32 b, void *p)
{
	if (!fix)
		return;
	lseek(fd, (base + b) * 512, 0);
	if (write(fd, p, 512) != 512) {
		printf("%s: cannot write block %lu; giving up\n", dev, b);
		exit(2);
	}
}

/* The inode, in a buffer good until the next call for another one. */
static struct dinode *geti(unsigned ino)
{
	u32 b = itab + ino / 8;
	if (b != ibn)
		rdb(ibn = b, ib);
	return &ib[ino % 8];
}
static void puti(void) { wrb(ibn, ib); }

static void clear(unsigned ino)
{
	if (!fix)
		return;
	memset(geti(ino), 0, sizeof ib[0]);
	puti();
	stput(ino, 0);
}

/* ---- 1: inodes ---- */

static void inodes(void)
{
	unsigned i;
	struct dinode *d;
	int t;

	nfiles = 0;
	for (i = 1; i < ninodes; i++) {
		d = geti(i);
		stput(i, 0);
		if (!d->mode)
			continue;
		t = d->mode >> 12;
		if (t != S_IFREG >> 12 && t != S_IFDIR >> 12 && t != S_IFCHR >> 12) {
			PROB("inode %u: unknown type, cleared\n", i);
			clear(i);
			continue;
		}
		nfiles++;
		stput(i, t == S_IFREG >> 12 ? T_REG : t == S_IFDIR >> 12 ? T_DIR : T_CHR);
		if (stget(i) == T_CHR)
			continue;
		if (d->size > MAXSIZE) {
			PROB("inode %u: impossible size\n", i);
			d->size = MAXSIZE;
			puti();
		}
		if (stget(i) != T_DIR)
			continue;
		if (d->size & 15) {
			PROB("directory %u: odd size\n", i);
			d->size &= ~15L;
			puti();
		}
		if (d->size < 32 || !d->addr[0]) {
			if (i == 1)
				fatal("the root directory is gone; cannot repair");
			PROB("directory %u: no contents, cleared\n", i);
			clear(i);
			stput(i, 0);
		}
	}
	if (stget(1) != T_DIR)
		fatal("the root directory is gone; cannot repair");
}

/* ---- 2: blocks ---- */

static u32 lo;				/* first block of this slice */

static int range(u32 b) { return b >= data && b < nblocks; }

/* Check the block at *p and those below it.  1 if *p was changed. */
static int ptr(unsigned ino, u32 *p, int depth)
{
	u32 *b, n = *p - lo;
	int i, ch, bad;

	if (!*p)
		return 0;
	if (!range(*p)) {
		if (!lo)
			PROB("inode %u: bad block number %lu, removed\n", ino, *p);
		*p = 0;
		return 1;
	}
	if (*p >= lo && n < SLICE) {
		if (work[(unsigned)(n >> 3)] & 1 << ((int)n & 7)) {
			PROB("inode %u: block %lu belongs to another file, removed\n", ino, *p);
			*p = 0;
			return 1;
		}
		work[(unsigned)(n >> 3)] |= 1 << ((int)n & 7);
		nused++;
	}
	if (!depth)
		return 0;
	b = ind[depth - 1];
	rdb(*p, b);
	for (i = bad = 0; i < 128; i++)
		bad += b[i] && !range(b[i]);
	if (bad > 10) {			/* not a list of blocks at all */
		if (!lo)
			PROB("inode %u: block list %lu is garbage, removed\n", ino, *p);
		*p = 0;
		return 1;
	}
	for (i = ch = 0; i < 128; i++)
		ch |= ptr(ino, &b[i], depth - 1);
	if (ch)
		wrb(*p, b);
	return 0;
}

static void blocks(void)
{
	static u8 m[512];
	unsigned i, k, j, w;
	u32 b, lost = 0, missing = 0;
	struct dinode *d;
	int ch;
	u8 x;

	nused = 0;
	for (lo = 0; lo < nblocks; lo += SLICE) {
		memset(work, 0, WORK);
		for (i = 1; i < ninodes; i++) {
			if ((stget(i) & TYPE) != T_REG && (stget(i) & TYPE) != T_DIR)
				continue;
			d = geti(i);
			for (k = ch = 0; k < 12; k++)
				ch |= ptr(i, &d->addr[k], k < 9 ? 0 : k - 8);
			if (ch)
				puti();
		}
		for (k = 0; k < WORK / 512; k++) {	/* compare with the bitmap */
			b = lo + k * 4096L;
			if (b >= nblocks)
				break;
			rdb(1 + (b >> 12), m);
			for (i = ch = 0; i < 512; i++) {
				w = k * 512 + i;
				if (b + i * 8L < data || b + i * 8L + 8 > nblocks)
					for (j = 0; j < 8; j++)
						if (b + i * 8L + j < data || b + i * 8L + j >= nblocks)
							work[w] |= 1 << j;
				if (!(x = m[i] ^ work[w]))
					continue;
				for (j = 0; j < 8; j++)
					if (x & 1 << j) {
						if (m[i] & 1 << j)
							lost++;
						else
							missing++;
					}
				m[i] = work[w];
				ch = 1;
			}
			if (ch)
				wrb(1 + (b >> 12), m);
		}
	}
	if (missing)
		PROB("%lu blocks in use were marked free\n", missing);
	if (lost)
		PROB("%lu free blocks were marked in use\n", lost);
}

/* ---- 3: directories ---- */

static u32 dmap(unsigned ino, unsigned n)	/* disk block of file block n */
{
	struct dinode *d = geti(ino);
	u32 b;
	if (n < 9)
		b = d->addr[n];
	else if ((n -= 9) < 128) {
		if (!range(d->addr[9]))
			return 0;
		rdb(d->addr[9], mapb);
		b = mapb[n];
	} else {
		/* no directory is so big that it needs the triple indirect block */
		if ((n -= 128) >= 128 * 128 || !range(d->addr[10]))
			return 0;
		rdb(d->addr[10], mapb);
		if (!range(b = mapb[n >> 7]))
			return 0;
		rdb(b, mapb);
		b = mapb[n & 127];
	}
	return range(b) ? b : 0;
}

/* Call fn for every entry in use; it returns 1 if it changed the entry. */
static void scan(unsigned dir, int (*fn)(unsigned, struct dirent *, int first))
{
	u32 size = geti(dir)->size, b;
	unsigned n, i;
	int ch;
	for (n = 0; n < (unsigned)((size + 511) >> 9); n++) {
		if (!(b = dmap(dir, n)))
			continue;
		rdb(b, db);
		for (i = ch = 0; i < 32 && n * 512UL + i * 16 < size; i++)
			if (db[i].d_ino)
				ch |= fn(dir, &db[i], n == 0 && i < 2);
		if (ch)
			wrb(b, db);
	}
}

static int named(struct dirent *e, const char *s) { return !strncmp(e->d_name, s, DIRSIZ); }

static void fixdot(unsigned dir, unsigned parent)
{
	u32 b = dmap(dir, 0);
	if (!b)
		return;
	rdb(b, cb);
	if (cb[0].d_ino == dir && named(&cb[0], ".") && cb[1].d_ino == parent && named(&cb[1], ".."))
		return;
	PROB("directory %u: . or .. was wrong\n", dir);
	memset(cb, 0, 32);
	cb[0].d_ino = dir;
	cb[0].d_name[0] = '.';
	cb[1].d_ino = parent;
	cb[1].d_name[0] = cb[1].d_name[1] = '.';
	wrb(b, cb);
}

static int visit(unsigned dir, struct dirent *e, int first)
{
	char name[DIRSIZ + 1];
	const char *why = NULL;
	int i;

	if (first)
		return 0;
	memcpy(name, e->d_name, DIRSIZ);
	name[DIRSIZ] = 0;
	for (i = 0; name[i]; i++)
		if (name[i] == '/')
			why = "bad name";
	if (!i || !strcmp(name, ".") || !strcmp(name, ".."))
		why = "bad name";
	else if (e->d_ino >= ninodes || !stget(e->d_ino))
		why = "no such file";
	else if ((stget(e->d_ino) & TYPE) == T_DIR && stget(e->d_ino) & REACHED)
		why = "second name for a directory";
	if (why) {
		PROB("directory %u: entry \"%s\" removed: %s\n", dir, name, why);
		memset(e, 0, sizeof *e);
		return 1;
	}
	if ((stget(e->d_ino) & TYPE) == T_DIR) {
		stput(e->d_ino, stget(e->d_ino) | REACHED);
		fixdot(e->d_ino, dir);
	}
	return 0;
}

static void traverse(void)
{
	unsigned i;
	int again;
	do
		for (i = 1, again = 0; i < ninodes; i++)
			if ((stget(i) & (TYPE | REACHED | DONE)) == (T_DIR | REACHED)) {
				stput(i, stget(i) | DONE);
				scan(i, visit);
				again = 1;
			}
	while (again);
}

static int child(unsigned dir, struct dirent *e, int first)
{
	if (!first && e->d_ino < ninodes && e->d_ino != dir && (stget(e->d_ino) & (TYPE | REACHED)) == T_DIR)
		stput(e->d_ino, stget(e->d_ino) | CHILD);
	return 0;
}

/* ---- lost+found ---- */

static u32 balloc(void)			/* the bitmap was put right by blocks() */
{
	static u8 m[512];
	u32 b;
	unsigned i, j;
	for (b = 0; b < nblocks; b += 4096) {
		rdb(1 + (b >> 12), m);
		for (i = 0; i < 512; i++)
			if (m[i] != 0377) {
				for (j = 0; m[i] & 1 << j; j++)
					;
				m[i] |= 1 << j;
				wrb(1 + (b >> 12), m);
				return b + i * 8L + j;
			}
	}
	return 0;
}

static int addentry(unsigned dir, unsigned ino, const char *name)
{
	struct dinode *d;
	unsigned n, i;
	u32 b;

	for (n = 0; n < 9; n++) {
		d = geti(dir);
		b = d->addr[n];
		if (!b || n * 512UL >= d->size) {
			if (!b && !(b = balloc()))
				return 0;
			memset(cb, 0, 512);
			d->addr[n] = b;
			puti();
		} else
			rdb(b, cb);
		for (i = 0; i < 32; i++)
			if (!cb[i].d_ino || n * 512UL + i * 16 >= d->size) {
				memset(&cb[i], 0, 16);
				cb[i].d_ino = ino;
				strncpy(cb[i].d_name, name, DIRSIZ);
				wrb(b, cb);
				if (n * 512UL + i * 16 + 16 > d->size) {
					d->size = n * 512UL + i * 16 + 16;
					puti();
				}
				return 1;
			}
	}
	return 0;
}

static unsigned lf;
static int findlf(unsigned dir, struct dirent *e, int first)
{
	(void)dir;
	if (!first && named(e, "lost+found"))
		lf = e->d_ino;
	return 0;
}

/* Give a nameless file or directory a name; 0 if that failed. */
static int lost(unsigned ino)
{
	struct dinode *d;
	char name[8], *p = name + 7;
	unsigned n = ino;
	u32 b;

	PROB("%s %u has no name, put in /lost+found\n", (stget(ino) & TYPE) == T_DIR ? "directory" : "file", ino);
	if (!fix)
		return 0;
	lf = 0;
	scan(1, findlf);
	if (!lf) {
		for (n = 2; n < ninodes && (stget(n) || geti(n)->mode); n++)
			;
		if (n == ninodes || !(b = balloc()))
			goto full;
		memset(cb, 0, 512);
		cb[0].d_ino = n;
		cb[1].d_ino = 1;
		strcpy(cb[0].d_name, ".");
		strcpy(cb[1].d_name, "..");
		wrb(b, cb);
		d = geti(n);
		memset(d, 0, sizeof *d);
		d->mode = S_IFDIR | 0700;
		d->nlink = 2;
		d->size = 32;
		d->mtime = time(0);
		d->addr[0] = b;
		puti();
		stput(n, T_DIR | REACHED | DONE);
		if (!addentry(1, n, "lost+found"))
			goto full;
		geti(1)->nlink++;
		puti();
		lf = n;
	}
	if ((stget(lf) & TYPE) != T_DIR)
		goto full;
	*p = 0;
	for (n = ino; n; n /= 10)
		*--p = '0' + n % 10;
	*--p = '#';
	if (addentry(lf, ino, p))
		return 1;
full:
	printf("cannot add to /lost+found\n");
	return 0;
}

static void dirs(void)
{
	unsigned i, pick;

	stput(1, stget(1) | REACHED);
	fixdot(1, 1);
	traverse();
	for (;;) {			/* the top of each lost tree */
		for (i = 1; i < ninodes; i++)
			stput(i, stget(i) & ~CHILD);
		for (i = 1; i < ninodes; i++)
			if ((stget(i) & (TYPE | REACHED)) == T_DIR)
				scan(i, child);
		for (i = 1, pick = 0; i < ninodes; i++)
			if ((stget(i) & (TYPE | REACHED)) == T_DIR) {
				if (!pick)
					pick = i;
				if (!(stget(i) & CHILD)) {
					pick = i;
					break;
				}
			}
		if (!pick)
			return;
		stput(pick, stget(pick) | REACHED);
		if (lost(pick))
			fixdot(pick, lf);
		traverse();
	}
}

/* ---- 4: link counts ---- */

static unsigned l0;
static int count(unsigned dir, struct dirent *e, int first)
{
	(void)dir;
	(void)first;
	if (e->d_ino >= l0 && e->d_ino - l0 < LSLICE)
		((u16 *)work)[e->d_ino - l0]++;
	return 0;
}

static void links(void)
{
	unsigned i, c;
	struct dinode *d;

	for (l0 = 0; l0 < ninodes; l0 += LSLICE) {
		memset(work, 0, WORK);
		for (i = 1; i < ninodes; i++)
			if ((stget(i) & TYPE) == T_DIR)
				scan(i, count);
		for (i = l0 ? l0 : 1; i < ninodes && i - l0 < LSLICE; i++) {
			if (!stget(i))
				continue;
			c = ((u16 *)work)[i - l0];
			d = geti(i);
			if (!c && (stget(i) & TYPE) != T_DIR) {
				if (!d->nlink || !d->size) {
					PROB("inode %u: deleted or empty, freed\n", i);
					clear(i);
					continue;
				}
				if (!lost(i))
					continue;
				c = 1;
				d = geti(i);
			}
			if (d->nlink != c) {
				PROB("inode %u: link count %u, should be %u\n", i, d->nlink, c);
				d->nlink = c;
				puti();
			}
		}
		if (ninodes - l0 <= LSLICE)
			break;
	}
}

int main(int argc, char **argv)
{
	struct stat s;
	unsigned total = 0;
	int p = 0, round, unclean;

	if (argc == 3 && !strcmp(argv[1], "-y"))
		fix = 1;
	else if (argc == 3 && !strcmp(argv[1], "-p"))
		fix = p = 1;
	else if (argc != 2 || argv[1][0] == '-') {
		fdprintf(2, "usage: fsck [-y | -p] device\n");
		return 2;
	}
	dev = argv[argc - 1];
	if (fix) {			/* do not leave it half done */
		signal(SIGINT, SIG_IGN);
		signal(SIGQUIT, SIG_IGN);
		signal(SIGHUP, SIG_IGN);
	}
	if (stat(dev, &s) < 0 || (fd = open(dev, fix ? O_RDWR : O_RDONLY)) < 0) {
		if (errno == EBUSY)
			fdprintf(2, "%s: in use; unmount it first (the root disk is repaired at boot)\n", dev);
		else
			perror(dev);
		return 2;
	}
	if ((s.st_mode & S_IFMT) != S_IFCHR || s.st_rdev >> 8 != 3)
		fatal("not a disk");
	root = (s.st_rdev & 0377) == 0377;
	base = fsbase(fd);
	rdb(0L, sb);
	nblocks = sb[1];
	itab = sb[4];
	data = sb[5];
	if (sb[0] != MAGIC || sb[3] != 1 || sb[2] < 8 || sb[2] > 65528L ||
	    itab < 1 + ((nblocks + 4095) >> 12) || data != itab + sb[2] / 8 || data >= nblocks ||
	    (nblocks + base) * 512 > (u32)lseek(fd, 0L, 2))
		fatal("no filesystem, or its first block is damaged; cannot repair");
	ninodes = (unsigned)sb[2];
	unclean = root ? sb[7] == 2 : sb[7] != 0;
	if (p && !unclean)
		return 0;
	if (p) {
		printf("%s: not shut down cleanly, checking\n", dev);
		flush();
	}
	work = (u8 *)(((unsigned)end + 1) & ~1);
	st = work + WORK;
	if (brk(st + (ninodes >> 1) + 1) < 0)
		fatal("not enough memory");

	for (round = 0; ; round++) {
		nprob = 0;
		inodes();
		blocks();
		dirs();
		links();
		total += nprob;
		if (!fix || !nprob || round == 9)
			break;
	}
	printf("%s: %u files, %lu blocks in use, ", dev, nfiles, nused);
	if (nprob) {
		printf(fix ? "%u problems could not be repaired\n" : "%u problems; nothing changed\n", nprob);
		return 1;
	}
	if (fix) {
		rdb(0L, sb);
		sb[7] = root;
		wrb(0L, sb);
		if (close(fd) < 0) {
			printf("write error\n");
			return 2;
		}
	}
	if (total)
		printf("%u problems repaired\n", total);
	else
		printf("no problems\n");
	return 0;
}
