/* malloc and the rest of <stdlib.h>. */
#include <libc.h>
#include <ctype.h>

/* ---- numbers ---- */

unsigned long strtoul(const char *s, char **e, int base)
{
	const char *p = s;
	unsigned long v = 0;
	int neg = 0, d, any = 0;
	while (isspace((unsigned char)*p))
		p++;
	if (*p == '-' || *p == '+')
		neg = *p++ == '-';
	if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && isxdigit((unsigned char)p[2]))
		p += 2, base = 16;
	else if (base == 0)
		base = *p == '0' ? 8 : 10;
	for (;; p++, any = 1) {
		if (*p >= '0' && *p <= '9')
			d = *p - '0';
		else if (*p >= 'a' && *p <= 'z')
			d = *p - 'a' + 10;
		else if (*p >= 'A' && *p <= 'Z')
			d = *p - 'A' + 10;
		else
			break;
		if (d >= base)
			break;
		v = v * base + d;
	}
	if (e)
		*e = (char *)(any ? p : s);
	return neg ? -v : v;
}
long strtol(const char *s, char **e, int base) { return (long)strtoul(s, e, base); }
int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }

/* Shell sort, swapping bytes: small and no recursion. */
void qsort(void *b, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
	char *a = b, *p, *q, t;
	size_t gap, i, j, k;
	for (gap = n / 2; gap; gap /= 2)
		for (i = gap; i < n; i++)
			for (j = i; j >= gap; j -= gap) {
				p = a + (j - gap) * size;
				q = a + j * size;
				if (cmp(p, q) <= 0)
					break;
				for (k = 0; k < size; k++)
					t = p[k], p[k] = q[k], q[k] = t;
			}
}

void *bsearch(const void *key, const void *b, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
	const char *a = b;
	size_t lo = 0, hi = n, m;
	int c;
	while (lo < hi) {
		m = (lo + hi) / 2;
		if (!(c = cmp(key, a + m * size)))
			return (void *)(a + m * size);
		if (c < 0)
			hi = m;
		else
			lo = m + 1;
	}
	return 0;
}

/* ---- the environment ---- */

static int own;		/* environ is ours to free */

int unsetenv(const char *name)
{
	char **e, **d;
	size_t n = strlen(name);
	for (e = d = environ; *e; e++)
		if (strncmp(*e, name, n) || (*e)[n] != '=')
			*d++ = *e;
	*d = 0;
	return 0;
}

int setenv(const char *name, const char *val, int over)
{
	char **e, **ne, *s;
	int n = 0;
	if (!name || !*name || strchr(name, '=')) {
		errno = EINVAL;
		return -1;
	}
	if (getenv(name)) {
		if (!over)
			return 0;
		unsetenv(name);
	}
	if (!(s = malloc(strlen(name) + strlen(val) + 2)))
		return -1;
	strcpy(s, name);
	strcat(s, "=");
	strcat(s, val);
	for (e = environ; *e; e++)
		n++;
	if (!(ne = malloc((n + 2) * sizeof *ne))) {
		free(s);
		return -1;
	}
	memcpy(ne, environ, n * sizeof *ne);
	ne[n] = s;
	ne[n + 1] = 0;
	if (own)
		free(environ);
	environ = ne;
	own = 1;
	return 0;
}

/* ---- getopt ---- */

char *optarg;
int optind = 1, opterr = 1, optopt;

int getopt(int argc, char *const *argv, const char *opts)
{
	static int at = 1;
	const char *o;
	int c;
	if (at == 1) {
		if (optind >= argc || argv[optind][0] != '-' || !argv[optind][1])
			return -1;
		if (!strcmp(argv[optind], "--")) {
			optind++;
			return -1;
		}
	}
	c = argv[optind][at++];
	if (c == ':' || !(o = strchr(opts, c))) {
		optopt = c;
		if (opterr && *opts != ':')
			fprintf(stderr, "%s: unknown option -%c\n", argv[0], c);
		if (!argv[optind][at])
			optind++, at = 1;
		return '?';
	}
	if (o[1] == ':') {
		if (argv[optind][at])
			optarg = &argv[optind++][at];
		else if (++optind >= argc) {
			optopt = c;
			if (opterr && *opts != ':')
				fprintf(stderr, "%s: -%c needs a value\n", argv[0], c);
			at = 1;
			return *opts == ':' ? ':' : '?';
		} else
			optarg = argv[optind++];
		at = 1;
	} else if (!argv[optind][at])
		optind++, at = 1;
	return c;
}
