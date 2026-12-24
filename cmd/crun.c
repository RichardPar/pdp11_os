/* crun [-n node | -r] command [argument ...]: run a command on another
 * machine of the cluster, as you.  Its input, output and errors are yours.
 * Without -n it is the machine with most room (-r: not this one).  A
 * command without a / is looked for in /bin there.  The exit status is its.
 * Set-user-ID root, to read the key of /etc/cluster: see cluster(5). */
#include <libc.h>
#include <cluster.h>

int main(int argc, char **argv)
{
	char *node = 0, path[64], *av[32];
	int pid, st, i = 1;

	while (i < argc && argv[i][0] == '-' && argv[i][1]) {
		if (!strcmp(argv[i], "-n") && i + 1 < argc)
			node = argv[++i];
		else if (!strcmp(argv[i], "-r"))
			node = "other";
		else
			break;
		i++;
	}
	if (i >= argc || argc - i > 31) {
		dprintf(2, "usage: crun [-n node | -r] command [argument ...]\n");
		return 2;
	}
	memcpy(av, argv + i, (argc - i) * sizeof *av);
	av[argc - i] = 0;
	if (!strchr(av[0], '/')) {
		snprintf(path, sizeof path, "/bin/%s", av[0]);
		av[0] = path;
	}
	if ((pid = rexec(node, av, 0, 1, 2)) < 0) {
		dprintf(2, "crun: %s: %s\n", node ? node : "any", strerror(errno));
		return 255;
	}
	while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
		;
	return WIFEXITED(st) ? WEXITSTATUS(st) : 255;
}
