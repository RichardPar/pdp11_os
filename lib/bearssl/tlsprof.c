/* tlsprof: where the time goes in BearSSL's software P-256 point multiplication (ec_prime_i15.c, built here as pf_ec
 * with its big-integer calls counted): the number of calls of each, what one call costs, and the whole multiplication. */
#include "inner.h"
#include <stdio.h>
#include <time.h>
#include <libc.h>

extern const br_ec_impl pf_ec;
static long ms(void) { struct timespec t; clockget(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }
unsigned long ca, cs, cm, ce, cd, cz, cx;
static long ms(void);
long tm, ta, ts, tx;

uint32_t pf_add(uint16_t *a, const uint16_t *b, uint32_t ctl) { long t0 = ms(); uint32_t r; ca++; r = br_i15_add(a, b, ctl); ta += ms() - t0; return r; }
uint32_t pf_sub(uint16_t *a, const uint16_t *b, uint32_t ctl) { long t0 = ms(); uint32_t r; cs++; r = br_i15_sub(a, b, ctl); ts += ms() - t0; return r; }
void pf_mm(uint16_t *d, const uint16_t *x, const uint16_t *y, const uint16_t *m, uint16_t m0i) { long t0 = ms(); cm++; br_i15_montymul(d, x, y, m, m0i); tm += ms() - t0; }
void pf_enc(void *dst, size_t len, const uint16_t *x) { ce++; br_i15_encode(dst, len, x); }
uint32_t pf_dec(uint16_t *x, const void *s, size_t l, const uint16_t *m) { cd++; return br_i15_decode_mod(x, s, l, m); }
uint32_t pf_isz(const uint16_t *x) { cz++; return br_i15_iszero(x); }
void pf_mp(uint16_t *x, const unsigned char *e, size_t el, const uint16_t *m, uint16_t m0i, uint16_t *t1, uint16_t *t2) { cx++; br_i15_modpow(x, e, el, m, m0i, t1, t2); }

int main(void)
{
	unsigned char G[65], k[32];
	size_t glen, i;
	const unsigned char *g = pf_ec.generator(BR_EC_secp256r1, &glen);
	long t0, t1;
	unsigned n;
	uint16_t a[20], b[20], d[20], p[20], da[20];
	extern const uint16_t *pf_p256(void);

	memcpy(G, g, glen);
	for (i = 0; i < 32; i++)
		k[i] = 0x5A + i * 7;
	k[0] |= 0x80;
	t0 = ms();
	{ long a0 = ms(), a1; for (n = 0; n < 1000; n++) ms(); a1 = ms(); printf("1000 timer reads: %ld ms\n", a1 - a0); }
	t0 = ms();
	pf_ec.mul(G, glen, k, 32, BR_EC_secp256r1);
	t1 = ms();
	printf("inside montymul %ld ms, add %ld, sub %ld (timer reads included)\n", tm, ta, ts);
	printf("P-256 mul: %ld ms; calls: montymul %lu add %lu sub %lu encode %lu decode %lu iszero %lu modpow %lu\n",
		t1 - t0, cm, ca, cs, ce, cd, cz, cx);

	/* one call each, on a 256-bit modulus */
	br_i15_zero(p, 256);
	for (i = 1; i <= 18; i++)
		p[i] = 0x7FFF - i;
	p[17] = 0x7FFF; p[18] &= 1; p[1] |= 1;
	br_i15_zero(a, 256);
	br_i15_zero(b, 256);
	for (i = 1; i <= 17; i++) { a[i] = 0x1234 + i; b[i] = 0x2345 + i; }
	{
		uint16_t m0i = br_i15_ninv15(p[1]);
		t0 = ms();
		for (n = 0; n < 500; n++) br_i15_montymul(d, a, b, p, m0i);
		t1 = ms();
		printf("500 montymul: %ld ms\n", t1 - t0);
		t0 = ms();
		for (n = 0; n < 500; n++) br_i15_add(a, b, 1);
		t1 = ms();
		printf("500 add: %ld ms\n", t1 - t0);
		t0 = ms();
		for (n = 0; n < 500; n++) br_i15_sub(a, b, 1);
		t1 = ms();
		printf("500 sub: %ld ms\n", t1 - t0);
	}
	{
		uint16_t m0i = br_i15_ninv15(p[1]), t1b[20], t2b[20];
		unsigned char e[32];
		for (i = 0; i < 32; i++) e[i] = 0xA5 ^ i;
		t0 = ms();
		br_i15_modpow(d, e, 32, p, m0i, t1b, t2b);
		t1 = ms();
		printf("one modpow, 256-bit exponent: %ld ms\n", t1 - t0);
	}
	{
		unsigned char e[32];
		uint16_t m0i = br_i15_ninv15(p[1]);
		for (i = 0; i < 32; i++) e[i] = 0xA5 ^ i;
		t0 = ms();
		br_i15_decode_mod(d, e, 32, p);
		t1 = ms();
		printf("one decode_mod of 32 bytes: %ld ms\n", t1 - t0);
		t0 = ms();
		for (n = 0; n < 100; n++) { memcpy(da, d, 40); }
		t1 = ms();
		/* a whole double or add, via the code interpreter: time 20 point multiplications by 2 (xlen 1) */
		{
			unsigned char kk = 3;
			unsigned char P[65];
			memcpy(P, G, glen);
			t0 = ms();
			for (n = 0; n < 3; n++) pf_ec.mul(P, glen, &kk, 1, BR_EC_secp256r1), memcpy(P, G, glen);
			t1 = ms();
			printf("3 muls by a 1-byte scalar (4 doublings, 4 adds, set up and inversion): %ld ms\n", t1 - t0);
		}
	}
	{
		static unsigned char x1[216], x2[216];
		t0 = ms();
		for (n = 0; n < 1000; n++) memcpy(x1, x2, 216);
		t1 = ms();
		printf("1000 memcpy of 216 bytes: %ld ms\n", t1 - t0);
		t0 = ms();
		for (n = 0; n < 1000; n++) br_ccopy(n & 1, x1, x2, 216);
		t1 = ms();
		printf("1000 ccopy of 216 bytes: %ld ms\n", t1 - t0);
	}
	{
		static unsigned char buf[4096], tag[16];
		unsigned char key[32] = {1}, iv[12] = {2};
		br_sha256_context sc;
		long t0, t1;
		t0 = ms();
		br_chacha20_ct_run(key, iv, 0, buf, sizeof buf);
		t1 = ms();
		printf("chacha20 of 4096 bytes: %ld ms\n", t1 - t0);
		t0 = ms();
		br_poly1305_i15_run(key, iv, buf, sizeof buf, buf, 16, tag, br_chacha20_ct_run, 1);
		t1 = ms();
		printf("chacha20-poly1305 seal of 4096 bytes: %ld ms\n", t1 - t0);
		t0 = ms();
		br_sha256_init(&sc);
		br_sha256_update(&sc, buf, sizeof buf);
		br_sha256_out(&sc, tag);
		t1 = ms();
		printf("sha256 of 4096 bytes: %ld ms\n", t1 - t0);
	}
	return 0;
}
