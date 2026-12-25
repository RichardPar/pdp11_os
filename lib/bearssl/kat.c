/* kat: known answers for the BearSSL pieces tlsd uses, as built for the pdp11 (a check of the compiler
 * more than of BearSSL).  kat_vec.h comes from the generator in the build notes. */
#include <string.h>
#include <unistd.h>
#include "bearssl.h"
#include "kat_vec.h"
#include "inner.h"

static int fails;

static void say(const char *s)
{
	write(1, s, strlen(s));
}

static void result(const char *name, const void *got, const unsigned char *exp, size_t n)
{
	say(name);
	if (!memcmp(got, exp, n))
		say(": ok\n");
	else {
		static const char hx[] = "0123456789abcdef";
		const unsigned char *g = got;
		char b[3];
		size_t i;

		fails++;
		say(": FAIL, got ");
		for (i = 0; i < n && i < 16; i++) {
			b[0] = hx[g[i] >> 4];
			b[1] = hx[g[i] & 15];
			b[2] = 0;
			say(b);
		}
		say("...\n");
	}
}

int main(void)
{
	unsigned char out[200], key[32], iv[12], tag[16], pt[200];
	br_sha256_context sc;
	br_hmac_key_context kc;
	br_hmac_context hc;
	const br_ec_impl *ec = &br_ec_prime_i15;
	unsigned i;
	static const char text[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";

	{
		unsigned char foot[16];
		static const unsigned char want[16] = { 12, 0, 0, 0, 0, 0, 0, 0, 114, 0, 0, 0, 0, 0, 0, 0 };
		static volatile size_t l1 = 12, l2 = 114;
		static volatile uint64_t big = 0x100000000ULL;

		br_enc64le(foot, (uint64_t)l1);
		br_enc64le(foot + 8, (uint64_t)l2);
		result("br_enc64le of lengths", foot, want, 16);
		i = (unsigned)(uint32_t)(big >> 32);
		{
			static volatile uint64_t v = 12, w = 0x123456789ULL;
			uint64_t t;
			static const unsigned char want2[16] = { 0, 0, 0, 0, 0, 0, 0, 96, 0, 0, 0, 0x09, 0x1a, 0x2b, 0x3c, 0x48 };
			unsigned char got[16];

			t = v << 3;
			br_enc64be(got, t);
			t = w << 3;
			br_enc64be(got + 8, t);
			result("64-bit shift left 3", got, want2, 16);
			t = v;
			t += (uint64_t)114;
			t += w;
			br_enc64be(got, t);
			{
				static const unsigned char want3[8] = { 0, 0, 0, 1, 0x23, 0x45, 0x68, 0x07 };
				result("64-bit add", got, want3, 8);
			}
		}
		result("64-bit shift right 32", &i, (const unsigned char *)&(unsigned){1}, sizeof i);
	}
	{
		unsigned k;
		volatile unsigned long a, b;
		unsigned long prod;

		for (k = 0; k < sizeof mulx / sizeof mulx[0]; k++) {
			a = mulx[k][0];
			b = mulx[k][1];
			prod = a * b;
			if (prod != mulx[k][2]) {
				fails++;
				say("32-bit multiply: FAIL\n");
				break;
			}
		}
		if (k == sizeof mulx / sizeof mulx[0])
			say("32-bit multiply: ok\n");
	}
	{
		unsigned char y[16];

		/* not br_ghash_ctmul32: it gives wrong answers here (gcc 14 pdp11, cause not found) */
		memset(y, 0, 16);
		br_ghash_ctmul(y, ghash_h, ghash_data, 48);
		result("ghash ctmul", y, ghash_exp, 16);
		memset(y, 0, 16);
		br_ghash_ctmul64(y, ghash_h, ghash_data, 48);
		result("ghash ctmul64", y, ghash_exp, 16);
	}
	br_sha256_init(&sc);
	br_sha256_update(&sc, "abc", 3);
	br_sha256_out(&sc, out);
	result("sha256", out, sha_exp, 32);

	br_hmac_key_init(&kc, &br_sha256_vtable, "key", 3);
	br_hmac_init(&hc, &kc, 0);
	br_hmac_update(&hc, "The quick brown fox jumps over the lazy dog", 43);
	br_hmac_out(&hc, out);
	result("hmac-sha256", out, hmac_exp, 32);

	for (i = 0; i < 32; i++)
		key[i] = i;
	memset(iv, 0, 12);
	iv[3] = 9;
	iv[7] = 0x4a;
	memset(out, 0, 64);
	br_chacha20_ct_run(key, iv, 1, out, 64);
	result("chacha20", out, chacha_exp, 64);

	for (i = 0; i < 32; i++)
		key[i] = 0x80 + i;
	memcpy(iv, "\x07\0\0\0\x40\x41\x42\x43\x44\x45\x46\x47", 12);
	memcpy(pt, text, sizeof text - 1);
	br_poly1305_i15_run(key, iv, pt, sizeof text - 1, "\x50\x51\x52\x53\xc0\xc1\xc2\xc3\xc4\xc5\xc6\xc7", 12,
	    tag, br_chacha20_ct_run, 1);
	result("chacha20-poly1305 text", pt, aead_exp, sizeof text - 1);
	result("chacha20-poly1305 tag", tag, aead_exp + sizeof text - 1, 16);

	for (i = 0; i < 16; i++)
		key[i] = i;
	for (i = 0; i < 12; i++)
		iv[i] = 0x20 + i;
	{
		br_aes_small_ctr_keys ak;
		br_gcm_context gc;

		memset(out, 0, 64);
		br_aes_small_ctr_init(&ak, key, 16);
		br_aes_small_ctr_run(&ak, iv, 2, out, 64);
		result("aes-128 ctr", out, aesctr_exp, 64);
		memcpy(pt, text, sizeof text - 1);
		br_aes_small_ctr_init(&ak, key, 16);
		br_gcm_init(&gc, &ak.vtable, br_ghash_ctmul);
		br_gcm_reset(&gc, iv, 12);
		br_gcm_aad_inject(&gc, "\x50\x51\x52\x53\xc0\xc1\xc2\xc3\xc4\xc5\xc6\xc7", 12);
		br_gcm_flip(&gc);
		br_gcm_run(&gc, 1, pt, sizeof text - 1);
		br_gcm_get_tag(&gc, tag);
		result("aes-128-gcm text", pt, gcm_exp, sizeof text - 1);
		result("aes-128-gcm tag", tag, gcm_exp + sizeof text - 1, 16);
	}
	for (i = 0; i < 32; i++)
		key[i] = 1 + i;
	memset(out, 0, sizeof out);
	{
		size_t ol;

		say("p256 order...");
		ec->order(BR_EC_secp256r1, &ol);
		say(" generator...");
		ec->generator(BR_EC_secp256r1, &ol);
		say(" mulgen...\n");
	}
	i = ec->mulgen(out, key, 32, BR_EC_secp256r1);
	result("p256 mulgen length", &i, (const unsigned char *)&(unsigned){65}, sizeof i);
	result("p256 public key", out, ec_pub_exp, 65);
	{
		unsigned char pub2[65], sk2[32];
		size_t xl, xo;

		for (i = 0; i < 32; i++)
			sk2[i] = 0x40 + i;
		ec->mulgen(pub2, sk2, 32, BR_EC_secp256r1);
		result("p256 public key 2", pub2, ec_pub2_exp, 65);
		ec->mul(pub2, 65, key, 32, BR_EC_secp256r1);
		xo = ec->xoff(BR_EC_secp256r1, &xl);
		result("ecdh", pub2 + xo, ecdh_exp, 32);
	}
	say(fails ? "FAILED\n" : "all ok\n");
	return fails != 0;
}
