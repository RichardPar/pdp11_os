/* RL01/RL02 boot block.  Loaded at 0 by the ROM and run there, MMU off, with
 * r0 = unit and the heads on track 0.  Reads the second-stage loader (blocks
 * 1-14, sectors 2-29) to 0140000 and jumps to it with r0 = disk number. */
	.text
	.globl	start
start:
	nop
	mov	$0140000, sp
	bic	$0177774, r0
	mov	$0174400, r1		/* RLCS */
	mov	$0140000, 2(r1)		/* RLBA */
	mov	$2, 4(r1)		/* RLDA: track 0 sector 2 */
	mov	$-3584, 6(r1)		/* RLMP: 14 blocks */
	mov	r0, r2
	swab	r2
	bis	$014, r2		/* read */
	mov	r2, (r1)
1:	tstb	(r1)
	bpl	1b
	tst	(r1)
	bmi	2f
	inc	r0
	jmp	*$0140000
2:	halt
	br	2b
	.org	0776
	.word	0
