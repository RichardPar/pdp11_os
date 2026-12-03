#include <libc.h>
int main(int argc, char **argv)
{
	int i = 1, sig = SIGTERM, rc = 0;
	if (argc > 2 && argv[1][0] == '-')
		sig = atoi(argv[i++] + 1);
	if (i >= argc) {
		fdprintf(2, "usage: kill [-signo] pid...\n");
		return 1;
	}
	for (; i < argc; i++)
		if (kill(atoi(argv[i]), sig) < 0) {
			perror(argv[i]);
			rc = 1;
		}
	return rc;
}
