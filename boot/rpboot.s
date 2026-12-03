/* RP06 boot block.  Loaded at 0 by the ROM and run there, MMU off.  Reads
 * the second-stage loader (blocks 1-14) to 0140000 and jumps to it. */
	.text
	.globl	start
start:
	nop
	mov	$0140000, sp
	mov	$0176700, r1		/* RPCS1 */
	mov	$010000, 032(r1)	/* RPOF: 16-bit format */
	mov	$-3584, 2(r1)		/* RPWC: 14 blocks */
	mov	$0140000, 4(r1)		/* RPBA */
	clr	050(r1)			/* RPBAE */
	mov	$1, 6(r1)		/* RPDA: track 0 sector 1 */
	clr	034(r1)			/* RPDC */
	mov	$071, (r1)		/* READ + GO */
1:	tstb	(r1)
	bpl	1b
	bit	$040000, (r1)		/* TRE */
	bne	2f
	clr	r0			/* disk number */
	jmp	*$0140000
2:	halt
	br	2b
	.org	0776
	.word	0
