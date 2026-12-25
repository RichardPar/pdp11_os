/* cry [-t]: the crypto accelerator of kek, through /dev/crypto (sys/dev/cry.c).  Only kek, on the Luckfox, has it.
 *
 *	cry	say whether it is there
 *	cry -t	test: SHA-256 and AES-128/256-CBC against the FIPS vectors, and SHA-256 of a long buffer against the
 *		library's own */
#include <libc.h>
#include <unistd.h>
#include <fcntl.h>

#define BIG 8192

static int fails;

static void report(const char *what, int ok)
{
	printf("%s: %s\n", what, ok ? "ok" : "FAILED");
	fails += !ok;
}

static const unsigned char key[32] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31 };
static const unsigned char pt[16] = { 0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff };
static const unsigned char c128[16] = { 0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a };
static const unsigned char c256[16] = { 0x8e,0xa2,0xb7,0xca,0x51,0x67,0x45,0xbf,0xea,0xfc,0x49,0x90,0x4b,0x49,0x60,0x89 };
static const unsigned char abc[32] = { 0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad };

static int test(void)
{
	static unsigned char big[BIG], want[32], got[32], iv[16], buf[16];
	unsigned i;

	report("sha-256 of abc", !crysha256(got, "abc", 3) && !memcmp(got, abc, 32));
	report("aes-128-cbc encrypt", !cryaes(buf, pt, 16, key, 128, iv, 0) && !memcmp(buf, c128, 16));
	memset(iv, 0, sizeof iv);
	report("aes-128-cbc decrypt", !cryaes(buf, c128, 16, key, 128, iv, 1) && !memcmp(buf, pt, 16));
	memset(iv, 0, sizeof iv);
	report("aes-256-cbc encrypt", !cryaes(buf, pt, 16, key, 256, iv, 0) && !memcmp(buf, c256, 16));
	report("the iv is the chaining value after", !memcmp(iv, c256, 16));
	memset(iv, 0, sizeof iv);
	report("aes-256-cbc decrypt", !cryaes(buf, c256, 16, key, 256, iv, 1) && !memcmp(buf, pt, 16));
	for (i = 0; i < BIG; i++)
		big[i] = i * 7 + i / 251;
	sha256(want, big, BIG);
	report("sha-256 of 8 KB, as the library's", !crysha256(got, big, BIG) && !memcmp(got, want, 32));
	report("a length that is not 16 is refused", cryaes(buf, pt, 15, key, 128, iv, 0) < 0);
	return fails != 0;
}

int main(int argc, char **argv)
{
	int cap = cryprobe();

	if (cap < 0) {
		printf("no crypto accelerator (it is in kek on the Luckfox only)\n");
		return 1;
	}
	if (argc == 2 && !strcmp(argv[1], "-t"))
		return test();
	if (argc != 1) {
		fdprintf(2, "usage: cry [-t]\n");
		return 2;
	}
	printf("crypto accelerator present, algorithms %o\n", cap);
	return 0;
}
