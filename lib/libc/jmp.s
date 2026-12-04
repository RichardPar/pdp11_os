/* setjmp, longjmp.  A jmp_buf holds r2-r5, sp and the return address:
 * r0 and r1 are the caller's to lose across a call. */
	.text
	.globl	_setjmp, _longjmp
_setjmp:
	mov	2(sp), r0
	mov	r2, (r0)+
	mov	r3, (r0)+
	mov	r4, (r0)+
	mov	r5, (r0)+
	mov	sp, (r0)+
	mov	(sp), (r0)
	clr	r0
	rts	pc
_longjmp:
	mov	2(sp), r1
	mov	4(sp), r0
	bne	1f
	inc	r0		/* setjmp returns 1 for longjmp(b, 0) */
1:	mov	(r1)+, r2
	mov	(r1)+, r3
	mov	(r1)+, r4
	mov	(r1)+, r5
	mov	(r1)+, sp
	mov	(r1), (sp)
	rts	pc
