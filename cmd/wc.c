#include <libc.h>
int main(int argc, char **argv)
{
	char b[512];
	int i, fd, n, k, in, rc = 0;
	for (i = 1; i < argc || i == 1; i++) {
		unsigned long l = 0, w = 0, c = 0;
		fd = 0;
		if (i < argc && (fd = open(argv[i], O_RDONLY)) < 0) {
			perror(argv[i]);
			rc = 1;
			continue;
		}
		for (in = 0; (n = read(fd, b, sizeof b)) > 0; c += n)
			for (k = 0; k < n; k++) {
				l += b[k] == '\n';
				if (b[k] == ' ' || b[k] == '\n' || b[k] == '\t')
					in = 0;
				else if (!in)
					in = 1, w++;
			}
		printf("%7lu %7lu %7lu %s\n", l, w, c, i < argc ? argv[i] : "");
		if (fd)
			close(fd);
	}
	return rc;
}
