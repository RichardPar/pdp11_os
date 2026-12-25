/* tlsmm: the assembler br_i15_montymul (pdp/i15_montmul.s) against BearSSL's C one (src/int/i15_montmul.c, built here as
 * ref_i15_montymul), on random moduli of 1 to 40 limbs and some edge cases, the whole result arrays compared.  Then the
 * time of each on a 521-bit modulus, the size of P-521.  It says "all ok" if every result matched. */
#include "inner.h"
#include <stdio.h>
#include <time.h>

void ref_i15_montymul(uint16_t *d, const uint16_t *x, const uint16_t *y, const uint16_t *m, uint16_t m0i);

static uint32_t rs = 12345;
static unsigned rnd(void)
{
	rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5;
	return (unsigned)(rs >> 8);
}

#define NL 41
static uint16_t m[NL + 2], x[NL + 2], y[NL + 2], da[NL + 4], dc[NL + 4];
static int fails, runs;

static int one(void)
{
	unsigned len = (m[0] + 15) >> 4, i;
	uint16_t m0i = br_i15_ninv15(m[1]);
	for (i = 0; i < NL + 4; i++)
		da[i] = dc[i] = 0xBEEF;
	ref_i15_montymul(dc, x, y, m, m0i);
	br_i15_montymul(da, x, y, m, m0i);
	runs++;
	for (i = 0; i < len + 4; i++)
		if (da[i] != dc[i]) {
			printf("MISMATCH bits %u limb %u: asm %x c %x\n", m[0], i, da[i], dc[i]);
			fails++;
			return 0;
		}
	return 1;
}

/* a random x < m (top limb below m's) of the modulus's length */
static void rndint(uint16_t *a)
{
	unsigned len = (m[0] + 15) >> 4, i;
	a[0] = m[0];
	for (i = 1; i <= len; i++)
		a[i] = rnd() & 0x7FFF;
	a[len] = m[len] ? rnd() % m[len] : 0;
}

int main(void)
{
	unsigned t, i, len, bits, n;
	for (t = 0; t < 600; t++) {
		bits = 2 + rnd() % (NL * 15 - 2);
		len = (bits + 15) >> 4;
		m[0] = bits;
		for (i = 1; i <= len; i++)
			m[i] = rnd() & 0x7FFF;
		/* the top limb holds (bits - 1) % 15 + 1 bits, the top one set; limbs are 15 bits, the length is (bits + 15) / 16 */
		m[len] = ((bits - 1) % 15 == 14 ? 0x7FFF : (1u << ((bits - 1) % 15 + 1)) - 1) & m[len];
		m[len] |= 1u << ((bits - 1) % 15);
		m[1] |= 1;
		rndint(x);
		rndint(y);
		one();
		if (t % 50 == 0) {
			for (i = 1; i <= len; i++)
				x[i] = y[i] = 0;
			one();
			x[1] = 1;
			one();
			for (i = 1; i <= len; i++)
				y[i] = m[i];
			y[1] &= ~1;
			one();
			for (i = 1; i <= len; i++)
				x[i] = m[i];
			x[1] &= ~1;
			one();
		}
	}
	/* a modulus of all ones, and x, y of all ones below it */
	for (len = 1; len <= 8; len++) {
		m[0] = len * 15;
		x[0] = y[0] = m[0];
		for (i = 1; i <= len; i++)
			m[i] = x[i] = y[i] = 0x7FFF;
		x[1] = y[1] = 0x7FFE;
		one();
	}
	if (fails) {
		printf("%d of %d FAILED\n", fails, runs);
		return 1;
	}
	printf("%d multiplications match\n", runs);
	/* the time: 521 bits, 35 limbs */
	m[0] = 521;
	for (i = 1; i <= 35; i++)
		m[i] = 0x7FFF;
	m[35] = 0x1FF;
	rndint(x);
	rndint(y);
	{
		uint16_t m0i = br_i15_ninv15(m[1]);
		long t0, t1, t2;
		n = 1000;
		t0 = time(0);
		for (t = 0; t < n; t++)
			ref_i15_montymul(dc, x, y, m, m0i);
		t1 = time(0);
		for (t = 0; t < n; t++)
			br_i15_montymul(da, x, y, m, m0i);
		t2 = time(0);
		printf("%u x 521 bits: C %lds, asm %lds\n", n, t1 - t0, t2 - t1);
	}
	printf("all ok\n");
	return 0;
}
