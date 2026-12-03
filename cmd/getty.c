#include <libc.h>

int main(int argc, char **argv)
{
	char name[32];
	char *av[3];

	for (;;) {
		fprintf(1, "\r\npdp11_os (%s)\n\nlogin: ", argc > 1 ? argv[1] : "?");
		if (getline(0, name, sizeof name) < 0)
			return 0;
		if (!name[0] || name[0] == '-')
			continue;
		av[0] = "login";
		av[1] = name;
		av[2] = NULL;
		execv("/bin/login", av);
		perror("login");
		return 1;
	}
}
