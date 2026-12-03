#include <libc.h>

int system(const char *cmd)
{
	int pid, st, w;
	if (!cmd)
		return 1;
	if (__stdio_flush)
		__stdio_flush();
	if ((pid = fork()) < 0)
		return -1;
	if (!pid) {
		execl("/bin/sh", "sh", "-c", cmd, (char *)0);
		_exit(127);
	}
	while ((w = wait(&st)) != pid)
		if (w < 0)
			return -1;
	return st;
}

