/* cluster [-w]: the machines clusterd has found, from /tmp/cluster.
 * -w shows them again every two seconds. */
#include <libc.h>
#include <cluster.h>

static int show(void)
{
	struct clmember t[CL_MAX], *m;
	int n, i;
	if ((n = cl_members(t, CL_MAX)) < 0) {
		dprintf(2, "cluster: clusterd is not running\n");
		return 1;
	}
	printf("%-15s %-15s %-5s %12s %7s %7s %s\n", "NAME", "ADDRESS", "STATE", "UP", "FREE", "PROCS", "RUNS");
	for (i = 0; i < n; i++) {
		long s = t[i].up;
		char up[20], ad[16];
		m = &t[i];
		if (s >= 86400L)
			sprintf(up, "%ldd %ld:%02ld", s / 86400, s / 3600 % 24, s / 60 % 60);
		else
			sprintf(up, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
		sprintf(ad, "%d.%d.%d.%d", m->ip[0], m->ip[1], m->ip[2], m->ip[3]);
		printf("%-15s %-15s %-5s %12s %5uKB %3u/%-3u %s\n", m->name, ad,
		       m->state == CL_SELF ? "self" : m->state == CL_UP ? "up" : "down", up, m->freekb,
		       m->procs, m->nproc, m->exec ? "yes" : "no");
	}
	return 0;
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "-w")) {
		for (;;) {
			printf("\033[H\033[J");
			show();
			flush();
			sleep(2);
		}
	}
	if (argc > 1) {
		dprintf(2, "usage: cluster [-w]\n");
		return 2;
	}
	return show();
}
