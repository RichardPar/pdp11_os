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
 * x == y, the squarings (a third of the work of a point operation), are done differently if the modulus is no more than 40
 * limbs: the products x[i] * x[j] of i < j once and doubled, plus the squares x[i]^2, in a 2 * len limb product kept on the
 * stack, then len rows of Montgomery reduction on that, half again as few multiplications as the two passes.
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
	.equ	L_C, 14		/* the squaring's counters */
	.equ	FRAME, 16
	.equ	BUF, 164	/* the squaring's product: 2 * 40 + 2 limbs */
	.equ	SA_D, A_D + BUF
	.equ	SA_X, A_X + BUF
	.equ	SA_M, A_M + BUF
	.equ	SA_M0I, A_M0I + BUF
	.equ	SL_N, L_N + BUF
	.equ	SL_T, L_T + BUF
	.equ	SL_F, L_F + BUF
	.equ	SL_DEND, L_DEND + BUF
	.equ	SL_AP, L_X + BUF
	.equ	SL_TP, L_XEND + BUF
	.equ	SL_AI, L_XU + BUF
	.equ	SL_C, L_C + BUF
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
	mov	A_X(sp),r0		/* x == y: a square */
	cmp	r0,A_Y(sp)
	bne	gen
	jmp	sq
gen:	mov	A_M(sp),r1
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

fin:	tst	L_T(sp)			/* d - m if T != 0 or d >= m */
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

/* the squaring, entered with the frame set up */
sq:	mov	A_M(sp),r0
	mov	(r0),r0
	add	$15,r0
	ash	$-4,r0
	cmp	r0,$40
	blos	sqok
	jmp	gen
sqok:	sub	$BUF,sp
	mov	r0,SL_N(sp)
	mov	r0,r2
	asl	r2
	add	$2,r2
	mov	sp,r4
sqz:	clr	(r4)+			/* the product, 2 * len + 2 limbs, to nothing */
	sob	r2,sqz
	mov	SL_N(sp),r0		/* the cross products x[i] * x[j], i < j, row by row */
	dec	r0
	beq	sqdbl
	mov	r0,SL_C(sp)		/* the row's length: len - 1 - i */
	mov	SA_X(sp),r0
	add	$2,r0
	mov	r0,SL_AP(sp)
	mov	sp,r0
	add	$2,r0
	mov	r0,SL_TP(sp)		/* t[2 * i + 1] */
sqrow:	mov	SL_AP(sp),r5
	mov	(r5)+,SL_AI(sp)
	mov	SL_TP(sp),r4
	mov	SL_C(sp),r2
	clr	r3
sqin:	mov	SL_AI(sp),r0
	mul	(r5)+,r0
	add	(r4),r3
	add	r3,r1
	adc	r0
	asl	r1
	rol	r0
	ror	r1
	mov	r1,(r4)+
	mov	r0,r3
	sob	r2,sqin
	mov	r3,(r4)			/* t[i + len] has had nothing yet */
	add	$2,SL_AP(sp)
	add	$4,SL_TP(sp)
	dec	SL_C(sp)
	bne	sqrow
sqdbl:	mov	sp,r4			/* twice that */
	mov	SL_N(sp),r2
	asl	r2
	clr	r3
sqd:	mov	(r4),r0
	asl	r0
	add	r3,r0
	mov	r0,r3
	asl	r3
	mov	$0,r3
	rol	r3
	bic	$32768,r0
	mov	r0,(r4)+
	sob	r2,sqd
	mov	SA_X(sp),r5		/* plus the squares x[i]^2 at 2 * i */
	add	$2,r5
	mov	sp,r4
	mov	SL_N(sp),r2
	clr	r3
sqs:	mov	(r5)+,r0
	mul	-2(r5),r0
	asl	r1
	rol	r0
	ror	r1
	add	r3,r1
	add	(r4),r1
	mov	r1,r3
	asl	r3
	mov	$0,r3
	rol	r3
	bic	$32768,r1
	mov	r1,(r4)+
	add	r3,r0
	add	(r4),r0
	mov	r0,r3
	asl	r3
	mov	$0,r3
	rol	r3
	bic	$32768,r0
	mov	r0,(r4)+
	sob	r2,sqs
	mov	sp,SL_TP(sp)		/* Montgomery reduction: len rows, t += f * m at i, f = t[i] * m0i */
	mov	SL_N(sp),SL_C(sp)
sqr:	mov	SL_TP(sp),r4
	mov	(r4),r0
	mul	SA_M0I(sp),r0
	bic	$32768,r1
	mov	r1,SL_F(sp)
	mov	SA_M(sp),r5
	add	$2,r5
	mov	SL_N(sp),r2
	clr	r3
sqm:	mov	SL_F(sp),r0
	mul	(r5)+,r0
	add	(r4),r3
	add	r3,r1
	adc	r0
	asl	r1
	rol	r0
	ror	r1
	mov	r1,(r4)+
	mov	r0,r3
	sob	r2,sqm
sqc:	add	(r4),r3			/* the carry on up the limbs above */
	mov	r3,r1
	bic	$32768,r1
	mov	r1,(r4)+
	asl	r3
	mov	$0,r3
	rol	r3
	bne	sqc
	add	$2,SL_TP(sp)
	dec	SL_C(sp)
	bne	sqr
	mov	SL_N(sp),r0		/* the upper half, t[len..2 * len], is the result and T */
	mov	r0,r2
	asl	r0
	mov	sp,r5
	add	r0,r5
	mov	SA_D(sp),r4
	mov	SA_M(sp),r1
	mov	(r1),(r4)+
sqk:	mov	(r5)+,(r4)+
	sob	r2,sqk
	mov	(r5),SL_T(sp)
	mov	r4,SL_DEND(sp)
	add	$BUF,sp
	jmp	fin
