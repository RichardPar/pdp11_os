/* nohup command [arg ...]: run a command detached from the terminal, so it
 * outlives the login that started it: in a session of its own, deaf to hangup,
 * reading nothing and writing to nohup.out.  Use  nohup command &  */
#include <libc.h>

static void run(char *const *av)
{
	char path[64];

	if (strchr(av[0], '/'))
		execv(av[0], av);
	else {
		strcpy(path, "/bin/");
		strncat(path, av[0], sizeof path - 6);
		execv(path, av);
	}
	perror(av[0]);
	_exit(127);
}

int main(int argc, char **argv)
{
	int fd;

	if (argc < 2) {
		fprintf(stderr, "usage: nohup command [arg ...]\n");
		return 2;
	}
	setsid();		/* no terminal, and no hangup from one */
	signal(SIGHUP, SIG_IGN);
	if (isatty(0) && (fd = open("/dev/null", O_RDONLY)) >= 0) {
		dup2(fd, 0);
		close(fd);
	}
	if (isatty(1)) {
		if ((fd = open("nohup.out", O_WRONLY | O_CREAT | O_APPEND, 0600)) < 0)
			fd = open("/dev/null", O_WRONLY);
		if (fd >= 0) {
			dup2(fd, 1);
			close(fd);
		}
	}
	if (isatty(2))
		dup2(1, 2);
	run(argv + 1);
	return 127;
}
