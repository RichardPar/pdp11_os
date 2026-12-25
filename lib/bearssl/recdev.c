/* TLS records through the crypto accelerator of kek, when there is one (libc's cryaead, /dev/crypto: root only).
 *
 * These are BearSSL's AES-GCM and ChaCha20-Poly1305 record codecs (ssl_rec_gcm.c, ssl_rec_chapol.c) with the
 * work of one record done by one device call, tag and all, in place.  They are made by calling the software codecs
 * to set the context up, and then taking the vtable: a record the device will not do goes to the software, so
 * what is on the wire is the same either way.  tlsd chooses them if the device says it has the algorithm.
 *
 * Only GCM keeps no key in its context (it holds a key schedule), so GCM's is kept here: one session at a time,
 * one key each way. */
#include "inner.h"
#include <errno.h>

int cryaead(int alg, int decrypt, void *dst, const void *src, unsigned n, const unsigned char *key, int keylen,
	    const unsigned char *nonce, const void *aad, unsigned aadlen, unsigned char *tag);

unsigned devfall;	/* records the device would not do, left to the software: tlsrec checks it is 0 */

static void header(unsigned char *h, uint64_t seq, int type, unsigned version, size_t len)
{
	br_enc64be(h, seq);
	h[8] = (unsigned char)type;
	br_enc16be(h + 9, version);
	br_enc16be(h + 11, len);
}

#ifdef TLS_GCM
static unsigned char gkey[2][16];	/* in, out */

static int gcm_check(const br_sslrec_gcm_context *cc, size_t rlen)
{
	return br_sslrec_in_gcm_vtable.inner.check_length((const br_sslrec_in_class *const *)cc, rlen);
}

static void gcm_max(const br_sslrec_gcm_context *cc, size_t *start, size_t *end)
{
	br_sslrec_out_gcm_vtable.inner.max_plaintext((const br_sslrec_out_class *const *)cc, start, end);
}

static unsigned char *gcm_dec(br_sslrec_gcm_context *cc, int type, unsigned version, void *data, size_t *dlen)
{
	unsigned char *buf = (unsigned char *)data + 8, h[13], nonce[12];
	size_t len = *dlen - 24;

	header(h, cc->seq, type, version, len);
	memcpy(nonce, cc->iv, 4);
	memcpy(nonce + 4, data, 8);
	if (!cryaead(4, 1, buf, buf, len, gkey[0], 16, nonce, h, 13, buf + len)) {
		cc->seq++;
		*dlen = len;
		return buf;
	}
	if (errno == EACCES) {
		cc->seq++;
		return NULL;
	}
	devfall++;
	return br_sslrec_in_gcm_vtable.inner.decrypt((const br_sslrec_in_class **)cc, type, version, data, dlen);
}

static unsigned char *gcm_enc(br_sslrec_gcm_context *cc, int type, unsigned version, void *data, size_t *dlen)
{
	unsigned char *buf = data, h[13], nonce[12];
	size_t len = *dlen;

	br_enc64be(buf - 8, cc->seq);
	header(h, cc->seq, type, version, len);
	memcpy(nonce, cc->iv, 4);
	memcpy(nonce + 4, buf - 8, 8);
	if (cryaead(4, 0, buf, buf, len, gkey[1], 16, nonce, h, 13, buf + len)) {
		devfall++;
		return br_sslrec_out_gcm_vtable.inner.encrypt((const br_sslrec_out_class **)cc, type, version, data, dlen);
	}
	cc->seq++;
	len += 24;
	buf -= 13;
	buf[0] = (unsigned char)type;
	br_enc16be(buf + 1, version);
	br_enc16be(buf + 3, len);
	*dlen = len + 5;
	return buf;
}

extern const br_sslrec_in_gcm_class dev_in_gcm_vtable;
extern const br_sslrec_out_gcm_class dev_out_gcm_vtable;

static void in_gcm_init(br_sslrec_gcm_context *cc, const br_block_ctr_class *bc, const void *key, size_t klen,
			br_ghash gh, const void *iv)
{
	br_sslrec_in_gcm_vtable.init((const br_sslrec_in_gcm_class **)cc, bc, key, klen, gh, iv);
	memcpy(gkey[0], key, 16);
	cc->vtable.in = &dev_in_gcm_vtable;
}

static void out_gcm_init(br_sslrec_gcm_context *cc, const br_block_ctr_class *bc, const void *key, size_t klen,
			 br_ghash gh, const void *iv)
{
	br_sslrec_out_gcm_vtable.init((const br_sslrec_out_gcm_class **)cc, bc, key, klen, gh, iv);
	memcpy(gkey[1], key, 16);
	cc->vtable.out = &dev_out_gcm_vtable;
}

const br_sslrec_in_gcm_class dev_in_gcm_vtable = {
	{ sizeof(br_sslrec_gcm_context),
	  (int (*)(const br_sslrec_in_class *const *, size_t))&gcm_check,
	  (unsigned char *(*)(const br_sslrec_in_class **, int, unsigned, void *, size_t *))&gcm_dec },
	(void (*)(const br_sslrec_in_gcm_class **, const br_block_ctr_class *, const void *, size_t, br_ghash,
		  const void *))&in_gcm_init
};

const br_sslrec_out_gcm_class dev_out_gcm_vtable = {
	{ sizeof(br_sslrec_gcm_context),
	  (void (*)(const br_sslrec_out_class *const *, size_t *, size_t *))&gcm_max,
	  (unsigned char *(*)(const br_sslrec_out_class **, int, unsigned, void *, size_t *))&gcm_enc },
	(void (*)(const br_sslrec_out_gcm_class **, const br_block_ctr_class *, const void *, size_t, br_ghash,
		  const void *))&out_gcm_init
};
#endif

#ifdef TLS_CHACHA
/* The nonce is the IV with the sequence number XORed into its last 8 bytes. */
static void nonce_of(unsigned char *nonce, const br_sslrec_chapol_context *cc)
{
	uint64_t seq = cc->seq;
	size_t u;

	memcpy(nonce, cc->iv, 12);
	for (u = 0; u < 8; u++) {
		nonce[11 - u] ^= (unsigned char)seq;
		seq >>= 8;
	}
}

static int chapol_check(const br_sslrec_chapol_context *cc, size_t rlen)
{
	return br_sslrec_in_chapol_vtable.inner.check_length((const br_sslrec_in_class *const *)cc, rlen);
}

static void chapol_max(const br_sslrec_chapol_context *cc, size_t *start, size_t *end)
{
	br_sslrec_out_chapol_vtable.inner.max_plaintext((const br_sslrec_out_class *const *)cc, start, end);
}

static unsigned char *chapol_dec(br_sslrec_chapol_context *cc, int type, unsigned version, void *data, size_t *dlen)
{
	unsigned char *buf = data, h[13], nonce[12];
	size_t len = *dlen - 16;

	header(h, cc->seq, type, version, len);
	nonce_of(nonce, cc);
	if (!cryaead(5, 1, buf, buf, len, cc->key, 32, nonce, h, 13, buf + len)) {
		cc->seq++;
		*dlen = len;
		return buf;
	}
	if (errno == EACCES) {
		cc->seq++;
		return NULL;
	}
	devfall++;
	return br_sslrec_in_chapol_vtable.inner.decrypt((const br_sslrec_in_class **)cc, type, version, data, dlen);
}

static unsigned char *chapol_enc(br_sslrec_chapol_context *cc, int type, unsigned version, void *data, size_t *dlen)
{
	unsigned char *buf = data, h[13], nonce[12];
	size_t len = *dlen;

	header(h, cc->seq, type, version, len);
	nonce_of(nonce, cc);
	if (cryaead(5, 0, buf, buf, len, cc->key, 32, nonce, h, 13, buf + len)) {
		devfall++;
		return br_sslrec_out_chapol_vtable.inner.encrypt((const br_sslrec_out_class **)cc, type, version, data, dlen);
	}
	cc->seq++;
	buf -= 5;
	buf[0] = (unsigned char)type;
	br_enc16be(buf + 1, version);
	br_enc16be(buf + 3, len + 16);
	*dlen = len + 21;
	return buf;
}

extern const br_sslrec_in_chapol_class dev_in_chapol_vtable;
extern const br_sslrec_out_chapol_class dev_out_chapol_vtable;

static void in_chapol_init(br_sslrec_chapol_context *cc, br_chacha20_run ic, br_poly1305_run ip, const void *key,
			   const void *iv)
{
	br_sslrec_in_chapol_vtable.init((const br_sslrec_in_chapol_class **)cc, ic, ip, key, iv);
	cc->vtable.in = &dev_in_chapol_vtable;
}

static void out_chapol_init(br_sslrec_chapol_context *cc, br_chacha20_run ic, br_poly1305_run ip, const void *key,
			    const void *iv)
{
	br_sslrec_out_chapol_vtable.init((const br_sslrec_out_chapol_class **)cc, ic, ip, key, iv);
	cc->vtable.out = &dev_out_chapol_vtable;
}

const br_sslrec_in_chapol_class dev_in_chapol_vtable = {
	{ sizeof(br_sslrec_chapol_context),
	  (int (*)(const br_sslrec_in_class *const *, size_t))&chapol_check,
	  (unsigned char *(*)(const br_sslrec_in_class **, int, unsigned, void *, size_t *))&chapol_dec },
	(void (*)(const br_sslrec_in_chapol_class **, br_chacha20_run, br_poly1305_run, const void *,
		  const void *))&in_chapol_init
};

const br_sslrec_out_chapol_class dev_out_chapol_vtable = {
	{ sizeof(br_sslrec_chapol_context),
	  (void (*)(const br_sslrec_out_class *const *, size_t *, size_t *))&chapol_max,
	  (unsigned char *(*)(const br_sslrec_out_class **, int, unsigned, void *, size_t *))&chapol_enc },
	(void (*)(const br_sslrec_out_chapol_class **, br_chacha20_run, br_poly1305_run, const void *,
		  const void *))&out_chapol_init
};
#endif
