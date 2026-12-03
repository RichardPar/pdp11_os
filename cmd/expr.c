/* expr: 32-bit integer and string expressions, one operator per argument.
 * | & = != < <= > >= + - * / % ( ).  Status 0, 1 if null or zero, 2 error. */
#include <libc.h>

static char **v;
static char buf[40][12];
static int nb;

static void bad(const char *s)
{
	fdprintf(2, "expr: %s\n", s);
	exit(2);
}
static int isnum(const char *s)
{
	if (*s == '-')
		s++;
	if (!*s)
		return 0;
	for (; *s; s++)
		if (*s < '0' || *s > '9')
			return 0;
	return 1;
}
static long num(const char *s)
{
	if (!isnum(s))
		bad("number expected");
	return atol(s);
}
static char *str(long n)
{
	char *p;
	int neg = n < 0;
	unsigned long u = neg ? 0 - (unsigned long)n : (unsigned long)n;
	if (nb >= 40)
		bad("expression too long");
	p = buf[nb++] + 11;
	*p = 0;
	do
		*--p = '0' + (int)(u % 10);
	while (u /= 10);
	if (neg)
		*--p = '-';
	return p;
}
static int null(const char *s) { return !*s || (isnum(s) && atol(s) == 0); }

/* Operators by precedence, loosest first. */
static const char *const ops[5][7] = {
	{ "|" }, { "&" }, { "=", "!=", "<", "<=", ">", ">=" }, { "+", "-" }, { "*", "/", "%" }
};

static char *ev(int level)
{
	char *a, *b;
	long x, y;
	int k, c;

	if (level == 5) {
		if (!(a = *v))
			bad("argument expected");
		v++;
		if (strcmp(a, "("))
			return a;
		a = ev(0);
		if (!*v || strcmp(*v++, ")"))
			bad(") expected");
		return a;
	}
	a = ev(level + 1);
	for (;;) {
		for (k = 0; *v && ops[level][k] && strcmp(*v, ops[level][k]); k++)
			;
		if (!*v || !ops[level][k])
			return a;
		v++;
		b = ev(level + 1);
		if (level == 0)
			a = null(a) ? null(b) ? "0" : b : a;
		else if (level == 1)
			a = null(a) || null(b) ? "0" : a;
		else if (level == 2) {
			if (isnum(a) && isnum(b)) {
				x = atol(a);
				y = atol(b);
				c = x < y ? -1 : x > y;
			} else
				c = strcmp(a, b);
			a = (k == 0 ? c == 0 : k == 1 ? c != 0 : k == 2 ? c < 0 :
			     k == 3 ? c <= 0 : k == 4 ? c > 0 : c >= 0) ? "1" : "0";
		} else {
			x = num(a);
			y = num(b);
			if (level == 4 && k && !y)
				bad("division by zero");
			a = str(level == 3 ? k ? x - y : x + y : k == 0 ? x * y : k == 1 ? x / y : x % y);
		}
	}
}

int main(int argc, char **argv)
{
	char *r;
	(void)argc;
	v = argv + 1;
	r = ev(0);
	if (*v)
		bad("syntax error");
	printf("%s\n", r);
	return null(r);
}
