/* memcpy, memset: used by both the kernel and libc.  Loops of eight to a
 * pass: the loop overhead is as dear as the move itself.  memcpy moves words
 * when both ends are even, or both odd after a byte; one odd and one even,
 * as a byte stream in a ring often is, can only go a byte at a time. */
	.text
	.globl	_memcpy, _memset
_memcpy:
	mov	r2, -(sp)
	mov	r3, -(sp)
	mov	6(sp), r0
	mov	010(sp), r1
	mov	012(sp), r2
	beq	9f
	mov	r0, r3
	bis	r1, r3
	bit	$1, r3
	beq	0f			/* both even */
	mov	r0, r3
	add	r1, r3
	bit	$1, r3
	bne	2f			/* one odd, one even: bytes */
	movb	(r1)+, (r0)+		/* both odd: a byte, then words */
	dec	r2
	beq	9f
0:	mov	r2, -(sp)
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
2:	mov	r2, r3			/* r2 / 8, unsigned */
	clc
	ror	r3
	ash	$-2, r3
	beq	6f
7:	movb	(r1)+, (r0)+
	movb	(r1)+, (r0)+
	movb	(r1)+, (r0)+
	movb	(r1)+, (r0)+
	movb	(r1)+, (r0)+
	movb	(r1)+, (r0)+
	movb	(r1)+, (r0)+
	movb	(r1)+, (r0)+
	sob	r3, 7b
6:	bic	$0177770, r2
	beq	9f
8:	movb	(r1)+, (r0)+
	sob	r2, 8b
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
