#include <libc.h>
int main(void)
{
	struct utmp u;
	int fd = open("/etc/utmp", O_RDONLY);
	while (read(fd, &u, sizeof u) == sizeof u)
		if (u.name[0])
			printf("%-8.8s %-8.8s %.12s\n", u.name, u.line, timestr(u.time) + 4);
	return 0;
}
