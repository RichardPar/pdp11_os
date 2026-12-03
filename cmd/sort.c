/* sort [-rnu] [-k field] [file...].  -n by number, -k from that blank-separated
 * field on, -u drop lines that compare equal.  Input beyond memory goes to
 * sorted runs in /tmp, which are then merged. */
#include <libc.h>
#define CAP 24000u
#define LINES 2500
#define RUNS 10
#define MAXL 1000

static char *buf, *ln[LINES], line[MAXL];	/* buf is above the program */
extern char end[];
static struct rd in, run[RUNS];
static char cur[RUNS][MAXL], last[MAXL];
static int nl, nruns, rflag, nflag, uflag, key, any;
static unsigned used;

static void die(const char *s)
{
	fdprintf(2, "sort: %s\n", s);
	exit(1);
}
static const char *skip(const char *s)
{
	int k;
	for (k = 1; k < key; k++) {
		while (*s == ' ' || *s == '\t')
			s++;
		while (*s && *s != ' ' && *s != '\t')
			s++;
	}
	if (key || nflag)
		while (*s == ' ' || *s == '\t')
			s++;
	return s;
}
static int cmp(const char *a, const char *b)
{
	const char *p = skip(a), *q = skip(b);
	long x, y;
	int c;
	if (nflag) {
		x = atol(p);
		y = atol(q);
		c = x < y ? -1 : x > y;
	} else
		c = strcmp(p, q);
	if (!c && !uflag)
		c = strcmp(a, b);
	return rflag ? -c : c;
}
static void heap(void)			/* heapsort: no recursion, no worst case */
{
	int n = nl, i, j, k;
	char *t;
	for (i = n / 2; n > 1; ) {
		if (i > 0)
			t = ln[--i];
		else {
			t = ln[--n];
			ln[n] = ln[0];
			if (n == 1) {
				ln[0] = t;
				return;
			}
		}
		for (j = i; (k = 2 * j + 1) < n; j = k) {
			if (k + 1 < n && cmp(ln[k], ln[k + 1]) < 0)
				k++;
			if (cmp(t, ln[k]) >= 0)
				break;
			ln[j] = ln[k];
		}
		ln[j] = t;
	}
}
static void out(const char *s)
{
	if (uflag && any && !cmp(last, s))
		return;
	any = 1;
	strcpy(last, s);
	printf("%s\n", s);
}

/* Sort what is in memory into a file.  It is unlinked at once, so nothing is
 * left behind whatever happens; the descriptor keeps it. */
static void spill(void)
{
	char name[] = "/tmp/so00000.0", b[512];
	int i, k, n = getpid(), w, r;
	unsigned m = 0;
	if (nruns == RUNS)
		die("too much input");
	for (i = 11; i > 6; i--, n /= 10)
		name[i] = '0' + n % 10;
	name[13] = '0' + nruns;
	unlink(name);
	if ((w = open(name, O_WRONLY | O_CREAT | O_EXCL, 0600)) < 0 ||
	    (r = open(name, O_RDONLY)) < 0)
		die("cannot write in /tmp");
	unlink(name);
	heap();
	for (i = 0; i < nl; i++)
		for (k = 0; ; k++) {
			b[m++] = ln[i][k] ? ln[i][k] : '\n';
			if (m == sizeof b || (i == nl - 1 && !ln[i][k])) {
				if (write(w, b, m) != (int)m)
					die("/tmp is full");
				m = 0;
			}
			if (!ln[i][k])
				break;
		}
	close(w);
	run[nruns].fd = r;
	nruns++;
	nl = used = 0;
}

int main(int argc, char **argv)
{
	int i, k, n, rc = 0;
	char *p;

	buf = end;
	if (brk(end + CAP) < 0)
		die("no memory");
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
		for (p = argv[i] + 1; *p; p++)
			if (*p == 'r')
				rflag = 1;
			else if (*p == 'n')
				nflag = 1;
			else if (*p == 'u')
				uflag = 1;
			else if (*p == 'k') {
				key = atoi(p[1] ? p + 1 : ++i < argc ? argv[i] : "");
				if (key < 1)
					goto usage;
				break;
			} else
				goto usage;
	do {
		if (rdopen(&in, i < argc ? argv[i] : NULL) < 0) {
			rc = 1;
			continue;
		}
		while ((n = rdline(&in, line, sizeof line)) >= 0) {
			if (nl == LINES || used + n + 1 > CAP)
				spill();
			ln[nl++] = strcpy(buf + used, line);
			used += n + 1;
		}
		rdclose(&in);
	} while (++i < argc);
	if (!nruns) {
		heap();
		for (i = 0; i < nl; i++)
			out(ln[i]);
		return rc;
	}
	if (nl)
		spill();
	for (i = 0; i < nruns; i++)
		if (rdline(&run[i], cur[i], MAXL) < 0)
			run[i].fd = -1;
	for (;;) {
		for (k = -1, i = 0; i < nruns; i++)
			if (run[i].fd >= 0 && (k < 0 || cmp(cur[i], cur[k]) < 0))
				k = i;
		if (k < 0)
			return rc;
		out(cur[k]);
		if (rdline(&run[k], cur[k], MAXL) < 0) {
			close(run[k].fd);
			run[k].fd = -1;
		}
	}
usage:
	fdprintf(2, "usage: sort [-rnu] [-k field] [file...]\n");
	return 1;
}
