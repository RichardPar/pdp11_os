#include <libc.h>

static void late(int s)
{
	(void)s;
	fprintf(1, "\ntimed out\n");
	_exit(1);
}

int main(int argc, char **argv)
{
	static const char *const names[] = { "console", "tty0", "tty1", "tty2", "tty3",
		"tty4", "tty5", "tty6", "tty7", "ttyS1", "ttyS2", "ttyS3",
		"ttyp0", "ttyp1", "ttyp2", "ttyp3" };
	char pw[64], dev[24], arg0[24], *av[2];
	char home[48], user[24], shell[48], *ev[6];
	struct passwd p;
	struct stat st;
	struct utmp u;
	int fd, m, ok;

	if (getuid() != 0) {		/* only getty runs this */
		fprintf(2, "login: log out first\n");
		return 1;
	}
	if (argc < 2)
		return 1;
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGALRM, late);
	alarm(60);
	if (getpass("Password: ", pw, sizeof pw) < 0)
		return 1;
	ok = pwcheck(argv[1], pw) & getpwnam(argv[1], &p);
	memset(pw, 0, sizeof pw);
	if (!ok) {
		fprintf(1, "Login incorrect\n");
		sleep(2);
		return 1;
	}
	alarm(0);
	if (fstat(0, &st) < 0 || st.st_rdev >> 8 != 1 || (m = st.st_rdev & 0377) > 15)
		return 1;
	strcpy(dev, "/dev/");
	strcat(dev, names[m]);
	chown(dev, p.uid, p.gid);
	chmod(dev, 0600);
	if ((fd = open("/etc/utmp", O_WRONLY)) >= 0) {
		strncpy(u.name, p.name, sizeof u.name);
		strncpy(u.line, names[m], sizeof u.line);
		u.time = time();
		lseek(fd, (long)m * sizeof u, 0);
		write(fd, &u, sizeof u);
		close(fd);
	}
	if (setgid(p.gid) < 0 || setuid(p.uid) < 0)
		return 1;
	if (chdir(p.home) < 0) {
		fprintf(1, "No home directory; using /\n");
		chdir("/");
	}
	if ((fd = open("/etc/motd", O_RDONLY)) >= 0) {
		copyfd(fd, 1);
		close(fd);
	}
	signal(SIGINT, SIG_DFL);
	signal(SIGQUIT, SIG_DFL);
	signal(SIGALRM, SIG_DFL);
	strcpy(arg0, "-");
	strncpy(arg0 + 1, basename(p.shell), 20);
	arg0[21] = 0;
	av[0] = arg0;
	av[1] = NULL;
	strcat(strcpy(home, "HOME="), p.home);
	strcat(strcpy(user, "USER="), p.name);
	strcat(strcpy(shell, "SHELL="), p.shell);
	ev[0] = home;
	ev[1] = user;
	ev[2] = shell;
	ev[3] = "PATH=/bin";
	ev[4] = "TERM=vt100";
	ev[5] = NULL;
	execve(p.shell, av, ev);
	perror(p.shell);
	return 1;
}
