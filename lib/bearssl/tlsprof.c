/* tlsprof: where the time goes in BearSSL's software P-256 point multiplication (ec_prime_i15.c, built here as pf_ec
 * with its big-integer calls counted): the number of calls of each, what one call costs, and the whole multiplication. */
#include "inner.h"
#include <stdio.h>
#include <time.h>

extern const br_ec_impl pf_ec;
unsigned long ca, cs, cm, ce, cd, cz, cx;

uint32_t pf_add(uint16_t *a, const uint16_t *b, uint32_t ctl) { ca++; return br_i15_add(a, b, ctl); }
uint32_t pf_sub(uint16_t *a, const uint16_t *b, uint32_t ctl) { cs++; return br_i15_sub(a, b, ctl); }
void pf_mm(uint16_t *d, const uint16_t *x, const uint16_t *y, const uint16_t *m, uint16_t m0i) { cm++; br_i15_montymul(d, x, y, m, m0i); }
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
	uint16_t a[20], b[20], d[20], p[20];
	extern const uint16_t *pf_p256(void);
	unsigned n;

	memcpy(G, g, glen);
	for (i = 0; i < 32; i++)
		k[i] = 0x5A + i * 7;
	k[0] |= 0x80;
	t0 = time(0);
	pf_ec.mul(G, glen, k, 32, BR_EC_secp256r1);
	t1 = time(0);
	printf("P-256 mul: %lds; calls: montymul %lu add %lu sub %lu encode %lu decode %lu iszero %lu modpow %lu\n",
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
		t0 = time(0);
		for (n = 0; n < 3000; n++) br_i15_montymul(d, a, b, p, m0i);
		t1 = time(0);
		printf("3000 montymul: %lds\n", t1 - t0);
		t0 = time(0);
		for (n = 0; n < 3000; n++) br_i15_add(a, b, 1);
		t1 = time(0);
		printf("3000 add: %lds\n", t1 - t0);
		t0 = time(0);
		for (n = 0; n < 3000; n++) br_i15_sub(a, b, 1);
		t1 = time(0);
		printf("3000 sub: %lds\n", t1 - t0);
	}
	return 0;
}
