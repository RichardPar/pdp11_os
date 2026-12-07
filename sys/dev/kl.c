/* KL11/DL11 single-line interfaces.  Unit 0 is the console (minor 0);
 * units 1-3 at 0176500, 0176510, 0176520 are minors 9-11, ttyS1-ttyS3.
 * No modem control: a line that exists always has carrier.
 * The receive error bits are ignored: on PDP2011 they are sticky.
 *
 * Receive is in two stages.  The interrupt only moves the character into the
 * line's ring.  A programmed interrupt at level 1, asked for at the next
 * clock tick or when BATCH characters are waiting, has its handler, klsoft(),
 * do the line discipline for all of them with other interrupts let in.  One
 * for each character would cost more than doing the work at once.  A
 * raw line whose queue is full leaves the rest in its ring until it is read,
 * so a reader kept off the CPU for a while loses nothing.  The rings are
 * outside kernel data, reached through the copy window, which is put back as
 * it was.  Without a working PIRQ register the interrupt does it all. */
#include "../kern/kernel.h"

struct kl { u16 rcsr, rbuf, xcsr, xbuf; };
#define KL(u) ((volatile struct kl *)((u) ? 0176470 + ((u) << 3) : 0177560))
#define MINOR(u) ((u) ? (u) + 8 : 0)

#define PIRQ (*(volatile u16 *)0177772)
#define PIR1 01000
#define KDSA4 (*(volatile u16 *)0172370)
#define BATCH 64
#define RSZ 2048u		/* a power of two: head and tail run free */
#define RCL ((RSZ + 64) / 64)	/* clicks from one line's ring to the next */
struct ring { u16 head, tail; u8 pad[60], d[RSZ]; };
#define RING ((volatile struct ring *)0100000u)

static u16 rings;		/* click of the first; 0: no second stage */
static u8 came;			/* input since klsoft() last ran */

/* Move some of line u's ring to its terminal; 0 when no more can go.  A raw
 * line takes a block at once, others a character at a time.  At spl 7. */
static int feed(int u)
{
	u16 save = KDSA4, t, i, n;
	int k = 0, c = -1;

	KDSA4 = rings + u * RCL;
	t = RING->tail;
	if ((n = RING->head - t)) {
		i = t & (RSZ - 1);
		if (n > RSZ - i)
			n = RSZ - i;
		k = ttyfill(MINOR(u), &RING->d[i], n > 32 ? 32 : n);
		if (k < 0) {
			k = ttyroom(MINOR(u));
			if (k)
				c = RING->d[i];
		}
		RING->tail = t + k;
	}
	KDSA4 = save;
	if (c >= 0)		/* with the window as it was */
		ttyinput(MINOR(u), c);
	return k;
}

/* The second stage: vector 240. */
void klsoft(void)
{
	u16 s;
	int u, k;

	PIRQ = 0;
	came = 0;		/* first, so that what comes now is seen */
	for (u = 0; u < NKL; u++)
		for (k = 1; rings && k;) {
			s = spl(0340);
			k = feed(u);
			spl(s);		/* the next character may come in */
		}
	s = spl(0340);
	ttywake();		/* one wakeup for the batch */
	spl(s);
}

/* From the clock. */
void kltick(void)
{
	if (came)
		PIRQ = PIR1;
}

/* A reader has made room, or the line's mode has changed. */
void klkick(void)
{
	if (rings)
		PIRQ = PIR1;
}

/* Throw away what is waiting for line u.  At spl 7. */
void klflush(int u)
{
	u16 save = KDSA4;
	if (rings) {
		KDSA4 = rings + u * RCL;
		RING->tail = RING->head;
		KDSA4 = save;
	}
}

/* Allocate the rings and see that a programmed interrupt arrives.  At spl 7. */
static void softinit(void)
{
	u16 v;

	if (!probe(&PIRQ) || !(rings = memalloc(NKL * RCL)))
		return;
	pzero(CPA(rings), NKL * RCL * 64L);
	PIRQ = PIR1;
	spl(0);			/* taken here, and klsoft() clears the request */
	v = PIRQ;
	spl(0340);
	if (v & PIR1) {
		PIRQ = 0;
		memfree(rings, NKL * RCL);
		rings = 0;
		printf("kl: no programmed interrupt\n");
	}
}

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

	softinit();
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

/* The first stage. */
void klrint(int u)
{
	u8 c = KL(u)->rbuf;
	u16 save, h;

	if (!rings) {
		ttyinput(MINOR(u), c);
		return;
	}
	save = KDSA4;
	KDSA4 = rings + u * RCL;
	if ((u16)((h = RING->head) - RING->tail) < RSZ) {
		RING->d[h & (RSZ - 1)] = c;
		RING->head = ++h;
		if ((u16)(h - RING->tail) == BATCH)
			PIRQ = PIR1;
	}
	KDSA4 = save;
	came = 1;
}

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
