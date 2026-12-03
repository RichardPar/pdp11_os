#include <libc.h>
int main(int argc, char **argv)
{
	int i, fd, rc = 0;
	if (argc == 1)
		return copyfd(0, 1) < 0;
	for (i = 1; i < argc; i++) {
		if ((fd = open(argv[i], O_RDONLY)) < 0 || copyfd(fd, 1) < 0) {
			perror(argv[i]);
			rc = 1;
		}
		close(fd);
	}
	return rc;
}
