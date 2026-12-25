/* void br_i15_montymul(u16 *d, const u16 *x, const u16 *y, const u16 *m, u16 m0i): BearSSL's Montgomery multiplication on
 * 15-bit limbs (src/int/i15_montmul.c), the inner loop of every RSA and elliptic curve operation.  In assembler because
 * gcc turns each 16x16 -> 32 product (a MUL, which is signed) into a sequence of corrections, and there are two to the
 * limb.  Limbs are 15 bits in 16-bit words, so every product is below 2^30 and the signed MUL is right.
 *
 * d, x, y, m are arrays of len = (m[0] + 15) >> 4 limbs after a header word m[0], the bit length.  For each limb xu of x
 *	d += xu * y		(pass 1: carries, the top of it into T)
 *	f = (d[1] * m0i) & 0x7FFF
 *	d = (d + f * m) >> 15	(pass 2: the bottom limb is zero and goes, the rest move down one place)
 * and then d - m if d >= m or T != 0.  Two passes rather than one because with three arrays and the 32-bit pairs MUL
 * wants there are not enough registers for one.
 *
 * A limb pair is r0:r1 (high, low).  z < 2^31, so z >> 15 and z & 0x7FFF come from ASL r1, ROL r0 (r0 = z >> 15) and
 * ROR r1 (r1 = z & 0x7FFF, the carry being clear). */

	.equ	L_DEND, 0	/* d + 2 + 2 * len: the end of d's limbs */
	.equ	L_X, 2		/* the next limb of x */
	.equ	L_XEND, 4
	.equ	L_T, 6		/* the limb above the top of d */
	.equ	L_F, 8
	.equ	L_N, 10		/* len */
	.equ	L_XU, 12	/* the limb of x in hand */
	.equ	FRAME, 14
	.equ	A_D, FRAME + 10	/* the arguments, over the frame, four saved registers and the return address */
	.equ	A_X, A_D + 2
	.equ	A_Y, A_D + 4
	.equ	A_M, A_D + 6
	.equ	A_M0I, A_D + 8

	.text
	.even
	.globl	_br_i15_montymul
_br_i15_montymul:
	mov	r2,-(sp)
	mov	r3,-(sp)
	mov	r4,-(sp)
	mov	r5,-(sp)
	sub	$FRAME,sp
	mov	A_M(sp),r1
	mov	(r1),r0			/* len = (m[0] + 15) >> 4 */
	add	$15,r0
	ash	$-4,r0
	mov	A_D(sp),r4
	mov	(r1),(r4)+		/* d[0] = m[0], d[1..len] = 0 */
	mov	r0,L_N(sp)
	mov	r0,r2
	mov	r0,r3
zero:	clr	(r4)+
	sob	r2,zero
	mov	r4,L_DEND(sp)
	asl	r3
	mov	A_X(sp),r0
	add	$2,r0
	mov	r0,L_X(sp)
	add	r3,r0
	mov	r0,L_XEND(sp)
	clr	L_T(sp)

uloop:	mov	L_X(sp),r0
	mov	(r0)+,L_XU(sp)		/* xu */
	mov	r0,L_X(sp)

	mov	A_D(sp),r4		/* pass 1: d += xu * y; two limbs to the turn, entered at the second if len is odd */
	add	$2,r4
	mov	A_Y(sp),r5
	add	$2,r5
	clr	r3
	mov	L_N(sp),r2
	asr	r2
	bcc	p1a
	inc	r2
	br	p1b
p1a:	mov	L_XU(sp),r0
	mul	(r5)+,r0		/* r0:r1 = xu * y[v] */
	add	(r4),r3			/* carry + d[v]: below 2^16 */
	add	r3,r1
	adc	r0
	asl	r1
	rol	r0
	ror	r1
	mov	r1,(r4)+
	mov	r0,r3			/* the carry */
p1b:	mov	L_XU(sp),r0
	mul	(r5)+,r0
	add	(r4),r3
	add	r3,r1
	adc	r0
	asl	r1
	rol	r0
	ror	r1
	mov	r1,(r4)+
	mov	r0,r3
	sob	r2,p1a
	add	r3,L_T(sp)

	mov	A_D(sp),r1		/* f = (d[1] * m0i) & 0x7FFF */
	mov	2(r1),r0
	mul	A_M0I(sp),r0
	bic	$32768,r1
	mov	r1,L_F(sp)

	mov	A_D(sp),r4		/* pass 2: d = (d + f * m) >> 15 */
	add	$2,r4
	mov	A_M(sp),r5
	add	$2,r5
	mov	L_F(sp),r0
	mul	(r5)+,r0
	add	(r4)+,r1		/* limb 1: its low 15 bits are zero and are dropped */
	adc	r0
	asl	r1
	rol	r0
	mov	r0,r3
	mov	L_N(sp),r2		/* the other len - 1 limbs, two to the turn, entered at the second if that is odd */
	asr	r2
	bcc	p2b
	tst	r2
	beq	p2end
p2a:	mov	L_F(sp),r0
	mul	(r5)+,r0
	add	(r4)+,r3
	add	r3,r1
	adc	r0
	asl	r1
	rol	r0
	ror	r1
	mov	r1,-4(r4)		/* one place down */
	mov	r0,r3
p2b:	mov	L_F(sp),r0
	mul	(r5)+,r0
	add	(r4)+,r3
	add	r3,r1
	adc	r0
	asl	r1
	rol	r0
	ror	r1
	mov	r1,-4(r4)
	mov	r0,r3
	sob	r2,p2a
p2end:	add	L_T(sp),r3		/* the top: T + the carry */
	mov	r3,r0
	bic	$32768,r0
	mov	r0,-2(r4)
	asl	r3
	mov	$0,r3
	rol	r3
	mov	r3,L_T(sp)

	cmp	L_X(sp),L_XEND(sp)
	bne	uloop

	tst	L_T(sp)			/* d - m if T != 0 or d >= m */
	bne	dosub
	mov	L_DEND(sp),r4
	mov	r4,r5
	sub	A_D(sp),r5
	add	A_M(sp),r5
	mov	A_D(sp),r3
	add	$2,r3
cmpl:	cmp	-(r4),-(r5)
	bhi	dosub
	blo	done
	cmp	r4,r3
	bne	cmpl
dosub:	mov	A_D(sp),r4
	add	$2,r4
	mov	A_M(sp),r5
	add	$2,r5
	clr	r3
sl:	mov	(r4),r0
	sub	(r5)+,r0
	sub	r3,r0
	mov	r0,r3
	asl	r3
	mov	$0,r3
	rol	r3			/* the borrow */
	bic	$32768,r0
	mov	r0,(r4)+
	cmp	r4,L_DEND(sp)
	bne	sl
done:	add	$FRAME,sp
	mov	(sp)+,r5
	mov	(sp)+,r4
	mov	(sp)+,r3
	mov	(sp)+,r2
	rts	pc
