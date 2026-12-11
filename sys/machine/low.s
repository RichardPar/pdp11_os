/* Kernel entry, vectors, traps, context switch.  PDP-11/70, split I/D.
 * .data starts at kernel D address 0, where the CPU fetches vectors. */
	PS = 0177776

	.data
	.org	04
	.word	t4, 0340, t10, 0340, t14, 0340, t20, 0340, t24, 0340
	.word	t30, 0340, t34, 0340
	.org	060
	.word	t60, 0340, t64, 0340
	.org	0100
	.word	t100, 0340
	.org	0114
	.word	t114, 0340
	.org	0120
	.word	t120, 0340
	.org	0154
	.word	t154, 0340
	.org	0160
	.word	t160, 0340
	.org	0220
	.word	t220, 0340
	.org	0240
	.word	t240, 040, t244, 0340, t250, 0340, t254, 0340	/* 240: PIRQ, level 1 */
	.org	0300
	.irp	n, 0300,0304,0310,0314,0320,0324,0330,0334,0340,0344,0350,0354,0360,0364,0370,0374
	.word	t\n, 0340
	.endr
	.org	0400

	.text
	.globl	start, _etext, _edata, _end, _kmain, _trap
start:
	mov	$0340, *$PS
	mov	r0, r4			/* root disk, from the loader */
	clr	*$0177572		/* MMU off: the loader left it on */
	mov	$_etext, r5
	add	$077, r5
	ash	$-6, r5
	bic	$0176000, r5		/* r5 = kernel text clicks */
	mov	$0172340, r0		/* kernel I: identity */
	mov	$0172300, r1
	clr	r2
	mov	$8, r3
1:	mov	r2, (r0)+
	mov	$077406, (r1)+
	add	$0200, r2
	sob	r3, 1b
	mov	$0172360, r0		/* kernel D: 32 KB after text */
	mov	$0172320, r1
	mov	r5, r2
	mov	$8, r3
1:	mov	r2, (r0)+
	mov	$077406, (r1)+
	add	$0200, r2
	sob	r3, 1b
	mov	$0177600, *$0172376	/* page 7: I/O page */
	mov	r5, r2			/* page 6: stack, top 4 KB only */
	add	$0700, r2		/* 01000 clicks of data - 0100 */
	mov	r2, *$0172374
	mov	$040016, *$0172334
	mov	$025, *$0172516		/* 22-bit, kernel+user D space */
	mov	$1, *$0177572
	mov	$0160000, sp
	mov	$_edata, r0
1:	cmp	r0, $_end
	bhis	2f
	clrb	(r0)+
	br	1b
2:	mov	$040, r0		/* unused vectors -> stray */
3:	tst	(r0)
	bne	4f
	mov	$tstray, (r0)
	mov	$0340, 2(r0)
4:	add	$4, r0
	cmp	r0, $0400
	blo	3b
	mov	r4, -(sp)
	mov	r5, -(sp)
	jsr	pc, _kmain
	halt

	.macro	T num
	mov	r0, -(sp)
	mov	$\num, r0
	jmp	*$common
	.endm
t4:	T 04
t10:	T 010
t14:	T 014
t20:	T 020
t24:	T 024
t30:	T 030
t34:	T 034
t60:	T 060
t64:	T 064
t100:	T 0100
t114:	T 0114
t120:	T 0120
t154:	T 0154
t160:	T 0160
t220:	T 0220
t240:	T 0240
t244:	T 0244
t250:	T 0250
t254:	T 0254
	.irp	n, 0300,0304,0310,0314,0320,0324,0330,0334,0340,0344,0350,0354,0360,0364,0370,0374
t\n:	T \n
	.endr
tstray:	T 0

/* Builds struct frame (kernel.h) and calls trap(&frame). */
common:
	mov	r1, -(sp)
	mov	r2, -(sp)
	mov	r3, -(sp)
	mov	r4, -(sp)
	mov	r5, -(sp)
	mfpd	sp
	mov	r0, -(sp)
	mov	sp, r0
	mov	r0, -(sp)
	jsr	pc, _trap
	tst	(sp)+
	.globl	_trapret
_trapret:
	tst	(sp)+
	bit	$0140000, 020(sp)
	beq	1f
	mov	$030340, *$PS		/* previous mode = user */
	mtpd	sp
	br	2f
1:	tst	(sp)+
2:	mov	(sp)+, r5
	mov	(sp)+, r4
	mov	(sp)+, r3
	mov	(sp)+, r2
	mov	(sp)+, r1
	mov	(sp)+, r0
	rtt

/* swtch(u16 *save, u16 sp, u16 kdsa6): call at spl 7 */
	.globl	_swtch
_swtch:
	mov	2(sp), r0
	mov	4(sp), r1
	mov	r2, -(sp)
	mov	r3, -(sp)
	mov	r4, -(sp)
	mov	r5, -(sp)
	mov	016(sp), r2
	mov	sp, (r0)
	mov	r2, *$0172374
	mov	r1, sp
	mov	(sp)+, r5
	mov	(sp)+, r4
	mov	(sp)+, r3
	mov	(sp)+, r2
	rts	pc

/* u16 div32(u16 hi, u16 lo, u16 d, u16 *rem): hi:lo / d with the EIS divide,
 * instead of libgcc's.  The quotient must fit 15 bits and d be below 32768. */
	.globl	_div32
_div32:
	mov	2(sp), r0
	mov	4(sp), r1
	div	6(sp), r0
	mov	r2, -(sp)
	mov	012(sp), r2
	mov	r1, (r2)
	mov	(sp)+, r2
	rts	pc

/* u16 spl(u16 new): set priority, return the old one */
	.globl	_spl
_spl:
	mov	*$PS, r0
	bic	$0177437, r0
	mov	2(sp), r1
	movb	r1, *$PS
	rts	pc

/* int probe(addr): does a word read of addr respond?  trap() resumes at
 * nofault when a bus error hits the kernel. */
	.data
	.globl	_nofault
	.even
_nofault: .word	0
	.text
	.globl	_probe
_probe:
	mov	$1f, _nofault
	mov	2(sp), r0
	tst	(r0)
	clr	_nofault
	mov	$1, r0
	rts	pc
1:	clr	r0
	rts	pc

/* int fpprobe(void): is there an FP11?  Without one, setd is a reserved
 * instruction, which trap() also resumes at nofault. */
	.globl	_fpprobe
_fpprobe:
	mov	$1f, _nofault
	setd
	clr	_nofault
	mov	$1, r0
	rts	pc
1:	clr	r0
	rts	pc

/* Where a new child first runs: load its FP registers, then return from
 * the trap.  0150000 is the bottom of the kernel stack. */
	.globl	_forkret
_forkret:
	tstb	_mach+1			/* mach.fpu */
	beq	_trapret
	mov	$0150000, -(sp)
	jsr	pc, _fprestore
	tst	(sp)+
	jmp	_trapret

/* void fpsave(struct fpregs *), fprestore(const struct fpregs *): the
 * FP11's status and six registers.  Only on a machine with one.  040200 is
 * double precision with interrupts off, so that no value can trap here;
 * ac4 and ac5 can only be reached through another register. */
	.globl	_fpsave, _fprestore
_fpsave:
	mov	2(sp), r0
	stfps	(r0)+
	ldfps	$040200
	std	ac0, (r0)+
	std	ac1, (r0)+
	std	ac2, (r0)+
	std	ac3, (r0)+
	ldd	ac4, ac0
	std	ac0, (r0)+
	ldd	ac5, ac0
	std	ac0, (r0)+
	rts	pc
_fprestore:
	mov	2(sp), r0
	mov	r0, r1
	ldfps	$040200
	add	$042, r0		/* fps and ac0-3: to ac4 */
	ldd	(r0)+, ac0
	std	ac0, ac4
	ldd	(r0)+, ac0
	std	ac0, ac5
	mov	r1, r0
	tst	(r0)+
	ldd	(r0)+, ac0
	ldd	(r0)+, ac1
	ldd	(r0)+, ac2
	ldd	(r0)+, ac3
	ldfps	(r1)
	rts	pc

	.globl	_cpuwait, _cpuhalt
_cpuwait:
	wait
	rts	pc
_cpuhalt:
	halt
	br	_cpuhalt

/* void cpuboot(u16 click, u16 dev): move the 7 KB loader staged at click to
 * 0140000, over the kernel's own memory, turn the MMU off, reset the bus and
 * enter the loader with r0 = dev.  This code is low in kernel I space, which
 * is mapped one to one and is not overwritten; no memory but the two windows
 * is used once they are set.  Called at priority 7. */
	.globl	_cpuboot
_cpuboot:
	mov	2(sp), r4
	mov	4(sp), r5
3:	tstb	*$0177564		/* let the console finish */
	bpl	3b
	mov	r4, *$0172360		/* kernel D page 0: the staged copy */
	mov	$01400, *$0172362	/* page 1: 0140000 */
	clr	r0
	mov	$020000, r1
	mov	$3584, r2
1:	mov	(r0)+, (r1)+
	sob	r2, 1b
	clr	*$0177572
	clr	*$0172516
	reset				/* stop any device still at work */
	mov	r5, r0
	jmp	*$0140000

/* void ufetch6(u16 *dst, u16 va): six words of the user's D space, read with
 * mfpd.  Only for addresses known to be mapped (the stack page), and only
 * while the previous mode is still the user's, which it is on entry to a
 * system call. */
	.globl	_ufetch6
_ufetch6:
	mov	2(sp), r1
	mov	4(sp), r0
	.rept	6
	mfpd	(r0)+
	mov	(sp)+, (r1)+
	.endr
	rts	pc
