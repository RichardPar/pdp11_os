#include <libc.h>
int main(int argc, char **argv)
{
	char pw[64], *av[2], *name = argc > 1 ? argv[1] : "root";
	char home[48], user[24], shell[48], *ev[6], **e;
	struct passwd p;
	if (!getpwnam(name, &p)) {
		fdprintf(2, "su: no such user\n");
		return 1;
	}
	if (getuid() && (getpass("Password: ", pw, sizeof pw) < 0 || !pwcheck(name, pw))) {
		sleep(2);
		fdprintf(2, "su: incorrect\n");
		return 1;
	}
	if (setgid(p.gid) < 0 || setuid(p.uid) < 0)
		return 1;
	av[0] = "sh";
	av[1] = NULL;
	/* Never the caller's PATH: it could point root at their programs. */
	strcat(strcpy(home, "HOME="), p.home);
	strcat(strcpy(user, "USER="), p.name);
	strcat(strcpy(shell, "SHELL="), p.shell);
	ev[0] = home;
	ev[1] = user;
	ev[2] = shell;
	ev[3] = "PATH=/bin";
	ev[4] = NULL;
	for (e = environ; *e; e++)
		if (!strncmp(*e, "TERM=", 5))
			ev[4] = *e;
	ev[5] = NULL;
	execve(p.shell, av, ev);
	perror(p.shell);
	return 1;
}
