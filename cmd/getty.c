/* Print /etc/issue (\l = line name, \\ = backslash), read a name, run login. */
#include <libc.h>

static void issue(const char *line)
{
	char b[256];
	int fd = open("/etc/issue", O_RDONLY), n, i, esc = 0;

	if (fd < 0) {
		printf("\npdp11_os (%s)\n\n", line);
		return;
	}
	while ((n = read(fd, b, sizeof b)) > 0)
		for (i = 0; i < n; i++)
			if (esc) {
				esc = 0;
				if (b[i] == 'l')
					printf("%s", line);
				else
					putchar(b[i]);
			} else if (b[i] == '\\')
				esc = 1;
			else
				putchar(b[i]);
	close(fd);
}

int main(int argc, char **argv)
{
	char name[32];
	char *av[3];

	for (;;) {
		issue(argc > 1 ? argv[1] : "?");
		printf("login: ");
		if (fdgetline(0, name, sizeof name) < 0)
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
