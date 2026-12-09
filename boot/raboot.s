/* MSCP boot block (UDA50, UD33, RQDX3...), at 0172150.  Loaded at 0 by the
 * console ROM with r0 = the unit, and run there with the MMU off.  Starts the
 * controller again, brings the unit online and reads the second-stage loader
 * (blocks 1-14) to 0140000, as DEC's boot ROMs do with a ring of one entry
 * each way.  The loader is passed the disk device: 23 + unit. */
	.text
	.globl	start
start:
	nop
	mov	$0140000, sp
	mov	$0172150, r1		/* IP */
	mov	r1, r2
	mov	$it, r4
	mov	$04000, r5		/* step 1 */
	clr	(r2)+			/* initialise; r2 = SA */
1:	tst	(r2)
	bpl	2f
	halt
2:	bit	r5, (r2)		/* step reached? */
	beq	1b
	mov	(r4)+, (r2)
	asl	r5
	bpl	1b			/* r5 ends as 0100000: the controller owns it */
	jsr	pc, setup
	mov	$16, *$07100		/* online */
	mov	r0, *$07110
	mov	$011, *$07114
	jsr	pc, go
	jsr	pc, setup
	mov	$32, *$07100		/* read 14 blocks from block 1 */
	mov	r0, *$07110
	mov	$041, *$07114
	mov	$7168, *$07120
	mov	$0140000, *$07124
	mov	$1, *$07140
	jsr	pc, go
	add	$23, r0			/* disk device RA0 + unit */
	jmp	*$0140000

/* The packets are at 07000 (response) and 07100 (command), the rings at 07204. */
setup:	mov	$07000, r2
1:	clr	(r2)+
	cmp	r2, $07204
	blo	1b
	rts	pc

go:	mov	$07004, (r2)+
	mov	r5, (r2)+
	mov	$07104, (r2)+
	mov	r5, (r2)
	tst	(r1)			/* wake the controller */
1:	tst	*$07206
	bmi	1b
	mov	*$07016, r4		/* status */
	mov	r4, r2
	bic	$0177740, r2		/* status, without the subcode */
	bne	2f
	rts	pc
/* failed: print "?DU", the end packet's opcode and status, and the unit,
 * all in octal, and halt: 0211 is the reply to ONLINE, 0241 to READ */
2:	mov	$msg, r2
3:	movb	(r2)+, r3
	beq	4f
	jsr	pc, putc
	br	3b
4:	mov	*$07014, r2
	jsr	pc, oct
	mov	$040, r3
	jsr	pc, putc
	mov	r4, r2
	jsr	pc, oct
	mov	$040, r3
	jsr	pc, putc
	mov	r0, r2
	jsr	pc, oct
	mov	$015, r3		/* so that the last digit is out before the halt */
	jsr	pc, putc
	mov	$012, r3
	jsr	pc, putc
5:	halt
	br	5b

oct:	clr	r3			/* r2 as six octal digits */
	asl	r2
	rol	r3
	add	$060, r3
	jsr	pc, putc
	mov	$5, r1
1:	clr	r3
	mov	$3, r5
2:	asl	r2
	rol	r3
	dec	r5
	bne	2b
	add	$060, r3
	jsr	pc, putc
	sob	r1, 1b
	rts	pc

putc:	tstb	*$0177564
	bpl	putc
	movb	r3, *$0177566
	rts	pc

msg:	.asciz	"\r\n?DU "
	.even
it:	.word	0100000, 07204, 0, 1	/* one entry each way, no interrupts; area; go */
	.org	0776
	.word	0
