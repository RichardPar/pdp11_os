#include <libc.h>
int main(int argc, char **argv)
{
	int i, rc = 0;
	for (i = 1; i < argc; i++)
		if (mkdir(argv[i], 0777) < 0) {
			perror(argv[i]);
			rc = 1;
		}
	return rc;
}
