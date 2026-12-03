/* umount device|directory */
#include <libc.h>
int main(int argc, char **argv)
{
	struct mnt m;
	char dev[] = "/dev/rl0";
	int i;
	if (argc != 2) {
		fprintf(2, "usage: umount device|directory\n");
		return 1;
	}
	for (i = 0; getmnt(i, &m) == 0; i++) {
		dev[7] = '0' + i;
		if (!m.on[0] || (strcmp(argv[1], m.on) && strcmp(argv[1], dev)))
			continue;
		if (umount(i) < 0) {
			perror(argv[1]);
			return 1;
		}
		return 0;
	}
	fprintf(2, "umount: %s: not mounted\n", argv[1]);
	return 1;
}
