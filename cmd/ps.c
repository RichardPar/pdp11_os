/* ps [-l] [-u user] [-t line]: processes in pid order.
 * States: R running, S sleeping, Z exited but not yet waited for, N starting.
 * Text is shared, so KB summed over processes overstates memory use. */
#include <libc.h>

#define MAX 100
static struct pinfo tab[MAX];
static struct pinfo *ord[MAX];

static char *tty(unsigned t)
{
	static char b[8];
	strcpy(b, t == 0 ? "-" : t == 1 ? "console" : t < 10 ? "tty0" : t < 13 ? "ttyS1" : "ttyp0");
	if (t > 1 && t < 10)
		b[3] = '0' + t - 2;
	else if (t >= 13)
		b[4] = '0' + t - 13;
	else if (t >= 10)
		b[4] = '0' + t - 9;
	return b;
}

int main(int argc, char **argv)
{
	struct passwd pw;
	struct pinfo *p;
	char *line = NULL;
	int i, j, n = 0, l = 0, byuser = 0;
	unsigned uid = 0, last = 65535u;
	unsigned long s;

	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-l"))
			l = 1;
		else if (!strcmp(argv[i], "-t") && i + 1 < argc)
			line = argv[++i];
		else if (!strcmp(argv[i], "-u") && i + 1 < argc) {
			if (!getpwnam(argv[++i], &pw)) {
				fprintf(2, "ps: %s: no such user\n", argv[i]);
				return 1;
			}
			uid = pw.uid;
			byuser = 1;
		} else {
			fprintf(2, "usage: ps [-l] [-u user] [-t line]\n");
			return 1;
		}
	for (i = 0; n < MAX && getproc(i, &tab[n]) == 0; i++) {
		p = &tab[n];
		if (p->state == P_FREE || (byuser && p->uid != uid) ||
		    (line && strcmp(line, tty(p->tty))))
			continue;
		for (j = n++; j > 0 && ord[j - 1]->pid > p->pid; j--)
			ord[j] = ord[j - 1];
		ord[j] = p;
	}
	printf("  PID  PPID USER     TTY     S  KB    TIME %sCOMMAND\n",
	       l ? " PGRP TEXT DATA STACK " : "");
	for (i = 0; i < n; i++) {
		p = ord[i];
		if (p->uid != last) {
			last = p->uid;
			if (!getpwuid(last, &pw))
				strcpy(pw.name, "?");
		}
		s = p->ticks / 60;
		printf("%5u %5u %-8s %-7s %c %3u %4lu:%02lu ", p->pid, p->ppid, pw.name,
		       tty(p->tty), " RSZN"[p->state & 7], p->kbytes, s / 60, s % 60);
		if (l)
			printf("%5u %4u %4u %5u ", p->pgrp, p->tkb, p->dkb, p->skb);
		printf("%.14s\n", p->comm);
	}
	return 0;
}
