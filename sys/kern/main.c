#include "kernel.h"

/* Entered from low.s with the MMU on, at spl 7, on the scheduler's stack.
 * Not "main": gcc would insert a call to __main. */
u16 kclicks, topclick;

u8 rootdev;

void kmain(u16 tclicks, u16 dev);
void kmain(u16 tclicks, u16 dev)
{
	u16 first = tclicks + 01000 + KSTKCL;	/* text, 32K data, stack */
	u16 top = *(volatile u16 *)0177760 + 1;	/* 11/70 size register */

	rootdev = dev;
	kclicks = first;
	topclick = top;
	cninit();
	printf("\npdp11_os\n");
	memfree(first, top - first);
	printf("mem %lu KB\n", (u32)top >> 4);
	binit();
	rpinit();
	rlinit();
	klinit();
	dzinit();
	ptyinit();
	proc0();
	printf("free %lu KB\n", (u32)memavail() >> 4);
	*(volatile u16 *)0177546 = 0100;	/* KW11-L clock interrupts */
	scheduler();
}
