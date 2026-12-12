/**
 * @file main.c
 * @brief Kernel start-up.
 */
#include "kernel.h"

/* Entered from low.s with the MMU on, at spl 7, on the scheduler's stack.
 * Not "main": gcc would insert a call to __main. */
u16 kclicks, topclick;

u8 rootdev;
struct machinfo mach;

/* Find out what is fitted, for sysinfo(1).  Every probe() is a bus-error test. */
static void survey(u16 top)
{
	extern char etext[], edata[];
	static volatile u16 *const at[] = {
		(u16 *)0177746, (u16 *)0170200, (u16 *)0176700, (u16 *)0174400,
		(u16 *)0160100, (u16 *)0174510, (u16 *)0177546, (u16 *)0177404,
		(u16 *)0174456, (u16 *)0172152 };
	int i;
	for (i = 0; i < 10; i++)
		if (probe(at[i]))
			mach.dev |= 1 << i;
	/* the 11/70: a system ID register and memory system error registers;
	 * a J-11 board: a maintenance register without them */
	if (probe((u16 *)0177764) && probe((u16 *)0177740)) {
		mach.cpu = M_1170;
		mach.sysid = *(volatile u16 *)0177764;
		mach.model = 70;
	} else if (probe((u16 *)0177750)) {
		/* The maintenance register: bit 9 is set on a Unibus machine, bits 7:4 name
		 * the board: KDJ11-A is the 11/73, KDJ11-B the 11/84 (Unibus) and, on Q-bus,
		 * the 11/83 or the 11/73B, KDJ11-D the 11/53, KDJ11-E the 11/93 and 11/94.
		 * Nothing in the registers tells an 11/83 from an 11/73B, so the model of a
		 * Q-bus KDJ11-B is left unknown (0) rather than guessed. */
		u16 m = *(volatile u16 *)0177750, t = m >> 4 & 15, u = m & 01000;
		mach.cpu = t ? M_J11 : probe((u16 *)0177754) ? M_1144 : M_OTHER;
		mach.board = t;
		switch (t) {
		case 1: mach.model = 73; break;
		case 2: mach.model = u ? 84 : 0; break;
		case 4: mach.model = 53; break;
		case 5: mach.model = u ? 94 : 93; break;
		default: mach.model = mach.cpu == M_1144 ? 44 : 0;
		}
	} else
		mach.cpu = M_OTHER;
	mach.fpu = fpprobe();
	mach.mem = top >> 4;
	mach.ktext = (u16)etext;
	mach.kdata = (u16)edata;
	for (i = 1; i < 4; i++)
		mach.kl += probe((u16 *)(0176470 + (i << 3)));
	mach.nproc = NPROC;
	mach.npty = NPTY;
	mach.hz = LINE_HZ;
}

/**
 * @brief First C code.  Sets the machine up, makes process 1, never returns.
 * @param tclicks  size of the kernel text in clicks (from the boot block)
 * @param dev      disk device the system was booted from
 */
void kmain(u16 tclicks, u16 dev);
void kmain(u16 tclicks, u16 dev)
{
	u16 first = tclicks + 01000 + KSTKCL;	/* text, 32K data, stack */
	u16 top = memsize();

	rootdev = dev;
	kclicks = first;
	topclick = top;
	cninit();
	printf("\npdp11_os\n");
	memfree(first, top - first);
	printf("mem %lu KB\n", (u32)top >> 4);
	survey(top);
	if (mach.model)
		printf("cpu 11/%d\n", mach.model);
	else if (mach.board == 2)
		printf("cpu KDJ11-B\n");	/* an 11/83 or an 11/73B: not told apart */
	if (!QBUS)
		*(volatile u16 *)0172516 |= 040;	/* Unibus map on */
	binit();
	iinit();
	rpinit();
	rainit();
	rlinit();
	rkinit();
	klinit();
	dzinit();
	ptyinit();
	proc0();
	printf("free %lu KB\n", (u32)memavail() >> 4);
	if (mach.dev & D_CLOCK)		/* without it the clock is always on */
		*(volatile u16 *)0177546 = 0100;
	scheduler();
}
