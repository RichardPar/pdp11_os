/* a workout for the compiler, assembler and linker: no cpp, so no includes */
struct point { int x, y; char name[4]; };
struct point pts[3] = { { 1, 2, "ab" }, { 30, 40, "cd" }, { -5, 6, "ef" } };
int total;
static int squares[20];
char buffer[40];
long big = 100000;
int twice(), thrice();
int (*table[2])() = { twice, thrice };

twice(n) { return n * 2; }
thrice(n) { return n * 3; }
fib(n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

kind(c)
{
	switch (c) {
	case 'a': case 'e': case 'i': case 'o': case 'u':
		return 1;
	case ' ':
		return 2;
	case '0': case '1': case '2': case '3': case '4':
		return 3;
	}
	return 0;
}

main(argc, argv)
char **argv;
{
	register int i, n;
	register char *p, *q;
	struct point *pp;
	unsigned u;
	long l;
	int counts[4];

	for (i = 0; i < 20; i++)
		squares[i] = i * i;
	n = 0;
	i = 20;
	while (--i >= 0)
		n += squares[i];
	printf("sum of squares %d\n", n);
	for (pp = pts; pp < &pts[3]; pp++) {
		total += pp->x * pp->y;
		printf("%s(%d,%d) ", pp->name, pp->x, pp->y);
	}
	printf("total %d\n", total);
	for (p = "the quick brown fox 0123", q = buffer; *q++ = *p++;)
		;
	for (i = 0; i < 4; i++)
		counts[i] = 0;
	for (p = buffer; *p; p++)
		counts[kind(*p)]++;
	printf("%s: %d %d %d %d\n", buffer, counts[0], counts[1], counts[2], counts[3]);
	printf("fib %d, table %d %d\n", fib(15), (*table[0])(21), (*table[1])(21));
	u = 50000;
	n = -1234;
	printf("%u %u %d %d %d %o\n", u / 7, u >> 3, n / 7, n % 7, n >> 2, ~n & 0777);
	l = big + 23456;
	l += argc;
	printf("long %ld %ld %d\n", l, -l, l > big && l != 0);
	return (total & 077);
}
