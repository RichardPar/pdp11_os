/* nice [-n inc] command [arg ...]: run a command at a lower priority. */
#include <libc.h>

int main(int argc, char **argv)
{
	int inc = 4, i = 1;
	char path[64];

	if (i + 1 < argc && !strcmp(argv[i], "-n")) {
		inc = atoi(argv[i + 1]);
		i += 2;
	}
	if (i >= argc) {
		printf("nice: %d\n", nice(0));
		return 0;
	}
	if (nice(inc) < 0) {
		perror("nice");
		return 1;
	}
	if (strchr(argv[i], '/'))
		execv(argv[i], argv + i);
	else {
		strcpy(path, "/bin/");
		strncat(path, argv[i], sizeof path - 6);
		execv(path, argv + i);
	}
	perror(argv[i]);
	return 1;
}
