#include <libc.h>
int main(void)
{
	struct pinfo p;
	struct passwd pw;
	int i;
	printf("  PID  PPID USER     TTY     S  KB TIME COMMAND\n");
	for (i = 0; getproc(i, &p) == 0; i++) {
		if (p.state == P_FREE)
			continue;
		if (!getpwuid(p.uid, &pw))
			strcpy(pw.name, "?");
		printf("%5u %5u %-8s ", p.pid, p.ppid, pw.name);
		if (p.tty == 0)
			printf("-       ");
		else if (p.tty == 1)
			printf("console ");
		else
			printf("tty%u    ", p.tty - 2);
		printf("%c %3u %4lu %.14s\n", " RSZN"[p.state & 7], p.kbytes, p.ticks / 60, p.comm);
	}
	return 0;
}
