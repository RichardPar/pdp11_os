/* Fixed-string search. */
#include <libc.h>
int main(int argc, char **argv)
{
	char l[512], *p;
	int i, fd, n, rc = 1;
	if (argc < 2) {
		fprintf(2, "usage: grep string [file...]\n");
		return 2;
	}
	n = strlen(argv[1]);
	for (i = 2; i < argc || i == 2; i++) {
		fd = 0;
		if (i < argc && (fd = open(argv[i], O_RDONLY)) < 0) {
			perror(argv[i]);
			continue;
		}
		while (getline(fd, l, sizeof l) >= 0)
			for (p = l; ; p++) {
				if (!strncmp(p, argv[1], n)) {
					if (argc > 3)
						printf("%s:", argv[i]);
					printf("%s\n", l);
					rc = 0;
					break;
				}
				if (!*p)
					break;
			}
		if (fd)
			close(fd);
	}
	return rc;
}
