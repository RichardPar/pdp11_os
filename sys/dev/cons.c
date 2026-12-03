/* Console DL11. */
#include "../kern/kernel.h"

#define RCSR (*(volatile u16 *)0177560)
#define RBUF (*(volatile u16 *)0177562)
#define XCSR (*(volatile u16 *)0177564)
#define XBUF (*(volatile u16 *)0177566)

void cninit(void)
{
	ttycarrier(0, 1);
	RCSR = 0100;
}

/* Polled output for kernel messages. */
void cnputc(int c)
{
	while (!(XCSR & 0200))
		;
	XBUF = c & 0377;
	while (!(XCSR & 0200))
		;
}

/* Enabling interrupts while ready raises one at once. */
void cnstart(void) { XCSR |= 0100; }
void cnrint(void) { ttyinput(0, RBUF & 0377); }

void cnxint(void)
{
	int c;
	if (!(XCSR & 0200))
		return;
	if ((c = ttynext(0)) < 0)
		XCSR &= ~0100;
	else
		XBUF = c;
}
