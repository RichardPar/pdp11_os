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
	.globl	_br_ccopy
_br_ccopy:
	mov	r2,-(sp)
	mov	r3,-(sp)
	mov	r4,-(sp)
	mov	r5,-(sp)
	mov	14(sp),r1		/* dst */
	mov	16(sp),r0		/* src */
	mov	18(sp),r2		/* len */
	beq	ccdone
	mov	12(sp),r4		/* ctl, 0 or 1 */
	neg	r4
	mov	r4,r3
	com	r3			/* r4: mask, r3: its complement */
	mov	r1,r5
	bis	r0,r5
	bis	r2,r5
	bit	$1,r5
	bne	ccbyte
	asr	r2
ccw:	mov	(r0)+,r5
	bic	r3,r5
	bic	r4,(r1)
	bis	r5,(r1)+
	sob	r2,ccw
ccdone:	mov	(sp)+,r5
	mov	(sp)+,r4
	mov	(sp)+,r3
	mov	(sp)+,r2
	rts	pc
ccbyte:	movb	(r0)+,r5
	bicb	r3,r5
	bicb	r4,(r1)
	bisb	r5,(r1)+
	sob	r2,ccbyte
	br	ccdone
