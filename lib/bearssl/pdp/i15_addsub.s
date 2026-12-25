/* br_i15_add, br_i15_sub, br_ccopy: BearSSL's constant-time limb loops (src/int/i15_add.c, i15_sub.c, src/codec/ccopy.c)
 * in assembler.  No branch depends on ctl (0 or 1): it becomes an all-ones or all-zero mask, as BearSSL's MUX does.  A
 * limb is 15 bits in a 16-bit word, so a + b + carry and a - b - borrow fit in 16 bits and their bit 15 is the carry or
 * borrow.  The return value, a uint32_t, comes in r0:r1 (high, low); arguments are on the stack, a long as high word
 * first.
 *
 *	uint32_t br_i15_add(uint16_t *a, const uint16_t *b, uint32_t ctl)	a += b if ctl, the carry out
 *	uint32_t br_i15_sub(uint16_t *a, const uint16_t *b, uint32_t ctl)	a -= b if ctl, the borrow out
 *	void br_ccopy(uint32_t ctl, void *dst, const void *src, size_t len)	dst = src if ctl */

	.text
	.even
	.globl	_br_i15_add
_br_i15_add:
	mov	r2,-(sp)
	mov	r3,-(sp)
	mov	r4,-(sp)
	mov	r5,-(sp)
	mov	10(sp),r1		/* a */
	mov	(r1),r0			/* END, the end of a's limbs: a + 2 + 2 * ((a[0] + 15) >> 4) */
	add	$15,r0
	ash	$-4,r0
	asl	r0
	add	r1,r0
	add	$2,r0
	mov	r0,-(sp)
	mov	14(sp),r0		/* b */
	add	$2,r0
	add	$2,r1
	clr	r2			/* the carry */
	mov	18(sp),r4		/* ctl, 0 or 1, as a mask */
	neg	r4
	mov	r4,r3
	com	r3			/* r4: all ones if ctl, r3: its complement */
add1:
	mov	(r0)+,r5
	add	(r1),r5
	add	r2,r5
	mov	r5,r2
	asl	r2			/* bit 15 into C */
	mov	$0,r2
	rol	r2
	bic	$32768,r5
	bic	r3,r5			/* the new limb if ctl */
	bic	r4,(r1)			/* the old one if not */
	bis	r5,(r1)+
	cmp	r1,(sp)
	bne	add1
	tst	(sp)+
	mov	r2,r1
	clr	r0
	mov	(sp)+,r5
	mov	(sp)+,r4
	mov	(sp)+,r3
	mov	(sp)+,r2
	rts	pc

	.globl	_br_i15_sub
_br_i15_sub:
	mov	r2,-(sp)
	mov	r3,-(sp)
	mov	r4,-(sp)
	mov	r5,-(sp)
	mov	10(sp),r1		/* a */
	mov	(r1),r0			/* END, the end of a's limbs: a + 2 + 2 * ((a[0] + 15) >> 4) */
	add	$15,r0
	ash	$-4,r0
	asl	r0
	add	r1,r0
	add	$2,r0
	mov	r0,-(sp)
	mov	14(sp),r0		/* b */
	add	$2,r0
	add	$2,r1
	clr	r2			/* the borrow */
	mov	18(sp),r4		/* ctl, 0 or 1, as a mask */
	neg	r4
	mov	r4,r3
	com	r3			/* r4: all ones if ctl, r3: its complement */
sub1:
	mov	(r1),r5
	sub	(r0)+,r5
	sub	r2,r5
	mov	r5,r2
	asl	r2			/* bit 15 into C */
	mov	$0,r2
	rol	r2
	bic	$32768,r5
	bic	r3,r5			/* the new limb if ctl */
	bic	r4,(r1)			/* the old one if not */
	bis	r5,(r1)+
	cmp	r1,(sp)
	bne	sub1
	tst	(sp)+
	mov	r2,r1
	clr	r0
	mov	(sp)+,r5
	mov	(sp)+,r4
	mov	(sp)+,r3
	mov	(sp)+,r2
	rts	pc

