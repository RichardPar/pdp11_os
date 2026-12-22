/* mkfs [-f] device: make an empty filesystem on a pack (RP, RL or RK).
 * Layout as tools/mkfs.py; blocks 0-255 are left for a boot block and kernel. */
#include <libc.h>
#define MAGIC 0x50444631L
#define NINODES 2048		/* at most; a small disk gets one for every 4 blocks */
#define RA_INODES 49152		/* an MSCP disk: more, and room to grow, see resizefs */
#define RESERVE 4096		/* bitmap blocks kept for it: 2^24 blocks, 8 GB */

static char b[512];
static int fd, base;

static void put(long blk)
{
	if (lseek(fd, (base + blk) * 512, 0) < 0 || write(fd, b, 512) != 512) {
		perror("mkfs");
		exit(1);
	}
	memset(b, 0, 512);
}

int main(int argc, char **argv)
{
	long n, i, blk, itab, data, ninodes, *l = (long *)b;
	struct stat s;
	int ra;
	unsigned *w = (unsigned *)b;
	int force = argc == 3 && !strcmp(argv[1], "-f");
	struct dirent *de = (struct dirent *)b;

	if (argc != 2 + force) {
		fdprintf(2, "usage: mkfs [-f] device\n");
		return 1;
	}
	if ((fd = open(argv[argc - 1], O_RDWR)) < 0 || (n = fsend(fd)) < 0) {
		perror(argv[argc - 1]);
		return 1;
	}
	base = fsbase(fd);
	n -= base;		/* partition 1, if the disk has a table */
	if (n < 100) {
		fdprintf(2, "mkfs: not a disk\n");
		return 1;
	}
	lseek(fd, base * 512L, 0);
	if (!force && read(fd, b, 512) == 512 && l[0] == MAGIC) {
		fdprintf(2, "mkfs: already has a filesystem; -f to erase it\n");
		return 1;
	}
	ra = fstat(fd, &s) == 0 && S_ISCHR(s.st_mode) && s.st_rdev >> 8 == 3 &&
	     (s.st_rdev & 0377) >= 22 && (s.st_rdev & 0377) < 30;
	ninodes = n / 4 < (ra ? RA_INODES : NINODES) ? n / 4 & ~7L : ra ? RA_INODES : NINODES;
	itab = 1 + (ra ? RESERVE : (n + 4095) / 4096);
	data = itab + ninodes / 8;
	memset(b, 0, 512);
	for (i = itab + 1; i < data; i++)
		put(i);
	w[32] = S_IFDIR | 0755;		/* inode 1 */
	w[33] = 2;
	l[16 + 2] = 32;
	l[16 + 3] = time(0);
	l[16 + 4] = data;
	put(itab);
	de[0].d_ino = de[1].d_ino = 1;
	strcpy(de[0].d_name, ".");
	strcpy(de[1].d_name, "..");
	put(data);
	for (blk = 0; blk < itab - 1; blk++) {	/* blocks that do not exist count as used */
		if (blk * 4096 >= n)
			memset(b, 0377, 512);
		else
			for (i = blk * 4096; i < blk * 4096 + 4096; i++)
				if (i <= data || i >= n)
					b[(int)(i & 4095) >> 3] |= 1 << ((int)i & 7);
		put(1 + blk);
	}
	l[0] = MAGIC;
	l[1] = n;
	l[2] = ninodes;
	l[3] = 1;
	l[4] = itab;
	l[5] = data;
	l[6] = time(0);
	put(0L);
	close(fd);
	printf("%s: %ld blocks, %ld inodes\n", argv[argc - 1], n, ninodes);
	return 0;
}
