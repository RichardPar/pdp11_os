/* uniq [-cdu] [file]: adjacent equal lines.  -c counts, -d repeated only,
 * -u unrepeated only. */
#include <libc.h>
static struct rd r;
static char a[1000], b[1000];
int main(int argc, char **argv)
{
	int c = 0, d = 0, u = 0, i, e;
	long n = 1;
	char *p;
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
		for (p = argv[i] + 1; *p; p++)
			if (*p == 'c')
				c = 1;
			else if (*p == 'd')
				d = 1;
			else if (*p == 'u')
				u = 1;
			else {
				fdprintf(2, "usage: uniq [-cdu] [file]\n");
				return 1;
			}
	if (rdopen(&r, i < argc ? argv[i] : NULL) < 0)
		return 1;
	if (rdline(&r, a, sizeof a) < 0)
		return 0;
	do {
		e = rdline(&r, b, sizeof b);
		if (e >= 0 && !strcmp(a, b)) {
			n++;
			continue;
		}
		if (!(d && n == 1) && !(u && n > 1)) {
			if (c)
				printf("%5ld ", n);
			printf("%s\n", a);
		}
		n = 1;
		strcpy(a, b);
	} while (e >= 0);
	return 0;
}
