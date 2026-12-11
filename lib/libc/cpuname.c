#include <libc.h>

/* The name of the CPU, as the kernel identified it (b: at least 16 bytes). */
int linehz(void)
{
	struct machinfo m;
	return machinfo(&m) < 0 ? 60 : m.hz;
}

char *cpuname(const struct machinfo *m, char *b)
{
	strcpy(b, "PDP-11");
	if (m->model) {
		b[6] = '/';
		b[7] = '0' + m->model / 10;
		b[8] = '0' + m->model % 10;
		b[9] = 0;
	}
	return b;
}
