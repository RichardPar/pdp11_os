/* chmod octal file... */
#include <libc.h>
int main(int argc, char **argv)
{
	int i, m, rc = 0;
	if (argc < 3 || (m = octal(argv[1])) < 0) {
		fdprintf(2, "usage: chmod octal-mode file...\n");
		return 1;
	}
	for (i = 2; i < argc; i++)
		if (chmod(argv[i], m) < 0) {
			perror(argv[i]);
			rc = 1;
		}
	return rc;
}
