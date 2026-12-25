/* The driver for the crypto accelerator of kek: see PDP1170_ESP32/CRYPTO-ACCEL.md in that tree.  The kernel gives it
 * the registers (/dev/crypto, sys/dev/cry.c): a write is a list of {offset, value}, 0100000 on the offset
 * making the value an address to turn into a physical one and 040000 making it a read, into the value. */
#include <libc.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#define PHYS 0100000u
#define RD 040000u
#define CSR 000
#define CMD 002
#define SRC 004
#define DST 010
#define LEN 014
#define STATUS 016
#define CAP 020
#define ID 024
#define AAD 026
#define AADLEN 032
#define TAG 034
#define KEY 040
#define IV 0100
#define DONE 0200
#define ERR 0100000u

static int fd = -1;

/* Do n entries: {offset, value}, as the kernel takes them.  Reads come back in the values. */
static int ents(unsigned *e, int n)
{
	if (fd < 0 && (fd = open("/dev/crypto", O_RDWR)) < 0)
		return -1;
	return write(fd, e, 4 * n) == 4 * n ? 0 : -1;
}

int cryprobe(void)
{
	unsigned e[4] = { ID | RD, 0, CAP | RD, 0 };

	if (ents(e, 2))
		return -1;
	return e[1] == 0143520u ? (int)e[3] : (errno = ENODEV, -1);
}

#define ENTRY(o, v) (*p++ = (o), *p++ = (v))

/* Do the n entries (the last is the GO), wait for DONE, and take the key out of the device whatever came of it.
 * 0, or -1: EACCES if an AEAD tag did not match (status 5), else EIO. */
static int go(unsigned *e, int n, int wipe)
{
	unsigned i, st, status = 0, k[2 * 16], *p = k;
	int r = -1;

	if (ents(e, n))
		return -1;
	for (i = 0; i < 1000; i++) {		/* done before the write returns in kek, but do not rely on it */
		e[0] = CSR | RD;
		e[2] = STATUS | RD;
		if (ents(e, 2) || e[1] & DONE)
			break;
	}
	st = e[1];
	status = e[3];
	if (st & DONE && !(st & ERR))
		r = 0;
	else
		errno = status == 5 ? EACCES : status == 6 ? EINVAL : EIO;
	if (wipe) {
		for (i = 0; i < 16; i++)		/* the key does not stay in the device */
			ENTRY(KEY + 2 * i, 0);
		ents(k, 16);
	}
	return r;
}

/* One operation.  The key (16 or 32 bytes) and IV (16) may be 0. */
static int run(unsigned cmd, void *dst, const void *src, unsigned n, const u8 *key, int klen, u8 *iv)
{
	unsigned e[2 * 29], *p = e, i;

	for (i = 0; i < 16; i++)
		ENTRY(KEY + 2 * i, key && 2 * i < (unsigned)klen ? key[2 * i] | key[2 * i + 1] << 8 : 0);
	for (i = 0; i < 8; i++)
		ENTRY(IV + 2 * i, iv ? iv[2 * i] | iv[2 * i + 1] << 8 : 0);
	ENTRY(SRC | PHYS, (unsigned)src);
	ENTRY(DST | PHYS, (unsigned)dst);
	ENTRY(LEN, n);
	ENTRY(CMD, cmd);
	ENTRY(CSR, 1);
	if (go(e, 29, 1))
		return -1;
	if (iv) {
		for (i = 0; i < 8; i++)
			e[2 * i] = (IV + 2 * i) | RD;
		if (ents(e, 8))
			return -1;
		for (i = 0; i < 16; i++)
			iv[i] = e[2 * (i >> 1) + 1] >> (i & 1 ? 8 : 0);
	}
	return 0;
}

int crysha256(u8 *out, const void *m, u16 n)
{
	return run(1, out, m, n, 0, 0, 0);
}

int cryaes(void *out, const void *in, u16 n, const u8 *key, int keybits, u8 *iv, int decrypt)
{
	if (n & 15 || (keybits != 128 && keybits != 256))
		return errno = EINVAL, -1;
	return run(2 | (decrypt ? 0400 : 0) | (keybits == 256 ? 01000 : 0), out, in, n, key, keybits / 8, iv);
}

/* AES-GCM (alg 4) or ChaCha20-Poly1305 (alg 5; the key is 32 bytes) of n bytes, src to dst (the same is allowed), with a
 * 12-byte nonce and aadlen bytes of additional data.  The tag is written on encrypting; on decrypting it is the
 * expected one, and if it is wrong nothing is written to dst and errno is EACCES. */
int cryaead(int alg, int decrypt, void *dst, const void *src, u16 n, const u8 *key, int keylen, const u8 *nonce,
	    const void *aad, u16 aadlen, u8 *tag)
{
	unsigned e[2 * 32], *p = e, i;

	if ((alg != 4 && alg != 5) || keylen > 32 || keylen & 1)
		return errno = EINVAL, -1;
	for (i = 0; i < (unsigned)keylen / 2; i++)
		ENTRY(KEY + 2 * i, key[2 * i] | key[2 * i + 1] << 8);
	for (i = 0; i < 6; i++)
		ENTRY(IV + 2 * i, nonce[2 * i] | nonce[2 * i + 1] << 8);
	ENTRY(SRC | PHYS, (unsigned)src);
	ENTRY(DST | PHYS, (unsigned)dst);
	ENTRY(AAD | PHYS, (unsigned)aad);
	ENTRY(AADLEN, aadlen);
	ENTRY(TAG | PHYS, (unsigned)tag);
	ENTRY(LEN, n);
	ENTRY(CMD, alg | (decrypt ? 0400 : 0) | (alg == 4 && keylen == 32 ? 01000 : 0));
	ENTRY(CSR, 1);
	return go(e, (int)(p - e) / 2, 1);
}

/* Public key arithmetic (algorithms 8 and 9): a parameter block for the device, a result of the size of the modulus
 * or of one point.  EINVAL is a bad operand (an even modulus, a base not below it, a point off the curve, a result at
 * infinity), EIO a failure of the device. */
static u8 blk[4 + 3 * 512];

static int pk(unsigned alg, void *out, unsigned n)
{
	unsigned e[2 * 5], *p = e;

	ENTRY(SRC | PHYS, (unsigned)blk);
	ENTRY(DST | PHYS, (unsigned)out);
	ENTRY(LEN, n);
	ENTRY(CMD, alg);
	ENTRY(CSR, 1);
	return go(e, 5, 0);
}

/* out[nlen] = b ^ e mod n, big endian; n odd, up to 4096 bits, b (nlen bytes) below n. */
int crymodexp(u8 *out, const u8 *n, int nlen, const u8 *e, int elen, const u8 *b)
{
	if (nlen < 1 || nlen > 512 || elen < 0 || elen > 512)
		return errno = EINVAL, -1;
	blk[0] = nlen;
	blk[1] = nlen >> 8;
	blk[2] = elen;
	blk[3] = elen >> 8;
	memcpy(blk + 4, n, nlen);
	memcpy(blk + 4 + nlen, e, elen);
	memcpy(blk + 4 + nlen + elen, b, nlen);
	return pk(8, out, 4 + 2 * nlen + elen);
}

/* out = x * A, or x * A + y * B if B is not 0: P-256, P-384 or P-521 (curve 23, 24, 25), points 04 || X || Y of
 * flen * 2 + 1 bytes, and scalars of at most 80 bytes. */
int cryec(int curve, u8 *out, int flen, const u8 *A, const u8 *B, const u8 *x, int xlen, const u8 *y, int ylen)
{
	int pl = 2 * flen + 1, n = 6;

	if (xlen > 80 || ylen > 80 || flen > 66 || (!B && ylen))
		return errno = EINVAL, -1;
	blk[0] = curve;
	blk[1] = B != 0;
	blk[2] = xlen;
	blk[3] = xlen >> 8;
	blk[4] = ylen;
	blk[5] = ylen >> 8;
	memcpy(blk + n, A, pl);
	n += pl;
	if (B) {
		memcpy(blk + n, B, pl);
		n += pl;
	}
	memcpy(blk + n, x, xlen);
	n += xlen;
	memcpy(blk + n, y, ylen);
	n += ylen;
	return pk(9, out, n);
}

/* An ECDSA signature check (algorithm 10) on P-256, P-384 or P-521: Q the public key (a point of flen * 2 + 1 bytes), the
 * hash of hlen bytes and the signature's r and s of rlen bytes each, big endian.  0 if it verifies; -1 and EACCES if it does
 * not, EINVAL if the key is no good. */
int cryecdsa(int curve, int flen, const u8 *Q, const u8 *hash, int hlen, const u8 *r, const u8 *s, int rlen)
{
	int pl = 2 * flen + 1, n = 6;

	if (flen > 66 || hlen > 128 || rlen < 1 || rlen > 80)
		return errno = EINVAL, -1;
	blk[0] = curve;
	blk[1] = 0;
	blk[2] = hlen;
	blk[3] = hlen >> 8;
	blk[4] = rlen;
	blk[5] = rlen >> 8;
	memcpy(blk + n, Q, pl);
	n += pl;
	memcpy(blk + n, hash, hlen);
	n += hlen;
	memcpy(blk + n, r, rlen);
	n += rlen;
	memcpy(blk + n, s, rlen);
	n += rlen;
	return pk(10, blk, n);
}
