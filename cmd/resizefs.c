/* resizefs [-p] device: grow a filesystem to fill its disk, or partition 1 of
 * a divided one (see part).  Only for a new filesystem made with room to grow
 * (mkfs on an MSCP disk, or the MSCP image), and only while nothing else uses
 * it: an unmounted pack, or the root disk at boot, when only init and this
 * are running.  init runs "resizefs -p" first
 * thing, so a new system grows to fit its drive by itself the first time it
 * boots.  -p says nothing unless it grows the filesystem. */
#include <libc.h>
#define MAGIC 0x50444631L

static char b[512];
static int fd, base;

static void rd(long blk)
{
	if (lseek(fd, (base + blk) * 512, 0) < 0 || read(fd, b, 512) != 512) {
		perror("resizefs");
		exit(2);
	}
}

static void wr(long blk)
{
	if (lseek(fd, (base + blk) * 512, 0) < 0 || write(fd, b, 512) != 512) {
		perror("resizefs");
		exit(2);
	}
}

int main(int argc, char **argv)
{
	long n, old, itab, i, blk, *l = (long *)b;
	struct stat s;
	int p = argc == 3 && !strcmp(argv[1], "-p"), root;

	if (argc != 2 + p) {
		fdprintf(2, "usage: resizefs [-p] device\n");
		return 2;
	}
	if ((fd = open(argv[argc - 1], O_RDWR)) < 0) {
		if (p && errno == EBUSY)
			return 0;
		perror(argv[argc - 1]);
		return 2;
	}
	if (fstat(fd, &s) < 0 || (n = fsend(fd)) < 0) {
		perror(argv[argc - 1]);
		return 2;
	}
	root = (s.st_rdev & 0377) == 0377;
	base = fsbase(fd);
	n -= base;		/* up to partition 1's end, if the disk has a table */
	rd(0L);
	if (l[0] != MAGIC) {
		if (!p)
			fdprintf(2, "resizefs: no filesystem\n");
		return p ? 0 : 1;
	}
	old = l[1];
	itab = l[4];
	if (n <= old) {
		if (!p)
			fdprintf(2, "resizefs: already fills the disk, %ld blocks\n", old);
		return 0;
	}
	if (itab - 1 < (n + 4095) / 4096 || l[3] != 1) {
		if (!p)
			fdprintf(2, "resizefs: no room to grow: made without a reserve (only a new MSCP filesystem has one)\n");
		return p ? 0 : 1;
	}
	if (l[7] != (root ? 1 : 0)) {
		if (!p)
			fdprintf(2, "resizefs: the filesystem is not clean: fsck it first\n");
		return 1;
	}
	/* the blocks old to n-1 have never been used, and count as used */
	for (blk = old >> 12; blk <= (n - 1) >> 12; blk++) {
		rd(1 + blk);
		for (i = blk * 4096 > old ? blk * 4096 : old; i < n && i < blk * 4096 + 4096; i++)
			b[(int)(i & 4095) >> 3] &= ~(1 << ((int)i & 7));
		wr(1 + blk);
	}
	rd(0L);
	l[1] = n;
	wr(0L);
	close(fd);		/* the kernel notices when it is the root */
	sync();
	printf("%s: grown from %ld to %ld blocks\n", argv[argc - 1], old, n);
	return 0;
}
