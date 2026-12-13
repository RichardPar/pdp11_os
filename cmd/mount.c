/* mount [device directory]
 * mount [-t] 'NODE::dir' directory	another DECnet node's files, served by
 *					/lib/dnmount; -t traces its DAP
 * mount [-t] [-o opts] host:/path dir	a directory another machine exports by
 *					NFS, served by /lib/nfsmount */
#include <libc.h>
int main(int argc, char **argv)
{
	struct mnt m;
	char n[8];
	int i;
	if (argc == 1) {
		for (i = 0; getmnt(i, &m) == 0; i++)
			if (m.from[0])
				printf("%s on %s\n", m.from, m.on);
			else if (m.on[0])
				printf("/dev/%s on %s, %lu blocks\n", diskname(i, n), m.on, m.nblocks);
		return 0;
	}
	if (argc >= 3 && strstr(argv[argc - 2], "::")) {
		argv[0] = "dnmount";
		execv("/lib/dnmount", argv);
		perror("/lib/dnmount");
		return 1;
	}
	if (argc >= 3 && strstr(argv[argc - 2], ":/")) {
		argv[0] = "nfsmount";
		execv("/lib/nfsmount", argv);
		perror("/lib/nfsmount");
		return 1;
	}
	if (argc != 3) {
		fdprintf(2, "usage: mount [device directory]\n"
			    "       mount 'NODE::dir' directory\n"
			    "       mount [-o options] host:/path directory\n");
		return 1;
	}
	if (mount(argv[1], argv[2]) < 0) {
		fdprintf(2, "mount: %s on %s: %s\n", argv[1], argv[2],
			errno == EINVAL ? "no filesystem there (or directory not a full path)" : strerror(errno));
		return 1;
	}
	return 0;
}
