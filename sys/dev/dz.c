/* DZ11, 8 lines at 0160100, if fitted.  Line n is tty minor n + 1. */
#include "../kern/kernel.h"

#define CSR (*(volatile u16 *)0160100)
#define RBUF (*(volatile u16 *)0160102)	/* read */
#define LPR (*(volatile u16 *)0160102)	/* write */
#define TCR (*(volatile u16 *)0160104)
#define MSR (*(volatile u16 *)0160106)	/* read */
#define TBUF (*(volatile u8 *)0160106)	/* write */

static u8 found;

void dzinit(void)
{
	int i;
	u16 v;

	if (!probe(&CSR))
		return;
	CSR = 020;			/* master clear */
	while (CSR & 020)
		;
	for (i = 0; i < 8; i++)
		LPR = i | 030 | 016 << 8 | 010000;	/* 8N1, 9600, rx on */
	TCR = 1;			/* an idle enabled line interrupts */
	v = findvec(&CSR, 040040);
	TCR = 0177400;			/* DTR on every line */
	if (!v || !setvec(v - 4, dzrint, 0) || !setvec(v, dzxint, 0)) {
		printf("dz: no usable interrupt\n");
		return;
	}
	printf("dz: tty0-tty7, vector %o\n", v - 4);
	found = 1;
	dzpoll();			/* marks the lines present */
	CSR = 040140;			/* TIE, RIE, scan enable */
}

void dzstart(int line) { TCR |= 1 << line; }

void dzrint(int unit)
{
	u16 c;
	(void)unit;
	while ((c = RBUF) & 0100000)
		if (!(c & 020000))	/* drop framing errors (break) */
			ttyinput((c >> 8 & 7) + 1, c & 0377);
}

void dzxint(int unit)
{
	u16 csr;
	int c, line;
	(void)unit;
	while ((csr = CSR) & 0100000) {
		line = csr >> 8 & 7;
		if ((c = ttynext(line + 1)) < 0)
			TCR &= ~(1 << line);
		else
			TBUF = c;
	}
}

/* Once a second: carrier transitions. */
void dzpoll(void)
{
	u16 m;
	int i;
	if (!found)
		return;
	m = MSR >> 8;
	for (i = 0; i < 8; i++)
		ttycarrier(i + 1, m >> i & 1);
}
