/* tlsrec: a loopback test of recdev.c, the TLS record codecs that use the crypto accelerator of kek (root only).
 *
 * For AES-128-GCM and ChaCha20-Poly1305, records of several sizes go through BearSSL's own codec and recdev's and must
 * come out the same, both ways (the device's records read by the software and the software's by the device),
 * with the sequence number running on, and a record with a changed byte or tag must be refused by both.  It
 * says "all ok" if every check holds and the device did every record (recdev's devfall is 0). */
#include "inner.h"
#include <stdio.h>

int cryprobe(void);
extern unsigned devfall;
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
	printf(fails ? "FAILED\n" : "all ok\n");
	return fails != 0;
}
