/* Process 1: one login per line of /etc/ttys; reaps orphans; syncs. */
#include <libc.h>

#define MAX 16
static char dev[MAX][16];
static int pid[MAX], n;

static void start(int i)
{
	char path[24];
	char *av[3];
	int fd;

	if ((pid[i] = fork()) != 0)
		return;
	setpgrp();
	strcpy(path, "/dev/");
	strcat(path, dev[i]);
	chown(path, 0, 0);
	chmod(path, 0600);
	if ((fd = open(path, O_RDWR)) < 0) {
		sleep(10);
		_exit(1);
	}
	dup2(fd, 0);
	dup2(fd, 1);
	dup2(fd, 2);
	if (fd > 2)
		close(fd);
	av[0] = "getty";
	av[1] = dev[i];
	av[2] = NULL;
	execv("/etc/getty", av);
	_exit(1);
}

/* Finish or undo a password file update cut short by a crash. */
static void recover(char *path)
{
	char t[32];
	strcpy(t, path);
	strcat(t, ".old");
	link(t, path);		/* fails harmlessly if path exists */
	unlink(t);
	strcpy(t, path);
	strcat(t, ".new");
	unlink(t);
}

/* Is the hardware behind this line fitted? */
static int exists(const char *name)
{
	char path[24];
	int fd;
	strcpy(path, "/dev/");
	strcat(path, name);
	if ((fd = open(path, O_RDWR | O_NDELAY)) < 0)
		return 0;
	close(fd);
	return 1;
}

/* Run a program on the console, as a session of its own so that ^C works. */
static void run(const char *path, char **av)
{
	int p, fd;
	if ((p = fork()) == 0) {
		setpgrp();
		if ((fd = open("/dev/console", O_RDWR)) < 0)
			_exit(1);
		dup2(fd, 0);
		dup2(fd, 1);
		dup2(fd, 2);
		if (fd > 2)
			close(fd);
		execv(path, av);
		_exit(1);
	}
	if (p > 0)
		while (wait(NULL) != p)
			;
}

static void logout(int i)
{
	struct utmp u;
	struct stat st;
	char path[24];
	int fd;
	strcpy(path, "/dev/");
	strcat(path, dev[i]);
	if (stat(path, &st) < 0 || (fd = open("/etc/utmp", O_WRONLY)) < 0)
		return;
	memset(&u, 0, sizeof u);
	lseek(fd, (long)(st.st_rdev & 0377) * sizeof u, 0);
	write(fd, &u, sizeof u);
	close(fd);
}

int main(void)
{
	static char *ck[] = { "fsck", "-p", "/dev/root", NULL };
	static char *rs[] = { "resizefs", "-p", "/dev/root", NULL };
	static char *rc[] = { "sh", "/etc/rc", NULL };
	int fd, i, p;

	umask(022);
	run("/bin/fsck", ck);	/* first: needs only init and itself running */
	run("/bin/resizefs", rs);	/* a new MSCP disk grows to fit its drive, once */
	recover("/etc/passwd");
	recover("/etc/shadow");
	close(open("/etc/utmp", O_WRONLY | O_CREAT | O_TRUNC, 0644));
	if (fork() == 0)
		for (;;) {
			sleep(30);
			sync();
		}
	if ((fd = open("/etc/rc", O_RDONLY)) >= 0) {
		close(fd);
		run("/bin/sh", rc);
	}
	if ((fd = open("/etc/ttys", O_RDONLY)) >= 0) {
		while (n < MAX && fdgetline(fd, dev[n], sizeof dev[n]) >= 0)
			if (dev[n][0] && dev[n][0] != '#' && exists(dev[n]))
				n++;
		close(fd);
	}
	for (i = 0; i < n; i++)
		start(i);
	for (;;) {
		if ((p = wait(NULL)) < 0) {
			sleep(1);
			continue;
		}
		for (i = 0; i < n; i++)
			if (pid[i] == p) {
				kill(-p, SIGHUP);
				logout(i);
				start(i);
			}
	}
}
