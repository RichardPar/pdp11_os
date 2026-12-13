/* umount device|directory|NODE::dir|host:/path */
#include <libc.h>
int main(int argc, char **argv)
{
	struct mnt m;
	char dev[16];
	int i;
	if (argc != 2) {
		fdprintf(2, "usage: umount device|directory\n");
		return 1;
	}
	for (i = 0; getmnt(i, &m) == 0; i++) {
		strcpy(dev, "/dev/");
		diskname(i, dev + 5);
		if (!m.on[0] || (strcmp(argv[1], m.on) && strcmp(argv[1], dev) && strcmp(argv[1], m.from)))
			continue;
		if (umount(i) < 0) {
			perror(argv[1]);
			return 1;
		}
		return 0;
	}
	fdprintf(2, "umount: %s: not mounted\n", argv[1]);
	return 1;
}
