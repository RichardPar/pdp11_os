#include <libc.h>
int main(int argc, char **argv)
{
	char pw[64], *av[2], *user = argc > 1 ? argv[1] : "root";
	struct passwd p;
	if (!getpwnam(user, &p)) {
		fprintf(2, "su: no such user\n");
		return 1;
	}
	if (getuid() && (getpass("Password: ", pw, sizeof pw) < 0 || !pwcheck(user, pw))) {
		sleep(2);
		fprintf(2, "su: incorrect\n");
		return 1;
	}
	if (setgid(p.gid) < 0 || setuid(p.uid) < 0)
		return 1;
	av[0] = "sh";
	av[1] = NULL;
	execv(p.shell, av);
	perror(p.shell);
	return 1;
}
