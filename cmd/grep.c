/* grep [-vinclq] pattern [file...].  Patterns: . [a-z] [^a-z] * ^ $ \c */
#include <libc.h>
#define MAXL 1000

static int iflag;

static int low(int c) { return iflag && c >= 'A' && c <= 'Z' ? c + 32 : c; }

/* End of the one-character pattern at p. */
static const char *one(const char *p)
{
	if (*p == '\\' && p[1])
		return p + 2;
	if (*p != '[')
		return p + 1;
	p++;
	if (*p == '^')
		p++;
	if (*p == ']')
		p++;
	while (*p && *p != ']')
		p++;
	return *p ? p + 1 : p;
}
static int hit(const char *p, const char *e, int c)
{
	int not, in = 0, a, b;
	if (!c)
		return 0;
	if (*p == '\\' && p[1])
		return low(p[1]) == low(c);
	if (*p == '.')
		return 1;
	if (*p != '[')
		return low(*p) == low(c);
	p++;
	not = *p == '^';
	p += not;
	for (e--; p < e; p++) {
		a = b = *p & 0377;
		if (p[1] == '-' && p + 2 < e)
			b = (p += 2)[0] & 0377;
		in |= (c & 0377) >= a && (c & 0377) <= b;
		in |= iflag && low(c) >= low(a) && low(c) <= low(b);
	}
	return in != not;
}
static int here(const char *p, const char *s)
{
	const char *e, *t;
	for (;;) {
		if (!*p)
			return 1;
		if (*p == '$' && !p[1])
			return !*s;
		e = one(p);
		if (*e == '*') {
			for (t = s; hit(p, e, *t); t++)
				;
			for (;; t--) {
				if (here(e + 1, t))
					return 1;
				if (t == s)
					return 0;
			}
		}
		if (!hit(p, e, *s))
			return 0;
		p = e;
		s++;
	}
}
static int match(const char *p, const char *s)
{
	if (*p == '^')
		return here(p + 1, s);
	do
		if (here(p, s))
			return 1;
	while (*s++);
	return 0;
}

int main(int argc, char **argv)
{
	static struct rd r;
	static char l[MAXL];
	char *p, *pat;
	int i, v = 0, n = 0, c = 0, lf = 0, q = 0, rc = 1, bad = 0, many;
	long no, cnt;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
		for (p = argv[i] + 1; *p; p++)
			switch (*p) {
			case 'v': v = 1; break;
			case 'i': iflag = 1; break;
			case 'n': n = 1; break;
			case 'c': c = 1; break;
			case 'l': lf = 1; break;
			case 'q': q = 1; break;
			case 'e': i++; goto have;
			default: goto usage;
			}
have:
	if (i >= argc)
		goto usage;
	pat = argv[i++];
	for (p = pat; *p; p = (char *)one(p))
		if (*p == '[' && one(p)[-1] != ']') {
			fdprintf(2, "grep: missing ]\n");
			return 2;
		}
	many = argc - i > 1;
	do {
		if (rdopen(&r, i < argc ? argv[i] : NULL) < 0) {
			bad = 1;
			continue;
		}
		for (no = cnt = 0; rdline(&r, l, sizeof l) >= 0; ) {
			no++;
			if (match(pat, l) == v)
				continue;
			rc = 0;
			cnt++;
			if (q)
				return 0;
			if (lf) {
				printf("%s\n", i < argc ? argv[i] : "-");
				break;
			}
			if (c)
				continue;
			if (many)
				printf("%s:", argv[i]);
			if (n)
				printf("%ld:", no);
			printf("%s\n", l);
		}
		if (c && !lf) {
			if (many)
				printf("%s:", argv[i]);
			printf("%ld\n", cnt);
		}
		rdclose(&r);
	} while (++i < argc);
	return bad ? 2 : rc;
usage:
	fdprintf(2, "usage: grep [-vinclq] pattern [file...]\n");
	return 2;
}
