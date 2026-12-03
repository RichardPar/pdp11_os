/* RP06 boot block.  Loaded at 0 by the ROM: r0 = unit, r1 = RPCS1.
 * (r1 is set again here, not trusted.)  Linked at 0157000; moves itself there, then reads the kernel
 * (blocks 1..) to address 0 and jumps to it.  MMU is off. */
	.text
	.globl	start
start:
	nop
	mov	$0157000, sp
	clr	r2
	mov	sp, r3
1:	mov	(r2)+, (r3)+
	cmp	r2, $01000
	blo	1b
	jmp	*$high
high:
	mov	$0176700, r1
	mov	$010000, 032(r1)	/* RPOF: 16-bit format */
	mov	kwc, 2(r1)		/* RPWC */
	clr	4(r1)			/* RPBA */
	mov	$1, 6(r1)		/* RPDA: track 0 sector 1 */
	clr	034(r1)			/* RPDC */
	mov	$071, (r1)		/* READ + GO */
2:	tstb	(r1)
	bpl	2b
	bit	$040000, (r1)		/* TRE */
	bne	3f
	clr	pc
3:	halt
	br	3b
	.org	0776
kwc:	.word	0			/* -(kernel words), set by mkdisk */
