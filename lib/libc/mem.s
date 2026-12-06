/* memcpy, memset: used by both the kernel and libc */
	.text
	.globl	_memcpy, _memset
_memcpy:
	mov	r2, -(sp)
	mov	4(sp), r0
	mov	6(sp), r1
	mov	010(sp), r2
	beq	9f
	mov	r0, -(sp)
	bis	r1, (sp)
	bit	$1, (sp)+
	bne	2f
	mov	r2, -(sp)
	clc
	ror	r2
	beq	1f
0:	mov	(r1)+, (r0)+
	sob	r2, 0b
1:	bit	$1, (sp)+
	beq	9f
	movb	(r1), (r0)
	br	9f
2:	movb	(r1)+, (r0)+
	sob	r2, 2b
9:	mov	4(sp), r0
	mov	(sp)+, r2
	rts	pc
_memset:
	mov	r2, -(sp)
	mov	4(sp), r0
	mov	6(sp), r1
	mov	010(sp), r2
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
4:	mov	r1, (r0)+
	sob	r2, 4b
5:	bit	$1, (sp)+
	beq	9f
	movb	r1, (r0)
9:	mov	4(sp), r0
	mov	(sp)+, r2
	rts	pc
