/* chown user file... */
#include <libc.h>
int main(int argc, char **argv)
{
	struct passwd p;
	int i, rc = 0;
	if (argc < 3 || !getpwnam(argv[1], &p)) {
		fdprintf(2, "usage: chown user file...\n");
		return 1;
	}
	for (i = 2; i < argc; i++)
		if (chown(argv[i], p.uid, p.gid) < 0) {
			perror(argv[i]);
			rc = 1;
		}
	return rc;
}
