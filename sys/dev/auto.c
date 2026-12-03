/* Device discovery.  Floating vectors (0300-0374) are learned by making the
 * device interrupt and seeing where it lands. */
#include "../kern/kernel.h"

static struct { void (*fn)(int); int arg; } vec[16];
static u8 catching;
static volatile u16 caught;

/* Interrupt through a floating vector. */
void floatint(u16 v)
{
	int i = (v - 0300) >> 2;
	if (catching) {
		if (!caught)
			caught = v;
	} else if (vec[i].fn)
		vec[i].fn(vec[i].arg);
	else
		printf("stray interrupt, vector %o\n", v);
}

/* Write on to *csr, wait for an interrupt, write 0.  Returns the vector, or
 * 0.  Called at spl 7 before the clock and other devices are started. */
u16 findvec(volatile u16 *csr, u16 on)
{
	u16 n;
	caught = 0;
	catching = 1;
	*csr = on;
	spl(0);
	for (n = 0; n < 60000u && !caught; n++)
		;
	spl(0340);
	*csr = 0;
	spl(0);			/* absorb a second interrupt already latched */
	for (n = 0; n < 100; n++)
		(void)caught;
	spl(0340);
	catching = 0;
	return caught;
}

int setvec(u16 v, void (*fn)(int), int arg)
{
	int i = (v - 0300) >> 2;
	if (v < 0300 || v > 0374 || vec[i].fn)
		return 0;
	vec[i].fn = fn;
	vec[i].arg = arg;
	return 1;
}
