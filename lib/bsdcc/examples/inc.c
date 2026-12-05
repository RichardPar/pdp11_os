#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "inc.h"
#define SQUARE(x) ((x) * (x))
#if defined(LIMIT) && LIMIT > 3 * 2
#define SIZE LIMIT
#else
#define SIZE 5
#endif

long fact(n) { return n <= 1 ? 1L : n * fact(n - 1); }

main()
{
	char buf[40];
	long x = 1000000L, y = -7L, z;
	unsigned long u = 3000000000;
	int i, s = 0;
	FILE *f;

	for (i = 0; i < SIZE; i++)
		s += SQUARE(i);
	printf("size %d sum %d %s\n", SIZE, s, GREETING);
	z = x * 3; printf("%ld %ld %ld %ld\n", z, x / y, x % y, fact(12));
	z = x; z *= y; printf("%ld ", z); z /= 1000; printf("%ld ", z); z %= 11; printf("%ld\n", z);
	u /= 7; printf("%lu\n", u);
	f = fopen("/tmp/x", "w"); fprintf(f, "%s-%d\n", "file", atoi("42")); fclose(f);
	f = fopen("/tmp/x", "r"); fgets(buf, sizeof(buf), f); fclose(f);
	printf("%d %s", strlen(buf), buf);
	return 0;
}
