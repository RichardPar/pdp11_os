/* DZ11, 8 lines at 0160100, if fitted.  A Q-bus machine has DZV11s instead,
 * 4 lines to a board: up to two, at 0160100 and 0160110.  Line n is tty minor
 * n + 1. */
#include "../kern/kernel.h"

struct dzregs {
	u16 csr;
	u16 rbuf;		/* lpr when written */
	u16 tcr;
	u16 msr;		/* the low byte is tbuf when written */
};
#define DZ(u) ((volatile struct dzregs *)(0160100 + ((u) << 3)))
#define TBUF(d) (*(volatile u8 *)&(d)->msr)

static u8 nlines;		/* 0 until there is a board */
static u8 per = 8;		/* lines to a board */

static int board(int u)
{
	volatile struct dzregs *d = DZ(u);
	int i;
	u16 v;

	if (!probe(&d->csr))
		return 0;
	d->csr = 020;			/* master clear */
	while (d->csr & 020)
		;
	for (i = 0; i < per; i++)
		d->rbuf = i | 030 | 016 << 8 | 010000;	/* 8N1, 9600, rx on */
	d->tcr = 1;			/* an idle enabled line interrupts */
	v = findvec(&d->csr, 040040);
	d->tcr = 0177400;		/* DTR on every line */
	if (!v || !setvec(v - 4, dzrint, u) || !setvec(v, dzxint, u)) {
		printf("dz: no usable interrupt\n");
		return 0;
	}
	printf("dz: tty%d-tty%d, vector %o\n", u * per, u * per + per - 1, v - 4);
	return 1;
}

void dzinit(void)
{
	int u;

	if (QBUS)
		per = 4;
	for (u = 0; u < 8 / per && board(u); u++)
		nlines += per;
	mach.dz = nlines;
	dzpoll();			/* marks the lines present */
	for (u = 0; u < nlines / per; u++)
		DZ(u)->csr = 040140;	/* TIE, RIE, scan enable */
}

void dzstart(int line)
{
	if (line < nlines)
		DZ(line / per)->tcr |= 1 << line % per;
}

void dzrint(int unit)
{
	u16 c;
	while ((c = DZ(unit)->rbuf) & 0100000)
		if (!(c & 020000))	/* drop framing errors (break) */
			ttyinput(unit * per + (c >> 8 & (per - 1)) + 1, c & 0377);
}

void dzxint(int unit)
{
	volatile struct dzregs *d = DZ(unit);
	u16 csr;
	int c, line;
	while ((csr = d->csr) & 0100000) {
		line = csr >> 8 & (per - 1);
		if ((c = ttynext(unit * per + line + 1)) < 0)
			d->tcr &= ~(1 << line);
		else
			TBUF(d) = c;
	}
}

/* Once a second: carrier transitions. */
void dzpoll(void)
{
	int i;
	for (i = 0; i < nlines; i++)
		ttycarrier(i + 1, DZ(i / per)->msr >> (8 + i % per) & 1);
}
