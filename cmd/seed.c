/* seed [-s | -t]: the random number generator's seed, which keeps what it has gathered across a boot.
 *
 *	seed	read /etc/random-seed into the generator, then write a new seed (/etc/rc does this, so a
 *		crash does not reuse one); halt and reboot write one too
 *	seed -s	write a new seed only
 *	seed -t	test: ChaCha20 (the generator's core) against the RFC 8439 vector, built as the kernel
 *		is, that two reads differ, and that the bytes are spread evenly (chi-square) */
#include <libc.h>
#include <unistd.h>
#include <fcntl.h>

typedef unsigned long u32;
typedef unsigned u16;
#include "../sys/kern/chacha.h"

static const unsigned char rfc[64] = { 0x10,0xf1,0xe7,0xe4,0xd1,0x3b,0x59,0x15,0x50,0x0f,0xdd,0x1f,0xa3,0x20,0x71,0xc4,0xc7,0xd1,0xf4,0xc7,0x33,0xc0,0x68,0x03,0x04,0x22,0xaa,0x9a,0xc3,0xd4,0x6c,0x4e,0xd2,0x82,0x64,0x46,0x07,0x9f,0xaa,0x09,0x14,0xc2,0xd7,0x05,0xd9,0x8b,0x02,0xa2,0xb5,0x12,0x9c,0xd1,0xde,0x16,0x4e,0xb9,0xcb,0xd0,0x83,0xe8,0xa2,0x50,0x3c,0x4e };

static int fails;

static void report(const char *what, int ok)
{
	printf("%s: %s\n", what, ok ? "ok" : "FAILED");
	fails += !ok;
}

static int test(void)
{
	u32 in[16], out[16];
	unsigned char a[32], b[32], buf[256], ok;
	unsigned count[256], i;
	long chi = 0, d;
	int f, n, got = 0;

	in[0] = 0x61707865;
	in[1] = 0x3320646e;
	in[2] = 0x79622d32;
	in[3] = 0x6b206574;
	for (i = 0; i < 8; i++)
		in[4 + i] = (u32)(4 * i) | (u32)(4 * i + 1) << 8 | (u32)(4 * i + 2) << 16 | (u32)(4 * i + 3) << 24;
	in[12] = 1;
	in[13] = 0x09000000UL;
	in[14] = 0x4a000000UL;
	in[15] = 0;
	chacha20_block(out, in);
	for (ok = 1, i = 0; i < 64; i++)
		if ((unsigned char)(out[i / 4] >> 8 * (i % 4)) != rfc[i])
			ok = 0;
	report("chacha20, RFC 8439 2.3.2", ok);
	if ((f = open("/dev/urandom", O_RDONLY)) < 0) {
		perror("/dev/urandom");
		return 1;
	}
	read(f, a, sizeof a);
	read(f, b, sizeof b);
	report("two reads differ", memcmp(a, b, sizeof a) != 0);
	memset(count, 0, sizeof count);
	while (got < 4096 && (n = read(f, buf, sizeof buf)) > 0) {
		for (i = 0; i < (unsigned)n; i++)
			count[buf[i]]++;
		got += n;
	}
	close(f);
	for (i = 0; i < 256; i++) {
		d = (long)count[i] - got / 256;
		chi += d * d;
	}
	chi = got >= 256 ? chi / (got / 256) : 0;	/* the sum first: dividing each term loses about 55 */
	printf("%d bytes, chi-square %ld of 255 expected (170 to 345 passes)\n", got, chi);
	report("bytes spread evenly", got == 4096 && chi > 170 && chi < 345);
	return fails != 0;
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "-t"))
		return test();
	if (argc == 2 && !strcmp(argv[1], "-s"))
		return rndsave() < 0;
	if (argc != 1) {
		fdprintf(2, "usage: seed [-s | -t]\n");
		return 2;
	}
	rndload();
	return rndsave() < 0;
}
