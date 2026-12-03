/* Second-stage loader entry, at 0140000 with the MMU off, r0 = disk number
 * (0 rp0, 1-4 rl0-rl3), which is passed on to the kernel.  Maps everything
 * one to one (18-bit, no D space), then moves to 192 KB, still at virtual
 * 0140000, so that the kernel can be read to 0 whatever its size. */
	.text
	.globl	start, _load, _halt
start:
	mov	$0340, *$0177776
	mov	$0160000, sp
	mov	r0, -(sp)		/* for the kernel */
	mov	r0, -(sp)		/* for load() */
	clr	*$0177572
	clr	*$0172516
	mov	$0172340, r0		/* kernel I page addresses */
	mov	$0172300, r1
	clr	r2
	mov	$8, r3
1:	mov	r2, (r0)+
	mov	$077406, (r1)+
	add	$0200, r2
	sob	r3, 1b
	mov	$07600, *$0172356	/* page 7: I/O page */
	mov	$06000, *$0172352	/* page 5: window on 192 KB */
	mov	$1, *$0177572
	mov	$0140000, r0
	mov	$0120000, r1
	mov	$4096, r3
2:	mov	(r0)+, (r1)+
	sob	r3, 2b
	mov	$06000, *$0172354	/* the same code, at 192 KB */
	jsr	pc, _load
	tst	(sp)+
	mov	(sp)+, r0
	jmp	*$0			/* the kernel turns the MMU off first */
_halt:
	halt
	br	_halt
