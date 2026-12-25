/* tlsmm: the assembler br_i15_montymul (pdp/i15_montmul.s) against BearSSL's C one (src/int/i15_montmul.c, built here as
 * ref_i15_montymul), on random moduli of 1 to 40 limbs and some edge cases, the whole result arrays compared.  Then the
 * time of each on a 521-bit modulus, the size of P-521.  It says "all ok" if every result matched. */
#include "inner.h"
#include <stdio.h>
#include <time.h>
#include <libc.h>
#include "tlsrec_vec.h"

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

uint32_t ref_i15_add(uint16_t *a, const uint16_t *b, uint32_t ctl);
uint32_t ref_i15_sub(uint16_t *a, const uint16_t *b, uint32_t ctl);
void ref_ccopy(uint32_t ctl, void *dst, const void *src, size_t len);

/* add, sub and ccopy: random operands (limbs of 15 bits, any length), ctl 0 and 1, results and returns compared */
static void addsub(void)
{
	static uint16_t a1[NL + 2], a2[NL + 2], b[NL + 2];
	static unsigned char c1[200], c2[200], s[200];
	unsigned t, i, len, ctl;
	uint32_t r1, r2;
	for (t = 0; t < 2000; t++) {
		len = 1 + rnd() % NL;
		ctl = rnd() & 1;
		a1[0] = a2[0] = b[0] = len * 15 - rnd() % 15;
		for (i = 1; i <= len; i++) {
			a1[i] = a2[i] = (t % 7 == 0) ? 0x7FFF : rnd() & 0x7FFF;
			b[i] = (t % 11 == 0) ? 0x7FFF : (t % 13 == 0) ? 0 : rnd() & 0x7FFF;
		}
		a1[len + 1] = a2[len + 1] = 0x1234;
		r1 = br_i15_add(a1, b, ctl);
		r2 = ref_i15_add(a2, b, ctl);
		runs++;
		for (i = 0; i <= len + 1; i++)
			if (a1[i] != a2[i]) r1 = r2 + 1;
		if (r1 != r2) { printf("MISMATCH add len %u ctl %u\n", len, ctl); fails++; }
		r1 = br_i15_sub(a1, b, ctl);
		r2 = ref_i15_sub(a2, b, ctl);
		runs++;
		for (i = 0; i <= len + 1; i++)
			if (a1[i] != a2[i]) r1 = r2 + 1;
		if (r1 != r2) { printf("MISMATCH sub len %u ctl %u\n", len, ctl); fails++; }
		/* ccopy at odd and even addresses and lengths */
		{
			unsigned n = rnd() % 130, o1 = rnd() % 3, o2 = rnd() % 3;
			for (i = 0; i < 200; i++) c1[i] = c2[i] = rnd(), s[i] = rnd();
			br_ccopy(ctl, c1 + o1, s + o2, n);
			ref_ccopy(ctl, c2 + o1, s + o2, n);
			runs++;
			for (i = 0; i < 200; i++)
				if (c1[i] != c2[i]) { printf("MISMATCH ccopy n %u %u %u\n", n, o1, o2); fails++; break; }
		}
	}
}

#define CURVE(c, nm) { c, sizeof nm##_g, nm##_x1, nm##_x2, nm##_g, nm##_q, nm##_muladd, nm##_mul, nm##_mulgen, nm##_ecq, nm##_echash, sizeof nm##_echash, nm##_ecsig, sizeof nm##_ecsig }
static const struct {
	int curve;
	size_t plen;
	const unsigned char *x1, *x2, *g, *q, *muladd, *mul, *mulgen, *ecq, *echash;
	size_t hlen;
	const unsigned char *ecsig;
	size_t siglen;
} vec[] = { CURVE(BR_EC_secp256r1, p256), CURVE(BR_EC_secp384r1, p384), CURVE(BR_EC_secp521r1, p521) };

static long ms(void) { struct timespec t; clockget(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000L / 1000L; }

/* BearSSL's software EC (here with the one-pass muladd), on the known answers of tlsrec_vec.h: x1*Q + x2*G, with the
 * generator given and implied, and for P-256 the ECDSA check of a good signature and of a changed hash and signature */
static void ecsw(void)
{
	unsigned char r[133];
	int i;
	for (i = 0; i < 3; i++) {
		size_t pl = vec[i].plen, fl = (pl - 1) / 2;
		long t0 = ms();
		if (i < 2) {
			memcpy(r, vec[i].q, pl);
			runs++;
			if (br_ec_prime_i15.mul(r, pl, vec[i].x2, fl, vec[i].curve) != 1 || memcmp(r, vec[i].mul, pl)) {
				printf("MISMATCH mul curve %d\n", vec[i].curve);
				fails++;
			}
			printf("mul on curve %d: %ld ms\n", vec[i].curve, ms() - t0);
			t0 = ms();
			runs++;
			if (br_ec_prime_i15.mulgen(r, vec[i].x1, fl, vec[i].curve) != pl || memcmp(r, vec[i].mulgen, pl)) {
				printf("MISMATCH mulgen curve %d\n", vec[i].curve);
				fails++;
			}
			printf("mulgen on curve %d: %ld ms\n", vec[i].curve, ms() - t0);
			t0 = ms();
		}
		memcpy(r, vec[i].g, pl);
		runs++;
		if (br_ec_prime_i15.muladd(r, vec[i].q, pl, vec[i].x1, fl, vec[i].x2, fl, vec[i].curve) != 1 || memcmp(r, vec[i].muladd, pl)) {
			printf("MISMATCH muladd curve %d\n", vec[i].curve);
			fails++;
		}
		printf("muladd on curve %d: %ld ms\n", vec[i].curve, ms() - t0);
		if (i == 0) {	/* the comb against the window ladder, scalars at the chunk edges and some at random */
			static const unsigned char ks[][32] = {
				{ [31] = 1 }, { [31] = 2, [30] = 1 }, { [29] = 0x08 }, { [26] = 0x40 }, { [0] = 0x80, [31] = 1 },
				{ 0xdb, 0x3a, 0x77, 0x1c, 0x52, 0x09, 0xe4, 0x8f, 0x31, 0xb6, 0x6d, 0xa2, 0x40, 0x15, 0x9b, 0xcc,
				  0x28, 0x7e, 0xf3, 0x04, 0x91, 0x5a, 0xd7, 0x6e, 0x13, 0xb8, 0x4c, 0xe0, 0x35, 0xa9, 0x82, 0x17 },
				{ 0xff, 0xff, 0xff, 0xff, 0, 0, 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
				  0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x50 }
			};
			unsigned char a1[65], a2[65];
			unsigned q;
			/* the signature check's muladd (A and the generator implied) on the known answer, and against the one-bit one */
			memcpy(a1, vec[0].q, 65);
			runs++;
			t0 = ms();
			if (br_ec_prime_i15.muladd(a1, 0, 65, vec[0].x2, 32, vec[0].x1, 32, vec[0].curve) != 1 || memcmp(a1, vec[0].muladd, 65)) {
				printf("MISMATCH muladd with the generator implied\n");
				fails++;
			}
			printf("muladd with the generator implied: %ld ms\n", ms() - t0);
			for (q = 0; q < 5; q++) {
				memcpy(a1, vec[0].q, 65);
				memcpy(a2, vec[0].q, 65);
				runs++;
				br_ec_prime_i15.muladd(a1, 0, 65, ks[q], 32, ks[(q + 3) % 7], 32, vec[0].curve);
				br_ec_prime_i15.muladd(a2, vec[0].g, 65, ks[q], 32, ks[(q + 3) % 7], 32, vec[0].curve);
				if (memcmp(a1, a2, 65)) {
					printf("MISMATCH wnaf muladd %u\n", q);
					fails++;
				}
			}
			for (q = 0; q < sizeof ks / sizeof ks[0]; q++) {
				br_ec_prime_i15.mulgen(a1, ks[q], 32, vec[0].curve);
				memcpy(a2, vec[0].g, 65);
				br_ec_prime_i15.mul(a2, 65, ks[q], 32, vec[0].curve);
				runs++;
				if (memcmp(a1, a2, 65)) {
					printf("MISMATCH comb scalar %u\n", q);
					fails++;
				}
			}
		}
		if (i == 0) {
			br_ec_public_key key;
			unsigned char sig[160], h[64];
			key.curve = vec[i].curve;
			key.q = (unsigned char *)vec[i].ecq;
			key.qlen = pl;
			runs++;
			t0 = ms();
			if (br_ecdsa_i15_vrfy_asn1(&br_ec_prime_i15, vec[i].echash, vec[i].hlen, &key, vec[i].ecsig, vec[i].siglen) != 1) {
				printf("MISMATCH ecdsa good signature refused\n");
				fails++;
			}
			printf("ecdsa verify: %ld ms\n", ms() - t0);
			memcpy(h, vec[i].echash, vec[i].hlen);
			h[0] ^= 1;
			runs++;
			if (br_ecdsa_i15_vrfy_asn1(&br_ec_prime_i15, h, vec[i].hlen, &key, vec[i].ecsig, vec[i].siglen) != 0) {
				printf("MISMATCH ecdsa changed hash accepted\n");
				fails++;
			}
			memcpy(sig, vec[i].ecsig, vec[i].siglen);
			sig[vec[i].siglen - 1] ^= 1;
			runs++;
			if (br_ecdsa_i15_vrfy_asn1(&br_ec_prime_i15, vec[i].echash, vec[i].hlen, &key, sig, vec[i].siglen) != 0) {
				printf("MISMATCH ecdsa changed signature accepted\n");
				fails++;
			}
		}
	}
}

void pdp_pdouble(uint16_t *P, const uint16_t *p, uint16_t p0i);

/* the doubling, by BearSSL's formulas on the same calls, in C */
static const uint16_t P256[] = { 0x0111, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x003F, 0x0000, 0x0000, 0x0000,
	0x0000, 0x0000, 0x1000, 0x0000, 0x4000, 0x7FFF, 0x7FFF, 0x0001 };
static void cadd(uint16_t *d, const uint16_t *a)
{
	uint32_t ctl = br_i15_add(d, a, 1);
	ctl |= NOT(br_i15_sub(d, P256, 0));
	br_i15_sub(d, P256, ctl);
}
static void csub(uint16_t *d, const uint16_t *a) { br_i15_add(d, P256, br_i15_sub(d, a, 1)); }
static void cmul(uint16_t *d, const uint16_t *a, const uint16_t *b) { br_i15_montymul(d, a, b, P256, 1); }
static void cdouble(uint16_t *P)
{
	uint16_t *Px = P, *Py = P + 37, *Pz = P + 74, t1[37], t2[37], t3[37], t4[37];
	cmul(t1, Pz, Pz);
	memcpy(t2, Px, 38); csub(t2, t1); cadd(t1, Px);
	cmul(t3, t1, t2); memcpy(t1, t3, 38); cadd(t1, t3); cadd(t1, t3);
	cmul(t3, Py, Py); cadd(t3, t3); cmul(t2, Px, t3); cadd(t2, t2);
	cmul(Px, t1, t1); csub(Px, t2); csub(Px, t2);
	cmul(t4, Py, Pz); memcpy(Pz, t4, 38); cadd(Pz, t4);
	csub(t2, Px); cmul(Py, t1, t2); cmul(t4, t3, t3); csub(Py, t4); csub(Py, t4);
}
#include "p256gw.h"
static void dirty(void)
{
	volatile unsigned char junk[2000];
	unsigned i;
	for (i = 0; i < sizeof junk; i++)
		junk[i] = 0x5A + i;
}
static void dbltest(void)
{
	uint16_t a[111], b[111];
	unsigned t, i, k;
	memset(a, 0, sizeof a);
	a[0] = a[37] = a[74] = 0x0111;
	memcpy(b, a, sizeof a);
	cdouble(a);
	dirty();
	pdp_pdouble(b, P256, 1);
	printf("zero: c %x %x asm %x %x\n", a[1], a[2], b[1], b[2]);
	memset(a, 0, sizeof a);
	memcpy(a, p256_gw[0][0], 38);
	memcpy(a + 37, p256_gw[0][1], 38);
	memcpy(a + 74, p256_one, 38);
	memcpy(b, a, sizeof a);
	cdouble(a);
	pdp_pdouble(b, P256, 1);
	for (i = 0; i < 111; i++)
		if (a[i] != b[i] && (i % 37) <= 18) {
			printf("MISMATCH real G: word %u: c %x asm %x\n", i, a[i], b[i]);
			fails++;
			break;
		}
	printf("2G x limbs: c %x %x asm %x %x\n", a[1], a[2], b[1], b[2]);
	for (t = 0; t < 200; t++) {
		memset(a, 0, sizeof a);
		for (k = 0; k < 3; k++) {
			a[37 * k] = 0x0111;
			for (i = 1; i <= 17; i++)
				a[37 * k + i] = (t % 5 == 0 && k == 1) ? 0x7FFF : rnd() & 0x7FFF;
			a[37 * k + 17] %= 0x7FFF;
		}
		memcpy(b, a, sizeof a);
		cdouble(a);
		pdp_pdouble(b, P256, 1);
		runs++;
		for (i = 0; i < 111; i++)
			if (a[i] != b[i] && (i % 37) <= 18) {
				printf("MISMATCH pdouble round %u word %u: c %x asm %x\n", t, i, a[i], b[i]);
				fails++;
				return;
			}
	}
}

int main(int argc, char **argv)
{
	if (argc > 1 && argv[1][0] == 'e' && !argv[1][1]) {
		unsigned char r[65], k;
		unsigned i;
		for (k = 1; k <= 5; k++) {
			memcpy(r, vec[0].g, 65);
			br_ec_prime_i15.mul(r, 65, &k, 1, BR_EC_secp256r1);
			printf("%ux G x = ", k);
			for (i = 1; i < 9; i++) printf("%02x", r[i]);
			printf("\n");
		}
		return 0;
	}
	if (argc > 1 && argv[1][0] == 'd' && !argv[1][1]) {
		dbltest();
		printf(fails ? "FAILED\n" : "all ok\n");
		return fails != 0;
	}
	if (argc > 1) {
		ecsw();
		printf(fails ? "FAILED\n" : "all ok\n");
		return fails != 0;
	}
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
		memcpy(y, x, sizeof y);	/* x * x */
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
		memcpy(y, x, sizeof y);
		one();
		for (i = 1; i <= len; i++)
			x[i] = y[i] = m[i];
		x[1] = y[1] = 0x7FFE;
		one();
	}
	addsub();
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
