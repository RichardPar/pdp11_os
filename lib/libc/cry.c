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

/* One operation.  The key (16 or 32 bytes) and IV (16) may be 0. */
static int run(unsigned cmd, void *dst, const void *src, unsigned n, const u8 *key, int klen, u8 *iv)
{
	unsigned e[2 * 29], *p = e, i, st;

#define ENTRY(o, v) (*p++ = (o), *p++ = (v))
	for (i = 0; i < 16; i++)
		ENTRY(KEY + 2 * i, key && 2 * i < (unsigned)klen ? key[2 * i] | key[2 * i + 1] << 8 : 0);
	for (i = 0; i < 8; i++)
		ENTRY(IV + 2 * i, iv ? iv[2 * i] | iv[2 * i + 1] << 8 : 0);
	ENTRY(SRC | PHYS, (unsigned)src);
	ENTRY(DST | PHYS, (unsigned)dst);
	ENTRY(LEN, n);
	ENTRY(CMD, cmd);
	ENTRY(CSR, 1);
	if (ents(e, 29))
		return -1;
	for (i = 0; i < 1000; i++) {		/* done before the write returns in kek, but do not rely on it */
		e[0] = CSR | RD;
		e[2] = STATUS | RD;
		if (ents(e, 2) || e[1] & DONE)
			break;
	}
	st = e[1];
	if (!(st & DONE) || st & ERR)
		return errno = EIO, -1;
	if (iv) {
		for (i = 0; i < 8; i++)
			e[2 * i] = (IV + 2 * i) | RD;
		if (ents(e, 8))
			return -1;
		for (i = 0; i < 16; i++)
			iv[i] = e[2 * (i >> 1) + 1] >> (i & 1 ? 8 : 0);
	}
	for (i = 0, p = e; i < 16; i++)		/* the key does not stay in the device */
		ENTRY(KEY + 2 * i, 0);
	return ents(e, 16);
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
