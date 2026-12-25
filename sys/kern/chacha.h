/* chacha.h: the ChaCha20 block function (RFC 8439), for the random number generator (rand.c) and for
 * "seed -t", which checks it with the RFC's own test vector, built as the kernel is.  u32 is an unsigned
 * type of 32 bits and u16 one of 16 or more. */
#define CC_ROT(x, n) ((u32)((x) << (n) | (x) >> (32 - (n))))

static void cc_qr(u32 *x, u16 a, u16 b, u16 c, u16 d)
{
	x[a] += x[b]; x[d] = CC_ROT(x[d] ^ x[a], 16);
	x[c] += x[d]; x[b] = CC_ROT(x[b] ^ x[c], 12);
	x[a] += x[b]; x[d] = CC_ROT(x[d] ^ x[a], 8);
	x[c] += x[d]; x[b] = CC_ROT(x[b] ^ x[c], 7);
}

/* out = the block for the 16 words of in: 4 constants, a 256-bit key, a counter and a nonce */
static void chacha20_block(u32 *out, const u32 *in)
{
	u16 i;

	for (i = 0; i < 16; i++)
		out[i] = in[i];
	for (i = 0; i < 10; i++) {
		cc_qr(out, 0, 4, 8, 12);
		cc_qr(out, 1, 5, 9, 13);
		cc_qr(out, 2, 6, 10, 14);
		cc_qr(out, 3, 7, 11, 15);
		cc_qr(out, 0, 5, 10, 15);
		cc_qr(out, 1, 6, 11, 12);
		cc_qr(out, 2, 7, 8, 13);
		cc_qr(out, 3, 4, 9, 14);
	}
	for (i = 0; i < 16; i++)
		out[i] += in[i];
}
