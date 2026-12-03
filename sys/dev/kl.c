/* KL11/DL11 single-line interfaces.  Unit 0 is the console (minor 0);
 * units 1-3 at 0176500, 0176510, 0176520 are minors 9-11, ttyS1-ttyS3.
 * No modem control: a line that exists always has carrier.
 * The receive error bits are ignored: on PDP2011 they are sticky. */
#include "../kern/kernel.h"

struct kl { u16 rcsr, rbuf, xcsr, xbuf; };
#define KL(u) ((volatile struct kl *)((u) ? 0176470 + ((u) << 3) : 0177560))
#define MINOR(u) ((u) ? (u) + 8 : 0)

void cninit(void)
{
	ttycarrier(0, 1);
	KL(0)->rcsr = 0100;
}

/* Find and enable the extra lines. */
void klinit(void)
{
	volatile struct kl *k;
	u16 v;
	int u;

	for (u = 1; u < NKL; u++) {
		k = KL(u);
		if (!probe(&k->rcsr))
			continue;
		k->rcsr = 0;
		v = findvec(&k->xcsr, 0100);	/* ready, so interrupts at once */
		if (!v || !setvec(v - 4, klrint, u) || !setvec(v, klxint, u)) {
			printf("kl%d: no usable interrupt\n", u);
			continue;
		}
		printf("kl%d: ttyS%d, vector %o\n", u, u, v - 4);
		(void)k->rbuf;
		ttycarrier(MINOR(u), 1);
		k->rcsr = 0100;
	}
}

/* Polled console output for kernel messages. */
void cnputc(int c)
{
	while (!(KL(0)->xcsr & 0200))
		;
	KL(0)->xbuf = c & 0377;
	while (!(KL(0)->xcsr & 0200))
		;
}

/* Enabling interrupts while ready raises one at once. */
void klstart(int u) { KL(u)->xcsr |= 0100; }
void klrint(int u) { ttyinput(MINOR(u), KL(u)->rbuf & 0377); }

void klxint(int u)
{
	int c;
	if (!(KL(u)->xcsr & 0200))
		return;
	if ((c = ttynext(MINOR(u))) < 0)
		KL(u)->xcsr &= ~0100;
	else
		KL(u)->xbuf = c;
}
