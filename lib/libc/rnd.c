/* rndsave, rndload: keep the random number generator's state across a boot.  The kernel's generator
 * (sys/kern/rand.c) takes what is written to /dev/urandom into its pool and gives out data that cannot
 * be turned back into the pool, so the seed is 32 bytes read from it, written to /etc/random-seed
 * (mode 0600), and read back and written to the device at the next boot. */
#include <fcntl.h>
#include <unistd.h>

#define SEED "/etc/random-seed"

/* a new seed: from the generator, as it is now */
int rndsave(void)
{
	unsigned char b[32];
	int f, ok = 0;

	if ((f = open("/dev/urandom", O_RDONLY)) < 0)
		return -1;
	ok = read(f, b, sizeof b) == (int)sizeof b;
	close(f);
	if (!ok || (f = open(SEED, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
		return -1;
	ok = write(f, b, sizeof b) == (int)sizeof b;
	close(f);
	return ok ? 0 : -1;
}

/* the seed into the generator; -1 if there is none */
int rndload(void)
{
	unsigned char b[64];
	int f, n;

	if ((f = open(SEED, O_RDONLY)) < 0)
		return -1;
	n = read(f, b, sizeof b);
	close(f);
	if (n <= 0 || (f = open("/dev/urandom", O_WRONLY)) < 0)
		return -1;
	n = write(f, b, n);
	close(f);
	return n > 0 ? 0 : -1;
}
