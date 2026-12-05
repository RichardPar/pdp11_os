/* Host test of decfp.c against exact arithmetic in __float128:
 *	cc -O2 -DDECFP_HOST test.c decfp.c -lquadmath -lm && ./a.out */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <quadmath.h>

uint32_t decf_add(uint32_t, uint32_t), decf_mul(uint32_t, uint32_t), decf_div(uint32_t, uint32_t);
uint64_t decd_add(uint64_t, uint64_t), decd_mul(uint64_t, uint64_t), decd_div(uint64_t, uint64_t);
int decf_cmp(uint32_t, uint32_t), decd_cmp(uint64_t, uint64_t);
int32_t decf_fix(uint32_t), decd_fix(uint64_t);
uint32_t decf_fromu(uint32_t, int), decd_trunc(uint64_t);
uint64_t decf_extend(uint32_t);

static __float128 val(uint64_t a, int frac)	/* frac: 23 or 55 */
{
	int e = (a >> frac) & 255;
	__float128 v;
	if (!e)
		return 0;
	v = ldexpq((__float128)((a & (((uint64_t)1 << frac) - 1)) | (uint64_t)1 << frac), e - 128 - frac - 1);
	return (a >> (frac + 8)) & 1 ? -v : v;
}

static uint64_t enc(__float128 v, int frac)
{
	int s = v < 0, e;
	__float128 m;
	uint64_t i;
	if (v == 0)
		return 0;
	m = frexpq(fabsq(v), &e);		/* [.5, 1) */
	i = (uint64_t)floorq(ldexpq(m, frac + 1) + 0.5Q);
	if (i >> (frac + 1)) {
		i >>= 1;
		e++;
	}
	e += 128;
	if (e > 255)
		return (uint64_t)s << (frac + 8) | (((uint64_t)1 << (frac + 8)) - 1);
	if (e <= 0)
		return 0;
	return (uint64_t)s << (frac + 8) | (uint64_t)e << frac | (i & (((uint64_t)1 << frac) - 1));
}

static uint64_t rnd(void)
{
	uint64_t r = 0;
	for (int i = 0; i < 5; i++)
		r = r << 15 ^ (rand() & 0x7fff);
	return r;
}

/* near exponents and short fractions find the carries and cancellations */
static uint64_t pick(int frac)
{
	uint64_t f = rnd() & (((uint64_t)1 << frac) - 1);
	int e = rand() % 4 ? 128 + rand() % 61 - 30 : rand() % 256;
	if (rand() % 3 == 0)
		f &= ~(((uint64_t)1 << rand() % frac) - 1);
	if (rand() % 5 == 0)
		f |= ((uint64_t)1 << rand() % frac) - 1;
	return (uint64_t)(rand() & 1) << (frac + 8) | (uint64_t)e << frac | f;
}

static long bad;
static void is(const char *what, uint64_t a, uint64_t b, uint64_t got, uint64_t want)
{
	if (got != want && bad++ < 10)
		printf("%s %llx %llx: %llx, not %llx\n", what, (unsigned long long)a,
		       (unsigned long long)b, (unsigned long long)got, (unsigned long long)want);
}

int main(void)
{
	long n;
	for (n = 0; n < 3000000; n++) {
		uint32_t a = pick(23), b = pick(23);
		__float128 x = val(a, 23), y = val(b, 23);
		is("f+", a, b, decf_add(a, b), enc(x + y, 23));
		is("f*", a, b, decf_mul(a, b), enc(x * y, 23));
		if (y != 0)
			is("f/", a, b, decf_div(a, b), enc(x / y, 23));
		is("fcmp", a, b, decf_cmp(a, b), (x > y) - (x < y));
		if (fabsq(x) < 2e9)
			is("ffix", a, 0, decf_fix(a), (int32_t)x);
		uint32_t u = rnd() >> rand() % 40;
		is("fflt", u, 0, decf_fromu(u, 0), enc(u, 23));

		uint64_t c = pick(55), d = pick(55);
		x = val(c, 55), y = val(d, 55);
		/* a sum of far-apart numbers is not exact even in 113 bits */
		if (abs((int)((c >> 55) & 255) - (int)((d >> 55) & 255)) < 50)
			is("d+", c, d, decd_add(c, d), enc(x + y, 55));
		is("d*", c, d, decd_mul(c, d), enc(x * y, 55));
		if (y != 0)
			is("d/", c, d, decd_div(c, d), enc(x / y, 55));
		is("dcmp", c, d, decd_cmp(c, d), (x > y) - (x < y));
		if (fabsq(x) < 2e9)
			is("dfix", c, 0, decd_fix(c), (int32_t)x);
		is("trunc", c, 0, decd_trunc(c), enc(x, 23));
		is("extend", a, 0, decf_extend(a) ? val(decf_extend(a), 55) == val(a, 23) : val(a, 23) == 0, 1);
	}
	printf("%ld rounds, %ld wrong\n", n, bad);
	return bad != 0;
}
