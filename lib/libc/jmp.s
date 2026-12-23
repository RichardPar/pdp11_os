/* setjmp, longjmp.  A jmp_buf holds r2-r5, sp and the return address, r0
 * and r1 being the caller's to lose across a call; and for an overlaid
 * program (see ovl.s) the overlay mapped and the depth of the calls between
 * overlays, which longjmp puts back. */
	.data
	.globl	__ovno, __osp
__ovno:	.word	0		/* the overlay mapped: ovl.s */
__osp:	.word	0
	.text
	.globl	_setjmp, _longjmp
_setjmp:
	mov	2(sp), r0
	mov	r2, (r0)+
	mov	r3, (r0)+
	mov	r4, (r0)+
	mov	r5, (r0)+
	mov	sp, (r0)+
	mov	(sp), (r0)+
	mov	__ovno, (r0)+
	mov	__osp, (r0)
	clr	r0
	rts	pc
_longjmp:
	mov	2(sp), r1
	mov	016(r1), __osp
	mov	014(r1), r0
	cmp	r0, __ovno
	beq	1f
	mov	r0, __ovno
	emt	0		/* map it again */
1:	mov	4(sp), r0
	bne	1f
	inc	r0		/* setjmp returns 1 for longjmp(b, 0) */
1:	mov	(r1)+, r2
	mov	(r1)+, r3
	mov	(r1)+, r4
	mov	(r1)+, r5
	mov	(r1)+, sp
	mov	(r1), (sp)
	rts	pc
