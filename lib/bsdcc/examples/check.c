/* A self-checking program for cc: prints each wrong result, then a count.
 * int is 16 bits, long 32. */
#include <stdio.h>
#include <string.h>
#include <setjmp.h>

int n, bad;

check(got, want)
long got, want;
{
	n++;
	if (got != want) {
		bad++;
		printf("check %d: got %ld, want %ld\n", n, got, want);
	}
}

struct point { int x, y; };
struct rec { char name[8]; long val; struct rec *next; };
union both { long l; int w[2]; };
struct bits { int a:3; int b:5; int c:8; };
enum colour { RED, GREEN = 5, BLUE };

int grid[4][5];
char *words[] = { "alpha", "beta", "gamma", 0 };
struct point origin = { 3, -4 };
static int hidden = 7;
jmp_buf env;

int add(a, b) int a, b; { return a + b; }
int sub(a, b) int a, b; { return a - b; }
int (*ops[])() = { add, sub };

struct point mkpoint(x, y) int x, y; { struct point p; p.x = x; p.y = y; return p; }
int counter() { static int c; return ++c; }
int ack(m, k) int m, k;
{
	if (m == 0) return k + 1;
	if (k == 0) return ack(m - 1, 1);
	return ack(m - 1, ack(m, k - 1));
}
int dense(i) int i;
{
	switch (i) {
	case 0: return 10;
	case 1: return 11;
	case 2: return 12;
	case 3: return 13;
	case 4: return 14;
	case 5: return 15;
	case 7: return 17;
	}
	return -1;
}
int sparse(i) int i;
{
	switch (i) {
	case -1000: return 1;
	case 0: return 2;
	case 77: return 3;
	case 500: return 4;
	case 9000: return 5;
	case 30000: return 6;
	case 12: return 7;
	case 13000: return 8;
	case 200: return 9;
	case 3: return 10;
	default: return 0;
	}
}
deep(i) int i; { if (i == 0) longjmp(env, 42); deep(i - 1); }
int cmp(a, b) char *a, *b; { return *(int *)a - *(int *)b; }

main()
{
	int i, j, s, v[10];
	unsigned u;
	long l, m;
	unsigned long ul;
	char c, buf[40], *p;
	register int r;
	struct point a, b, *pp;
	struct rec x, y, *rp;
	union both z;
	struct bits f;

	/* int arithmetic */
	i = 1234; j = -77;
	check((long)(i + j), 1157L);
	check((long)(i * 3), 3702L);
	check((long)(i / j), -16L);
	check((long)(i % j), 2L);
	check((long)(j >> 2), -20L);
	check((long)(i << 3), 9872L);
	check((long)(i & 0377), 210L);
	check((long)(i | 1), 1235L);
	check((long)(i ^ 0xff), 1069L);
	check((long)~i, -1235L);
	check((long)-j, 77L);
	check((long)!i, 0L);
	/* unsigned */
	u = 50000;
	check((long)(u / 7), 7142L);
	check((long)(u % 7), 6L);
	check((long)(u >> 1), 25000L);
	check((long)(u > 1), 1L);
	check((long)u, 50000L);
	i = 3;
	check((long)(u >> i), 6250L);
	/* char */
	c = 200;
	check((long)c, -56L);
	check((long)(c & 0377), 200L);
	/* assignment operators */
	i = 10; i += 5; i *= 3; i -= 1; i /= 2; i %= 13; i <<= 4; i >>= 1; i |= 3; i &= 14; i ^= 5;
	check((long)i, 15L);
	i = 5; j = i++ + ++i;
	check((long)(i * 100 + j), 712L);
	/* long */
	l = 100000L; m = -3L;
	check(l * 20000L, 2000000000L);
	check(l * m, -300000L);
	check(l / m, -33333L);
	check(l % m, 1L);
	check(l + m, 99997L);
	check(l - 100001L, -1L);
	check(l << 5, 3200000L);
	check(l >> 3, 12500L);
	check(m >> 1, -2L);
	check((long)(l > m), 1L);
	check((long)(l == 100000L), 1L);
	check((long)(65536L > 1L), 1L);
	l++; --m;
	check(l, 100001L);
	check(m, -4L);
	l = 7; i = -9;
	check(l * i, -63L);
	l = u;
	check(l, 50000L);
	ul = 3000000000L;
	check((long)(ul / 1000L), 3000000L);
	check((long)(ul % 7L), 4L);
	check((long)(ul / 7L) + 1, 428571429L);
	l = -100L;
	check((unsigned long)(l / 7L), -14L);
	i = u / 7;
	check((long)i, 7142L);
	check((long)(int)(u / 7), 7142L);
	check((long)((i & 0377) > 0), 1L);
	check((long)(i & 0377), 230L);
	/* long with unsigned long is unsigned, whichever side */
	ul = 3000000000L; l = 7;
	m = ul / l;  check(m, 428571428L);
	m = ul % l;  check(m, 4L);
	check((long)(ul > l), 1L);
	check((long)(l < ul), 1L);
	check((long)(ul >= l), 1L);
	check((long)(l >= ul), 0L);
	l = -7;
	m = l / ul;  check(m, 1L);
	check((long)(l > ul), 1L);
	check((long)(ul <= l), 1L);
	m = (l + ul) / 2L;  check(m, 1499999996L);
	m = l; m /= ul;  check(m, 1L);
	m = l; m %= ul;  check(m, 1294967289L);
	m = (i > 0 ? ul : l) / 1000L;  check(m, 3000000L);
	l = -100; check(l / 7, -14L);
	z.l = 0x12345678L;
	check((long)z.w[0], 0x1234L);
	check((long)z.w[1], 0x5678L);
	/* arrays and pointers */
	for (i = 0; i < 10; i++) v[i] = i * i;
	for (s = 0, i = 0; i < 10; i++) s += v[i];
	check((long)s, 285L);
	pp = &origin;
	check((long)(pp->x + pp->y), -1L);
	{ int *q = v + 2, *e = &v[9];
	  check((long)(e - q), 7L);
	  check((long)*q++, 4L);
	  check((long)*++q, 16L); }
	for (i = 0; i < 4; i++) for (j = 0; j < 5; j++) grid[i][j] = i * 10 + j;
	check((long)grid[3][4], 34L);
	check((long)*(*(grid + 2) + 1), 21L);
	check((long)sizeof grid, 40L);
	check((long)sizeof(struct rec), 14L);
	/* strings */
	strcpy(buf, words[1]);
	strcat(buf, "-");
	strcat(buf, words[2]);
	check((long)strcmp(buf, "beta-gamma"), 0L);
	check((long)strlen(buf), 10L);
	for (i = 0; words[i]; i++) ;
	check((long)i, 3L);
	for (p = buf, s = 0; *p; ) s += *p++ == 'a';
	check((long)s, 3L);
	sprintf(buf, "%d %u %o %x %ld %c%s|%5d|", -5, u, 64, 255, 123456L, 'z', "ed", 42);
	check((long)strcmp(buf, "-5 50000 100 ff 123456 zed|   42|"), 0L);
	/* structures */
	a = mkpoint(8, 9);
	b = a;
	b.x++;
	check((long)(a.x * 100 + b.x * 10 + b.y), 899L);
	strcpy(x.name, "x"); x.val = 70000L; x.next = &y;
	y.val = -2; y.next = 0;
	for (l = 0, rp = &x; rp; rp = rp->next) l += rp->val;
	check(l, 69998L);
	f.a = 2; f.b = 17; f.c = 99;
	check((long)(f.a + f.b + f.c), 118L);
	/* enum, static, register */
	check((long)(RED + GREEN + BLUE), 11L);
	counter(); counter();
	check((long)counter(), 3L);
	check((long)hidden, 7L);
	for (r = 0, s = 0; r < 100; r++) s += r;
	check((long)s, 4950L);
	/* control flow */
	for (i = 0, s = 0; i < 9; i++) s += dense(i);
	check((long)s, 90L);
	check((long)(sparse(-1000) + sparse(30000) + sparse(3) + sparse(4) + sparse(13000)), 25L);
	i = 0; s = 0;
	do { if (++i == 3) continue; if (i == 8) break; s += i; } while (i < 20);
	check((long)s, 25L);
	i = 0;
again:	if (++i < 50) goto again;
	check((long)i, 50L);
	check((long)(i > 10 ? 1 : 2), 1L);
	check((long)(i < 0 && counter()), 0L);
	check((long)(i > 0 || counter()), 1L);
	check((long)counter(), 4L);
	check((long)(s = 4, s + 1), 5L);
	/* functions */
	check((long)((*ops[0])(40, 2) * 100 + (*ops[1])(40, 2)), 4238L);
	check((long)ack(2, 3), 9L);
	if ((i = setjmp(env)) == 0)
		deep(5);
	check((long)i, 42L);
	v[0] = 5; v[1] = -1; v[2] = 9; v[3] = 0;
	qsort(v, 4, sizeof(int), cmp);
	check((long)(v[0] * 1000 + v[1] * 100 + v[2] * 10 + v[3]), -941L);

	printf("%d checks, %d wrong\n", n, bad);
	return bad != 0;
}
