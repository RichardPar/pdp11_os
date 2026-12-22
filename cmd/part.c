/* part device			list a disk's partitions
 * part -n device MB		divide a pack: partition 1, the first MB
 *				megabytes, for this system's filesystem (with
 *				the boot block and kernel), and partition 2,
 *				the rest, for another (ext2 or ext3, made
 *				elsewhere and mounted with mount devicep2)
 *
 * The table is the PC's (MBR), in block 0 after the boot code, so other
 * systems see the partitions too.  -n works on a pack that is not in use: a
 * filesystem on it must already fit in MB megabytes.  The root disk is
 * divided before it is booted, with tools/part.py. */
#include <libc.h>
#define MAGIC 0x50444631L

static unsigned char b[512];

static long get4(unsigned char *p)
{
	return (long)p[0] | (long)p[1] << 8 | (long)p[2] << 16 | (long)p[3] << 24;
}
static void put4(unsigned char *p, long v)
{
	p[0] = v, p[1] = v >> 8, p[2] = v >> 16, p[3] = v >> 24;
}

static const char *kind(int t)
{
	return t == 0x7f ? "pdp11_os" : t == 0x83 ? "Linux (ext2/ext3)" : "other";
}

static int list(int fd, const char *dev)
{
	int i, any = 0;
	unsigned char *e;
	if (lseek(fd, 0L, 0) < 0 || read(fd, b, 512) != 512) {
		perror(dev);
		return 1;
	}
	if (b[510] != 0x55 || b[511] != 0xaa) {
		printf("%s: no partitions\n", dev);
		return 0;
	}
	for (i = 0; i < 4; i++) {
		e = b + 446 + 16 * i;
		if (!e[4])
			continue;
		if (!any++)
			printf("     start    blocks     MB  type\n");
		printf("p%d %8ld %9ld %6ld  %02x %s\n", i + 1, get4(e + 8), get4(e + 12),
		       get4(e + 12) / 2048, e[4], kind(e[4]));
	}
	if (!any)
		printf("%s: no partitions\n", dev);
	return 0;
}

static void entry(int i, int type, long start, long len)
{
	unsigned char *e = b + 446 + 16 * i;
	memset(e, 0, 16);
	if (!len)
		return;
	e[4] = type;
	e[1] = e[2] = e[3] = e[5] = e[6] = e[7] = 0xff;	/* no CHS: use the LBA */
	put4(e + 8, start);
	put4(e + 12, len);
}

static int divide(int fd, const char *dev, long mb)
{
	long total = lseek(fd, 0L, 2), end = mb * 2048, *l = (long *)b;
	int base = fsbase(fd);
	if (total < 0) {
		perror(dev);
		return 1;
	}
	total /= 512;
	if (mb < 1 || end + 2048 > total) {
		fdprintf(2, "part: %s has %ld MB; partition 1 must leave at least 1 MB\n", dev, total / 2048);
		return 1;
	}
	if (lseek(fd, base * 512L, 0) < 0 || read(fd, b, 512) != 512) {
		perror(dev);
		return 1;
	}
	if (l[0] == MAGIC && l[1] + base > end) {
		fdprintf(2, "part: %s: its filesystem has %ld blocks, more than %ld MB\n", dev, l[1], mb);
		return 1;
	}
	if (lseek(fd, 0L, 0) < 0 || read(fd, b, 512) != 512) {
		perror(dev);
		return 1;
	}
	entry(0, 0x7f, 1, end - 1);	/* block 0 is the boot block and this table */
	entry(1, 0x83, end, total - end);
	entry(2, 0, 0, 0);
	entry(3, 0, 0, 0);
	b[510] = 0x55;
	b[511] = 0xaa;
	if (lseek(fd, 0L, 0) < 0 || write(fd, b, 512) != 512 || close(fd) < 0) {
		perror(dev);
		return 1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	int fd, n = argc == 4 && !strcmp(argv[1], "-n");
	if (argc != 2 && !n) {
		fdprintf(2, "usage: part device\n       part -n device MB\n");
		return 2;
	}
	if ((fd = open(argv[1 + n], n ? O_RDWR : O_RDONLY)) < 0) {
		if (errno == EBUSY)
			fdprintf(2, "%s: in use; unmount it first\n", argv[1 + n]);
		else
			perror(argv[1 + n]);
		return 1;
	}
	if (n && divide(fd, argv[2], atol(argv[3])))
		return 1;
	if (n && (fd = open(argv[2], O_RDONLY)) < 0) {
		perror(argv[2]);
		return 1;
	}
	return list(fd, argv[1 + n]);
}
