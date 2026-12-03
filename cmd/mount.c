/* mount [device directory] */
#include <libc.h>
int main(int argc, char **argv)
{
	struct mnt m;
	int i;
	if (argc == 1) {
		for (i = 0; getmnt(i, &m) == 0; i++)
			if (m.on[0])
				printf("/dev/rl%d on %s, %lu blocks\n", i, m.on, m.nblocks);
		return 0;
	}
	if (argc != 3) {
		fprintf(2, "usage: mount [device directory]\n");
		return 1;
	}
	if (mount(argv[1], argv[2]) < 0) {
		fprintf(2, "mount: %s on %s: %s\n", argv[1], argv[2],
			errno == EINVAL ? "no filesystem there (or directory not a full path)" : strerror(errno));
		return 1;
	}
	return 0;
}
