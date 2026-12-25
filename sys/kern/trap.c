/**
 * @file trap.c
 * @brief Clock tick and the common trap entry.
 */
#include "kernel.h"

u32 now, uptime;
volatile u16 ticks, tickhi;	/* tickhi: ticks has wrapped */
volatile u8 subsec;		/* ticks into the second of now */
static u8 slice;		/* ticks into the scheduling slice */

void trap(struct frame *);

/**
 * @brief The KW11-L line clock interrupt, mach.hz times a second.
 *
 * Drives timed polls, CPU accounting, the 100 ms scheduling slice, the
 * one-second housekeeping (now, alarms, DZ11 polling) and the pri bump for
 * a process that ran its whole slice.
 */
void clock(struct frame *f)
{
	struct proc *p;

	if (!++ticks)
		tickhi++;
	rndevent(f->pc);		/* where the CPU was: a little jitter */
	kltick();
	ttywake();
	if (sockpend)		/* socket wakeups wait a tick at most */
		sockflush();
	if (seltimed && (int)(ticks - seldue) >= 0) {
		seltimed = 0;
		wakeup(&selwait);
	}
	if (cur && f->ps & 0140000)
		cur->ticks++;
	if ((slice += 10) >= mach.hz) {	/* a tenth of a second each */
		slice = 0;
		resched = 1;
		/* Those kept waiting come back up, or one that pri 0
		 * processes keep passing over would never run again. */
		for (p = proc; p < proc + nproc_hi; p++)
			if (p->state == P_RUN && p != cur && p->pri)
				p->pri--;
		if (cur && f->ps & 0140000 && cur->pri < 3)
			cur->pri++;	/* it used its whole slice */
	}
	/* counted apart: ticks wraps at a number hz does not divide */
	if (++subsec >= mach.hz) {
		subsec = 0;
		now++;
		uptime++;
		dzpoll();
		for (p = proc; p < proc + NPROC; p++)
			if (p->state != P_FREE && p->alarm && --p->alarm == 0)
				psignal(p, SIGALRM);
		wakeup(&now);
	}
}

/**
 * @brief Everything the vectors in low.s funnel into.
 * @param f  registers as pushed on entry; f->no is the vector
 *
 * Device interrupts are dispatched here, as are system calls (034) and
 * faults.  Faults in user mode become signals; in kernel mode they panic,
 * unless probe() or fpprobe() armed nofault to find out whether a device
 * or an FPU is fitted.  On the way out to user mode pending signals are
 * delivered and, if the slice is up, the CPU is given away.
 */
void trap(struct frame *f)
{
	int user = (f->ps & 0140000) != 0, sig = 0;

	switch (f->no) {
	case 0100: clock(f); break;
	case 060: klrint(0); break;
	case 064: klxint(0); break;
	case 0240: klsoft(); break;
	case 0120: modintr(); break;
	case 0154: raintr(); break;
	case 0160: rlintr(); break;
	case 0220: rkintr(); break;
	case 0254: rpintr(); break;
	case 034:
		if (!user)
			goto bad;
		spl(0);
		syscall(f);
		break;
	case 04:
		if (!user && nofault) {		/* probe() */
			f->pc = nofault;
			nofault = 0;
			return;
		}
		sig = SIGBUS;
		break;
	case 010:
		if (!user && nofault) {		/* fpprobe() */
			f->pc = nofault;
			nofault = 0;
			return;
		}
		sig = SIGILL;
		break;
	case 030:		/* EMT: map overlay r0 (an overlaid program) */
		if (user && !overlay(f->r0))
			break;
		sig = SIGTRAP;
		break;
	case 014: case 020: sig = SIGTRAP; break;
	case 0244: sig = SIGFPE; break;
	case 0250:
		sig = SIGSEGV;
		break;
	default:
		if (f->no >= 0300 && f->no < 0400) {
			floatint(f->no);
			break;
		}
	bad:
		printf("trap %o pc %o ps %o\n", f->no, f->pc, f->ps);
		panic("unexpected trap");
	}
	if (sig) {
		if (!user) {
			printf("mmr0 %o mmr2 %o sp %o\n", *(volatile u16 *)0177572,
			       *(volatile u16 *)0177576, (u16)(f + 1));
			goto bad;
		}
		if (f->no == 0250)
			*(volatile u16 *)0177572 = 1;	/* re-arm error latch */
		if (cur->sighand[sig] == 1)	/* cannot ignore a fault */
			cur->sighand[sig] = 0;
		psignal(cur, sig);
	}
	if (!user)
		return;
	spl(0);
	if (cur->sigpend)
		dosig(f);
	if (resched) {
		spl(0340);
		cur->state = P_RUN;
		sched();
		spl(0);
		if (cur->sigpend)
			dosig(f);
	}
}
