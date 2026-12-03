/* tr [-ds] set1 [set2]: translate, -d delete, -s squeeze repeats.
 * Sets: characters, a-z, \n \t \\ \ooo.  set2 is padded with its last. */
#include <libc.h>
static unsigned char s1[256], s2[256], map[256], del[256], sq[256];

static int esc(char **p)
{
	int c = *(*p)++ & 0377, n;
	if (c != '\\' || !**p)
		return c;
	c = *(*p)++ & 0377;
	if (c >= '0' && c <= '7') {
		for (n = c - '0', c = 0; c < 2 && **p >= '0' && **p <= '7'; c++)
			n = n * 8 + *(*p)++ - '0';
		return n & 0377;
	}
	return c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
}
static int set(char *p, unsigned char *s)
{
	int n = 0, a, b;
	while (*p) {
		a = b = esc(&p);
		if (*p == '-' && p[1]) {
			p++;
			b = esc(&p);
		}
		for (; a <= b && n < 256; a++)
			s[n++] = a;
	}
	return n;
}
int main(int argc, char **argv)
{
	static char b[512];
	int d = 0, s = 0, i, k, n, n1, n2 = 0, c, last = -1;
	char *p;
	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
		for (p = argv[i] + 1; *p; p++)
			if (*p == 'd')
				d = 1;
			else if (*p == 's')
				s = 1;
			else
				goto usage;
	if (i >= argc || argc - i > 2 || (argc - i == 1 && !d && !s))
		goto usage;
	n1 = set(argv[i], s1);
	if (i + 1 < argc)
		n2 = set(argv[i + 1], s2);
	for (k = 0; k < 256; k++)
		map[k] = k;
	for (k = 0; k < n1; k++)
		if (d)
			del[s1[k]] = 1;
		else if (n2)
			map[s1[k]] = s2[k < n2 ? k : n2 - 1];
	if (s)
		for (k = 0; k < (n2 ? n2 : n1); k++)
			sq[n2 ? s2[k] : s1[k]] = 1;
	while ((n = read(0, b, sizeof b)) > 0)
		for (k = 0; k < n; k++) {
			c = b[k] & 0377;
			if (del[c])
				continue;
			c = map[c];
			if (sq[c] && c == last)
				continue;
			putchar(last = c);
		}
	return 0;
usage:
	fdprintf(2, "usage: tr [-ds] set1 [set2]\n");
	return 1;
}
