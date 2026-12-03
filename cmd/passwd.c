/* Change a password.  Set-uid root. */
#include <libc.h>

int main(int argc, char **argv)
{
	struct passwd me;
	char pw[64];

	if (!getpwuid(getuid(), &me)) {
		fdprintf(2, "passwd: who are you?\n");
		return 1;
	}
	if (argc > 1) {
		if (getuid() && strcmp(argv[1], me.name)) {
			fdprintf(2, "passwd: not permitted\n");
			return 1;
		}
		if (!getpwnam(argv[1], &me)) {
			fdprintf(2, "passwd: no such user\n");
			return 1;
		}
	}
	if (getuid() && (getpass("Old password: ", pw, sizeof pw) < 0 || !pwcheck(me.name, pw))) {
		fdprintf(2, "passwd: incorrect\n");
		return 1;
	}
	if (newpass(me.name) < 0)
		return 1;
	printf("password changed\n");
	return 0;
}
