/* Public key arithmetic through the crypto accelerator of kek, when there is one (libc's crymodexp and cryec,
 * /dev/crypto: root only).  This is where a TLS handshake spends its time on a PDP-11: the modular exponentiation
 * of RSA, and the point multiplications of ECDHE and of ECDSA.  The host does them in a moment.
 *
 * RSA: br_rsa_public and the PKCS#1 signature check built on it, as BearSSL's i15 ones.  EC: br_ec_impl, which is
 * BearSSL's prime-field i15 one with the three multiplications replaced.  What the device refuses as a bad operand
 * (a point off the curve, a result at infinity, a base not below the modulus) is refused here as BearSSL does, and
 * what it fails to do goes to the software, so the answers are the same either way.  tlsd chooses these if the
 * device says it has the algorithm; pkfall counts the times it did not, for tlsrec. */
#include "inner.h"
#include <errno.h>

int crymodexp(unsigned char *out, const unsigned char *n, int nlen, const unsigned char *e, int elen,
	      const unsigned char *b);
int cryec(int curve, unsigned char *out, int flen, const unsigned char *A, const unsigned char *B,
	  const unsigned char *x, int xlen, const unsigned char *y, int ylen);

int cryecdsa(int curve, int flen, const unsigned char *Q, const unsigned char *hash, int hlen, const unsigned char *r,
	     const unsigned char *s, int rlen);

unsigned pkfall;

static void strip(const unsigned char **p, size_t *len)
{
	while (*len > 0 && **p == 0) {
		(*p)++;
		(*len)--;
	}
}

/* x = x ^ e mod n, in place, as br_rsa_i15_public. */
uint32_t dev_rsa_public(unsigned char *x, size_t xlen, const br_rsa_public_key *pk)
{
	const unsigned char *n = pk->n, *e = pk->e;
	size_t nlen = pk->nlen, elen = pk->elen;
	unsigned char out[BR_MAX_RSA_SIZE >> 3];

	strip(&n, &nlen);
	strip(&e, &elen);
	if (nlen == 0 || nlen > (BR_MAX_RSA_SIZE >> 3) || xlen != nlen || nlen > 512 || elen > 512)
		return br_rsa_i15_public(x, xlen, pk);
	if (!crymodexp(out, n, nlen, e, elen, x)) {
		memcpy(x, out, nlen);
		return 1;
	}
	if (errno == EINVAL)
		return 0;
	pkfall++;
	return br_rsa_i15_public(x, xlen, pk);
}

/* As br_rsa_i15_pkcs1_vrfy. */
uint32_t dev_rsa_pkcs1_vrfy(const unsigned char *x, size_t xlen, const unsigned char *hash_oid, size_t hash_len,
			    const br_rsa_public_key *pk, unsigned char *hash_out)
{
	unsigned char sig[BR_MAX_RSA_SIZE >> 3];

	if (xlen > sizeof sig)
		return 0;
	memcpy(sig, x, xlen);
	if (!dev_rsa_public(sig, xlen, pk))
		return 0;
	return br_rsa_pkcs1_sig_unpad(sig, xlen, hash_oid, hash_len, hash_out);
}

/* ---- elliptic curves ---- */

static br_ec_impl dev_ec;

static int flen_of(int curve)
{
	return curve == BR_EC_secp256r1 ? 32 : curve == BR_EC_secp384r1 ? 48 : curve == BR_EC_secp521r1 ? 66 : 0;
}

/* R = x * A (+ y * B), the answer of the device or, if it fails, of BearSSL's own code: 1, or 0 for an operand it refuses. */
static uint32_t dev_mul(unsigned char *A, size_t len, const unsigned char *x, size_t xlen, int curve)
{
	unsigned char r[133];
	int fl = flen_of(curve);

	if (fl && len == 1 + 2 * (size_t)fl && xlen <= 80) {
		if (!cryec(curve, r, fl, A, 0, x, xlen, 0, 0)) {
			memcpy(A, r, len);
			return 1;
		}
		if (errno == EINVAL)
			return 0;
	}
	pkfall++;
	return br_ec_prime_i15.mul(A, len, x, xlen, curve);
}

static size_t dev_mulgen(unsigned char *R, const unsigned char *x, size_t xlen, int curve)
{
	size_t glen;
	const unsigned char *g = br_ec_prime_i15.generator(curve, &glen);
	int fl = flen_of(curve);

	if (fl && xlen <= 80 && !cryec(curve, R, fl, g, 0, x, xlen, 0, 0))
		return glen;
	pkfall++;
	return br_ec_prime_i15.mulgen(R, x, xlen, curve);
}

static uint32_t dev_muladd(unsigned char *A, const unsigned char *B, size_t len, const unsigned char *x, size_t xlen,
			   const unsigned char *y, size_t ylen, int curve)
{
	unsigned char r[133];
	size_t glen;
	int fl = flen_of(curve);

	if (fl && len == 1 + 2 * (size_t)fl && xlen <= 80 && ylen <= 80) {
		if (!B)
			B = br_ec_prime_i15.generator(curve, &glen);
		if (!cryec(curve, r, fl, A, B, x, xlen, y, ylen)) {
			memcpy(A, r, len);
			return 1;
		}
		if (errno == EINVAL)
			return 0;
	}
	pkfall++;
	return br_ec_prime_i15.muladd(A, B, len, x, xlen, y, ylen, curve);
}

/* BearSSL's i15 curves, with the multiplications done by the device. */
const br_ec_impl *dev_ec_impl(void)
{
	dev_ec = br_ec_prime_i15;
	dev_ec.mul = &dev_mul;
	dev_ec.mulgen = &dev_mulgen;
	dev_ec.muladd = &dev_muladd;
	return &dev_ec;
}

/* ECDSA with a DER signature, as br_ecdsa_i15_vrfy_asn1: the whole check (the inverse of s, the two multiplications and the
 * comparison) is the device's. */
uint32_t dev_ecdsa_vrfy_asn1(const br_ec_impl *impl, const void *hash, size_t hash_len, const br_ec_public_key *pk,
			     const void *sig, size_t sig_len)
{
	unsigned char raw[160];
	size_t rawlen;
	int fl = flen_of(pk->curve);

	if (fl && pk->qlen == 1 + 2 * (size_t)fl && hash_len <= 128 && sig_len <= sizeof raw) {
		memcpy(raw, sig, sig_len);
		rawlen = br_ecdsa_asn1_to_raw(raw, sig_len);
		if (rawlen == 0)
			return 0;
		if (rawlen / 2 <= 80 && !cryecdsa(pk->curve, fl, pk->q, hash, hash_len, raw, raw + rawlen / 2, rawlen / 2))
			return 1;
		if (rawlen / 2 <= 80 && (errno == EACCES || errno == EINVAL))
			return 0;
	}
	pkfall++;
	return br_ecdsa_i15_vrfy_asn1(impl, hash, hash_len, pk, sig, sig_len);
}
