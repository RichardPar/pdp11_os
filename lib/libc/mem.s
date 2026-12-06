/* memcpy, memset: used by both the kernel and libc.  Word loops, eight
 * words to a pass: the loop overhead is as dear as the move itself. */
	.text
	.globl	_memcpy, _memset
_memcpy:
	mov	r2, -(sp)
	mov	r3, -(sp)
	mov	6(sp), r0
	mov	010(sp), r1
	mov	012(sp), r2
	beq	9f
	mov	r0, -(sp)
	bis	r1, (sp)
	bit	$1, (sp)+
	bne	2f
	mov	r2, -(sp)
	clc
	ror	r2
	beq	1f
	mov	r2, r3
	ash	$-3, r3
	beq	4f
3:	mov	(r1)+, (r0)+
	mov	(r1)+, (r0)+
	mov	(r1)+, (r0)+
	mov	(r1)+, (r0)+
	mov	(r1)+, (r0)+
	mov	(r1)+, (r0)+
	mov	(r1)+, (r0)+
	mov	(r1)+, (r0)+
	sob	r3, 3b
4:	bic	$0177770, r2
	beq	1f
5:	mov	(r1)+, (r0)+
	sob	r2, 5b
1:	bit	$1, (sp)+
	beq	9f
	movb	(r1), (r0)
	br	9f
2:	movb	(r1)+, (r0)+
	sob	r2, 2b
9:	mov	6(sp), r0
	mov	(sp)+, r3
	mov	(sp)+, r2
	rts	pc
_memset:
	mov	r2, -(sp)
	mov	r3, -(sp)
	mov	6(sp), r0
	mov	010(sp), r1
	mov	012(sp), r2
	beq	9f
	bic	$0177400, r1
	bit	$1, r0
	beq	3f
	movb	r1, (r0)+		/* odd start: one byte to align */
	dec	r2
	beq	9f
3:	mov	r1, -(sp)		/* the byte in both halves of a word */
	swab	r1
	bis	(sp)+, r1
	mov	r2, -(sp)
	clc
	ror	r2
	beq	5f
	mov	r2, r3
	ash	$-3, r3
	beq	6f
4:	mov	r1, (r0)+
	mov	r1, (r0)+
	mov	r1, (r0)+
	mov	r1, (r0)+
	mov	r1, (r0)+
	mov	r1, (r0)+
	mov	r1, (r0)+
	mov	r1, (r0)+
	sob	r3, 4b
6:	bic	$0177770, r2
	beq	5f
7:	mov	r1, (r0)+
	sob	r2, 7b
5:	bit	$1, (sp)+
	beq	9f
	movb	r1, (r0)
9:	mov	6(sp), r0
	mov	(sp)+, r3
	mov	(sp)+, r2
	rts	pc
