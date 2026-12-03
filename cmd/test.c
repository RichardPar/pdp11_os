/* test expression, or [ expression ]: exit status 0 if true, 1 if false.
 * -e -f -d -s -r -w -x file; -n -z string; = != ; -eq -ne -lt -le -gt -ge;
 * ! not, -a and, -o or, ( ) grouping. */
#include <libc.h>

static char **v;
static int n, i;

static void bad(const char *s)
{
	fdprintf(2, "test: %s\n", s);
	exit(2);
}

static int file(int op, const char *p)
{
	struct stat st;
	int m, sh;
	if (stat(p, &st) < 0)
		return 0;
	m = st.st_mode;
	switch (op) {
	case 'e': return 1;
	case 'f': return (m & S_IFMT) == S_IFREG;
	case 'd': return (m & S_IFMT) == S_IFDIR;
	case 's': return st.st_size > 0;
	case 'x':
		if (geteuid() == 0)
			return (m & S_IFMT) == S_IFDIR || (m & 0111) != 0;
		break;
	default:
		if (geteuid() == 0)
			return 1;
	}
	sh = geteuid() == st.st_uid ? 6 : getgid() == st.st_gid ? 3 : 0;
	return m >> sh & (op == 'r' ? 4 : op == 'w' ? 2 : 1) ? 1 : 0;
}

static long num(const char *s)
{
	const char *p = s + (*s == '-');
	if (!*p)
		bad("number expected");
	for (; *p; p++)
		if (*p < '0' || *p > '9')
			bad("number expected");
	return atol(s);
}

static int or(void);

static int prim(void)
{
	static const char *const ops[] = { "=", "!=", "-eq", "-ne", "-lt", "-le", "-gt", "-ge" };
	char *a, *b;
	long x, y;
	int k, r;

	if (i >= n)
		bad("argument expected");
	a = v[i];
	if (i + 2 < n)				/* a binary operator comes first */
		for (k = 0; k < 8; k++)
			if (!strcmp(v[i + 1], ops[k])) {
				b = v[i + 2];
				i += 3;
				if (k < 2)
					return !strcmp(a, b) == !k;
				x = num(a);
				y = num(b);
				return k == 2 ? x == y : k == 3 ? x != y : k == 4 ? x < y :
				       k == 5 ? x <= y : k == 6 ? x > y : x >= y;
			}
	i++;
	if (i < n && !strcmp(a, "!"))
		return !prim();
	if (i < n && !strcmp(a, "(")) {
		r = or();
		if (i >= n || strcmp(v[i++], ")"))
			bad(") expected");
		return r;
	}
	if (i < n && a[0] == '-' && a[1] && !a[2]) {
		if (a[1] == 'n' || a[1] == 'z')
			return !*v[i++] == (a[1] == 'z');
		if (strchr("efdsrwx", a[1]))
			return file(a[1], v[i++]);
	}
	return *a != 0;
}
static int and(void)
{
	int r = prim();
	while (i < n && !strcmp(v[i], "-a"))
		i++, r &= prim();
	return r;
}
static int or(void)
{
	int r = and();
	while (i < n && !strcmp(v[i], "-o"))
		i++, r |= and();
	return r;
}

int main(int argc, char **argv)
{
	int r;
	v = argv + 1;
	n = argc - 1;
	if (!strcmp(basename(argv[0]), "[") && (n < 1 || strcmp(v[--n], "]")))
		bad("] expected");
	if (!n)
		return 1;
	r = or();
	if (i < n)
		bad("extra argument");
	return !r;
}
