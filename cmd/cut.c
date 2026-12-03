/* cut -c list | -f list [-d char] [file...]; list like 1,3-5,7- */
#include <libc.h>
static struct rd r;
static char l[1000];
static int lo[20], hi[20], n;

static int in(int k)
{
	int i;
	for (i = 0; i < n; i++)
		if (k >= lo[i] && k <= hi[i])
			return 1;
	return 0;
}
static int list(const char *p)
{
	for (n = 0; n < 20; n++, p++) {
		lo[n] = *p == '-' ? 1 : atoi(p);
		while (*p >= '0' && *p <= '9')
			p++;
		hi[n] = lo[n];
		if (*p == '-') {
			hi[n] = *++p >= '0' && *p <= '9' ? atoi(p) : 32767;
			while (*p >= '0' && *p <= '9')
				p++;
		}
		if (lo[n] < 1 || hi[n] < lo[n] || (*p && *p != ','))
			return -1;
		if (!*p) {
			n++;
			return 0;
		}
	}
	return -1;
}
int main(int argc, char **argv)
{
	char d = '\t', *p, *a;
	int i, k, mode = 0, out, rc = 0, c;
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		c = argv[i][1];
		a = argv[i][2] ? argv[i] + 2 : ++i < argc ? argv[i] : "";
		if (c == 'd' && *a)
			d = *a;
		else if ((c != 'c' && c != 'f') || mode || list(a) < 0)
			goto usage;
		else
			mode = c;
	}
	if (!mode)
		goto usage;
	do {
		if (rdopen(&r, i < argc ? argv[i] : NULL) < 0) {
			rc = 1;
			continue;
		}
		while (rdline(&r, l, sizeof l) >= 0) {
			if (mode == 'c') {
				for (p = l, k = 1; *p; p++, k++)
					if (in(k))
						putchar(*p);
			} else if (!strchr(l, d))
				printf("%s", l);
			else
				for (p = l, k = 1, out = 0; ; k++) {
					if (in(k)) {
						if (out++)
							putchar(d);
						while (*p && *p != d)
							putchar(*p++);
					}
					while (*p && *p != d)
						p++;
					if (!*p++)
						break;
				}
			putchar('\n');
		}
		rdclose(&r);
	} while (++i < argc);
	return rc;
usage:
	fdprintf(2, "usage: cut -c list | -f list [-d char] [file...]\n");
	return 1;
}
