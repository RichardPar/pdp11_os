/* mkfs [-f] device: make an empty filesystem on a pack (RP, RL or RK).
 * Layout as tools/mkfs.py; blocks 0-255 are left for a boot block and kernel. */
#include <libc.h>
#define MAGIC 0x50444631L
#define FSBASE 256
#define NINODES 2048

static char b[512];
static int fd;

static void put(long blk)
{
	if (lseek(fd, (FSBASE + blk) * 512, 0) < 0 || write(fd, b, 512) != 512) {
		perror("mkfs");
		exit(1);
	}
	memset(b, 0, 512);
}

int main(int argc, char **argv)
{
	long n, i, itab, data, *l = (long *)b;
	unsigned *w = (unsigned *)b;
	int force = argc == 3 && !strcmp(argv[1], "-f");
	struct dirent *de = (struct dirent *)b;

	if (argc != 2 + force) {
		fdprintf(2, "usage: mkfs [-f] device\n");
		return 1;
	}
	if ((fd = open(argv[argc - 1], O_RDWR)) < 0 || (n = lseek(fd, 0, 2)) < 0) {
		perror(argv[argc - 1]);
		return 1;
	}
	n = n / 512 - FSBASE;
	if (n < 1000) {
		fdprintf(2, "mkfs: not a disk\n");
		return 1;
	}
	lseek(fd, FSBASE * 512L, 0);
	if (!force && read(fd, b, 512) == 512 && l[0] == MAGIC) {
		fdprintf(2, "mkfs: already has a filesystem; -f to erase it\n");
		return 1;
	}
	itab = 1 + (n + 4095) / 4096;
	data = itab + NINODES / 8;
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
	for (i = 0; i < (itab - 1) * 4096; i++) {
		if (i <= data || i >= n)
			b[(int)(i & 4095) >> 3] |= 1 << ((int)i & 7);
		if ((i & 4095) == 4095)
			put(1 + i / 4096);
	}
	l[0] = MAGIC;
	l[1] = n;
	l[2] = NINODES;
	l[3] = 1;
	l[4] = itab;
	l[5] = data;
	l[6] = time(0);
	put(0L);
	close(fd);
	printf("%s: %ld blocks, %d inodes\n", argv[argc - 1], n, NINODES);
	return 0;
}
