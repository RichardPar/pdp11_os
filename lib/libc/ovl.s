/* Calls between overlays.  ld puts a stub for each function of an overlay
 * in the base, and makes every call from outside the overlay go to it:
 *
 *	_f:	mov	$n, r0		overlay n
 *		mov	$f, r1		where f is in it
 *		jmp	*$__ovcall
 *
 * Neither compiler passes anything in r0 or r1.  A call within the overlay
 * mapped goes straight on.  Otherwise the caller's return address and
 * overlay go on a stack here, the callee returns to ovret, which maps the
 * caller's again, keeping r0 and r1 (the result) as they were.  EMT maps
 * overlay r0 (the kernel's overlay()); __ovno says which is, or is about to
 * be, mapped, so a signal handler called through a stub puts back the right
 * one when it returns.  setjmp and longjmp (jmp.s) keep both. */
	.globl	__ovcall, __ovno, __osp
	NOST = 64		/* calls from one overlay into another, nested */
	.text
__ovcall:
	cmp	r0, __ovno
	bne	1f
	jmp	(r1)
1:	mov	r1, -(sp)
	mov	__osp, r1
	bne	2f
	mov	$ostk, r1
2:	cmp	r1, $ostk+NOST*4
	bhis	full
	mov	2(sp), (r1)+	/* the caller's return address, */
	mov	__ovno, (r1)+	/* its overlay */
	mov	r1, __osp
	mov	$ovret, 2(sp)
	mov	r0, __ovno
	emt	0
	rts	pc		/* to the function */
full:	iot			/* too many calls between overlays at once */

ovret:	mov	r1, -(sp)
	mov	r0, -(sp)
	mov	__osp, r1
	mov	-(r1), r0
	mov	r0, __ovno
	emt	0
	mov	-(r1), r0
	mov	r1, __osp
	mov	2(sp), r1
	mov	r0, 2(sp)	/* the return address where r1 was */
	mov	(sp)+, r0
	rts	pc

	.lcomm	ostk, NOST*4
