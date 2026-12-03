/* DZ11, 8 lines at 0160100, vector 0300.  Line n is tty minor n + 1. */
#include "../kern/kernel.h"

#define CSR (*(volatile u16 *)0160100)
#define RBUF (*(volatile u16 *)0160102)	/* read */
#define LPR (*(volatile u16 *)0160102)	/* write */
#define TCR (*(volatile u16 *)0160104)
#define MSR (*(volatile u16 *)0160106)	/* read */
#define TBUF (*(volatile u8 *)0160106)	/* write */

void dzinit(void)
{
	int i;
	CSR = 020;			/* master clear */
	while (CSR & 020)
		;
	for (i = 0; i < 8; i++)
		LPR = i | 030 | 016 << 8 | 010000;	/* 8N1, 9600, rx on */
	TCR = 0177400;			/* DTR on every line */
	CSR = 040140;			/* TIE, RIE, scan enable */
}

void dzstart(int line) { TCR |= 1 << line; }

void dzrint(void)
{
	u16 c;
	while ((c = RBUF) & 0100000)
		if (!(c & 020000))	/* drop framing errors (break) */
			ttyinput((c >> 8 & 7) + 1, c & 0377);
}

void dzxint(void)
{
	u16 csr;
	int c, line;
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
	u16 m = MSR >> 8;
	int i;
	for (i = 0; i < 8; i++)
		ttycarrier(i + 1, m >> i & 1);
}
