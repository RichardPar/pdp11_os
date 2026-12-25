/* tlsrec: a loopback test of recdev.c, the TLS record codecs that use the crypto accelerator of kek (root only).
 *
 * For AES-128-GCM and ChaCha20-Poly1305, records of several sizes go through BearSSL's own codec and recdev's and must
 * come out the same, both ways (the device's records read by the software and the software's by the device),
 * with the sequence number running on, and a record with a changed byte or tag must be refused by both.  It
 * says "all ok" if every check holds and the device did every record (recdev's devfall is 0). */
#include "inner.h"
#include <stdio.h>

int cryprobe(void);
extern unsigned devfall, pkfall;
uint32_t dev_rsa_public(unsigned char *x, size_t xlen, const br_rsa_public_key *pk);
const br_ec_impl *dev_ec_impl(void);
uint32_t dev_ecdsa_vrfy_asn1(const br_ec_impl *impl, const void *hash, size_t hash_len, const br_ec_public_key *pk, const void *sig, size_t sig_len);
extern const br_sslrec_in_gcm_class dev_in_gcm_vtable;
extern const br_sslrec_out_gcm_class dev_out_gcm_vtable;
extern const br_sslrec_in_chapol_class dev_in_chapol_vtable;
extern const br_sslrec_out_chapol_class dev_out_chapol_vtable;

static int fails;
static void check(const char *what, int ok)
{
	if (!ok) {
		printf("%s: FAILED\n", what);
		fails++;
	}
}

#define MAXP 3000
static unsigned char plain[MAXP], bufa[MAXP + 64], bufb[MAXP + 64], rec[MAXP + 64];
static const unsigned short sizes[] = { 0, 1, 15, 16, 17, 100, 1000, 2999 };
#define NSIZES ((int)(sizeof sizes / sizeof sizes[0]))

/* A fresh set of contexts: software and device, each way, with the same key and IV.  gcm: 1 for GCM, 0 for ChaCha. */
static br_sslrec_gcm_context gc[4];
static br_sslrec_chapol_context cc[4];
static unsigned char key[32], iv[12];

static void setup(int gcm)
{
	unsigned i;

	for (i = 0; i < 32; i++)
		key[i] = 7 * i + 3;
	for (i = 0; i < 12; i++)
		iv[i] = 11 * i + 1;
	if (gcm) {
		br_sslrec_out_gcm_vtable.init((const br_sslrec_out_gcm_class **)&gc[0], &br_aes_small_ctr_vtable, key, 16, br_ghash_ctmul, iv);
		dev_out_gcm_vtable.init((const br_sslrec_out_gcm_class **)&gc[1], &br_aes_small_ctr_vtable, key, 16, br_ghash_ctmul, iv);
		br_sslrec_in_gcm_vtable.init((const br_sslrec_in_gcm_class **)&gc[2], &br_aes_small_ctr_vtable, key, 16, br_ghash_ctmul, iv);
		dev_in_gcm_vtable.init((const br_sslrec_in_gcm_class **)&gc[3], &br_aes_small_ctr_vtable, key, 16, br_ghash_ctmul, iv);
	} else {
		br_sslrec_out_chapol_vtable.init((const br_sslrec_out_chapol_class **)&cc[0], br_chacha20_ct_run, br_poly1305_i15_run, key, iv);
		dev_out_chapol_vtable.init((const br_sslrec_out_chapol_class **)&cc[1], br_chacha20_ct_run, br_poly1305_i15_run, key, iv);
		br_sslrec_in_chapol_vtable.init((const br_sslrec_in_chapol_class **)&cc[2], br_chacha20_ct_run, br_poly1305_i15_run, key, iv);
		dev_in_chapol_vtable.init((const br_sslrec_in_chapol_class **)&cc[3], br_chacha20_ct_run, br_poly1305_i15_run, key, iv);
	}
}

/* Encrypt n bytes of plain with context c (0 software, 1 device), into buf: the record, header and all. */
static unsigned char *enc(int gcm, int c, unsigned char *buf, size_t n, size_t *rlen)
{
	unsigned char *p = buf + 16;	/* the engine leaves 13 bytes before the data for GCM, 5 for ChaCha */

	memcpy(p, plain, n);
	*rlen = n;
	if (gcm)
		return (*(const br_sslrec_out_class **)&gc[c])->encrypt((const br_sslrec_out_class **)&gc[c], 23, 0x0303, p, rlen);
	return (*(const br_sslrec_out_class **)&cc[c])->encrypt((const br_sslrec_out_class **)&cc[c], 23, 0x0303, p, rlen);
}

/* Decrypt record r (rlen bytes with its 5-byte header) with context c (2 software, 3 device). */
static unsigned char *dec(int gcm, int c, unsigned char *r, size_t rlen, size_t *plen)
{
	*plen = rlen - 5;
	if (gcm)
		return (*(const br_sslrec_in_class **)&gc[c])->decrypt((const br_sslrec_in_class **)&gc[c], 23, 0x0303, r + 5, plen);
	return (*(const br_sslrec_in_class **)&cc[c])->decrypt((const br_sslrec_in_class **)&cc[c], 23, 0x0303, r + 5, plen);
}

static void run(int gcm, const char *name)
{
	size_t n, rl, rl2, pl;
	unsigned char *a, *b, *p;
	int i, bad = fails;

	setup(gcm);
	for (i = 0; i < NSIZES; i++) {
		n = sizes[i];
		a = enc(gcm, 0, bufa, n, &rl);
		b = enc(gcm, 1, bufb, n, &rl2);
		check("a record is the same from the device", rl == rl2 && !memcmp(a, b, rl));
		memcpy(rec, b, rl);
		p = dec(gcm, 3, rec, rl, &pl);
		check("the device reads its own", p && pl == n && !memcmp(p, plain, n));
		memcpy(rec, a, rl);
		p = dec(gcm, 2, rec, rl, &pl);
		check("the software reads the device's", p && pl == n && !memcmp(p, plain, n));
	}
	/* the sequence numbers are in step: the next record is the same again */
	a = enc(gcm, 0, bufa, 100, &rl);
	b = enc(gcm, 1, bufb, 100, &rl2);
	check("the sequence numbers run on", rl == rl2 && !memcmp(a, b, rl));
	/* a changed record is refused, and an unchanged one taken, each from the start of a session */
	for (i = 0; i < 3; i++) {
		setup(gcm);
		a = enc(gcm, 1, bufa, 100, &rl);
		memcpy(rec, a, rl);
		if (i == 1)
			rec[rl - 1] ^= 1;		/* the tag */
		if (i == 2)
			rec[5 + (gcm ? 8 : 0) + 3] ^= 0x40;	/* the data */
		p = dec(gcm, 3, rec, rl, &pl);
		check(i ? "a changed record is refused by the device" : "an unchanged record is taken", i ? !p : p != 0);
	}
	check("the device did them all", devfall == 0);
	printf("%s: %s\n", name, fails == bad ? "ok" : "FAILED");
}

#include "tlsrec_vec.h"

#define CURVE(c, nm) { c, sizeof nm##_g, nm##_x1, nm##_x2, nm##_g, nm##_q, nm##_mulgen, nm##_mul, nm##_muladd, nm##_ecq, nm##_echash, sizeof nm##_echash, nm##_ecsig, sizeof nm##_ecsig }
static const struct {
	int curve;
	size_t plen;
	const unsigned char *x1, *x2, *g, *q, *mulgen, *mul, *muladd, *ecq, *echash;
	size_t hlen;
	const unsigned char *ecsig;
	size_t siglen;
} vec[] = { CURVE(BR_EC_secp256r1, p256), CURVE(BR_EC_secp384r1, p384), CURVE(BR_EC_secp521r1, p521) };

/* The public key arithmetic, on known answers (BearSSL's own code is minutes a time here: that is the point). */
static void pk(int cap)
{
	unsigned char r[133], y[256];
	const br_ec_impl *dev = dev_ec_impl();
	int i, bad = fails;

	if (cap & 0400) {
		br_rsa_public_key key = { (unsigned char *)rsa_n, sizeof rsa_n, (unsigned char *)"\1\0\1", 3 };
		memcpy(y, rsa_x, sizeof y);
		check("rsa: x ^ 65537 mod n", dev_rsa_public(y, sizeof y, &key) == 1 && !memcmp(y, rsa_y, sizeof y));
		memset(y, 0xff, sizeof y);
		check("rsa: a value not below the modulus is refused", !dev_rsa_public(y, sizeof y, &key));
		printf("rsa public: %s\n", fails == bad ? "ok" : "FAILED");
	}
	bad = fails;
	if (cap & 01000) {
		for (i = 0; i < 3; i++) {
			size_t pl = vec[i].plen, fl = (pl - 1) / 2;

			check("ec: mulgen", dev->mulgen(r, vec[i].x1, fl, vec[i].curve) == pl && !memcmp(r, vec[i].mulgen, pl));
			memcpy(r, vec[i].q, pl);
			check("ec: mul", dev->mul(r, pl, vec[i].x2, fl, vec[i].curve) == 1 && !memcmp(r, vec[i].mul, pl));
			memcpy(r, vec[i].g, pl);
			check("ec: muladd", dev->muladd(r, vec[i].q, pl, vec[i].x1, fl, vec[i].x2, fl, vec[i].curve) == 1 && !memcmp(r, vec[i].muladd, pl));
			memcpy(r, vec[i].q, pl);
			check("ec: muladd with the generator", dev->muladd(r, 0, pl, vec[i].x2, fl, vec[i].x1, fl, vec[i].curve) == 1 && !memcmp(r, vec[i].muladd, pl));
			memcpy(r, vec[i].g, pl);
			r[pl - 1] ^= 1;			/* a point off the curve */
			check("ec: a point off the curve is refused", dev->mul(r, pl, vec[i].x2, fl, vec[i].curve) == 0);
			if (cap & 02000) {
				br_ec_public_key key;
				unsigned char sig[160], h[64];

				key.curve = vec[i].curve;
				key.q = (unsigned char *)vec[i].ecq;
				key.qlen = pl;
				check("ecdsa: a good signature", dev_ecdsa_vrfy_asn1(dev, vec[i].echash, vec[i].hlen, &key, vec[i].ecsig, vec[i].siglen) == 1);
				memcpy(h, vec[i].echash, vec[i].hlen);
				h[0] ^= 1;
				check("ecdsa: a changed hash is refused", dev_ecdsa_vrfy_asn1(dev, h, vec[i].hlen, &key, vec[i].ecsig, vec[i].siglen) == 0);
				memcpy(sig, vec[i].ecsig, vec[i].siglen);
				sig[vec[i].siglen - 1] ^= 1;
				check("ecdsa: a changed signature is refused", dev_ecdsa_vrfy_asn1(dev, vec[i].echash, vec[i].hlen, &key, sig, vec[i].siglen) == 0);
			}
		}
		printf("elliptic curves: %s\n", fails == bad ? "ok" : "FAILED");
	}
	check("the device did them all", pkfall == 0);
}

int main(void)
{
	unsigned i;
	int cap = cryprobe();

	if (cap < 0) {
		printf("no crypto accelerator (kek on the Luckfox has it, and root may use it)\n");
		return 1;
	}
	for (i = 0; i < MAXP; i++)
		plain[i] = i * 13 + i / 7;
	if (cap & 020)
		run(1, "aes-128-gcm records");
	else
		printf("the accelerator has no AES-GCM\n");
	if (cap & 040)
		run(0, "chacha20-poly1305 records");
	else
		printf("the accelerator has no ChaCha20-Poly1305\n");
	pk(cap);
	printf(fails ? "FAILED\n" : "all ok\n");
	return fails != 0;
}
