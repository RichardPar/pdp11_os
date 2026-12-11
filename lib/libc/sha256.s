/* void sha256block(u32 *h, const u8 *block, const u32 *K): SHA-256's
 * compression of one 64-byte block into h.  In assembler because password
 * checking is 101 of these, six seconds from C on the slowest machines.
 * A u32 is its high word then its low word.
 *
 * ASHC $-n on a register pair leaves (pair >> n) in the odd register, so a
 * rotate of H:L is two of them, with the halves each way round; a rotate by
 * 16 or more starts with the halves exchanged.
 *
 * The state a..h is 8 longs at (r5).  Rather than move them every round r5
 * steps down one long, which renames a to b, b to c and so on. */

	.equ	W, 0		/* the message schedule: 64 longs */
	.equ	S, 256		/* the state, sliding down: 72 longs */
	.equ	T, 544		/* a temporary word */
	.equ	KP, 546		/* the next round constant */
	.equ	N, 548		/* a loop count */
	.equ	FRAME, 550
	.equ	ARGS, FRAME + 10

	/* r2:r3 ^= (hi:lo) rotated right n, 1 to 15 */
	.macro	rot	hi, lo, n
	mov	\hi, r0
	mov	\lo, r1
	ashc	$-\n, r0
	xor	r1, r3
	mov	\lo, r0
	mov	\hi, r1
	ashc	$-\n, r0
	xor	r1, r2
	.endm
	/* r2:r3 ^= (hi:lo) shifted right n */
	.macro	shr	hi, lo, n
	mov	\hi, r0
	mov	\lo, r1
	ashc	$-\n, r0
	xor	r1, r3
	clr	r0
	mov	\hi, r1
	ashc	$-\n, r0
	xor	r1, r2
	.endm
	/* r2:r3 += the long at hi, lo */
	.macro	addl	hi, lo
	add	\lo, r3
	adc	r2
	add	\hi, r2
	.endm
	/* Ch(e, f, g) = g ^ (e & (f ^ g)), one half, into r0 */
	.macro	ch	e, f, g
	mov	\f, r0
	mov	\g, r1
	xor	r1, r0
	mov	\e, r1
	com	r1
	bic	r1, r0
	mov	\g, r1
	xor	r1, r0
	.endm
	/* Maj(a, b, c) = b ^ ((a ^ b) & (b ^ c)), one half, into r0 */
	.macro	maj	a, b, c
	mov	\c, T(sp)
	mov	\b, r1
	xor	r1, T(sp)
	com	T(sp)
	mov	\a, r0
	xor	r1, r0
	bic	T(sp), r0
	xor	r1, r0
	.endm

	.text
	.globl	_sha256block
_sha256block:
	mov	r2, -(sp)
	mov	r3, -(sp)
	mov	r4, -(sp)
	mov	r5, -(sp)
	sub	$FRAME, sp
	/* the block's 16 big-endian words (it may be at an odd address) */
	mov	ARGS+2(sp), r1
	mov	sp, r4
	mov	$16, r0
1:	movb	(r1)+, 1(r4)
	movb	(r1)+, (r4)
	movb	(r1)+, 3(r4)
	movb	(r1)+, 2(r4)
	add	$4, r4
	sob	r0, 1b
	/* w[i] = s0(w[i-15]) + s1(w[i-2]) + w[i-16] + w[i-7] */
	mov	$48, N(sp)
2:	clr	r2
	clr	r3
	rot	-60(r4), -58(r4), 7
	rot	-58(r4), -60(r4), 2		/* 18 */
	shr	-60(r4), -58(r4), 3
	mov	r2, (r4)
	mov	r3, 2(r4)
	clr	r2
	clr	r3
	rot	-6(r4), -8(r4), 1		/* 17 */
	rot	-6(r4), -8(r4), 3		/* 19 */
	shr	-8(r4), -6(r4), 10
	addl	(r4), 2(r4)
	addl	-64(r4), -62(r4)
	addl	-28(r4), -26(r4)
	mov	r2, (r4)+
	mov	r3, (r4)+
	dec	N(sp)
	beq	3f
	jmp	2b
3:	/* a..h = h[0..7] */
	mov	ARGS(sp), r1
	mov	sp, r5
	add	$S+256, r5
	mov	r5, r4
	mov	$16, r0
4:	mov	(r1)+, (r4)+
	sob	r0, 4b
	mov	sp, r4
	mov	ARGS+4(sp), KP(sp)
	mov	$64, N(sp)
5:	/* t1 = h + S1(e) + Ch(e,f,g) + K + w */
	clr	r2
	clr	r3
	rot	16(r5), 18(r5), 6
	rot	16(r5), 18(r5), 11
	rot	18(r5), 16(r5), 9		/* 25 */
	addl	28(r5), 30(r5)
	ch	18(r5), 22(r5), 26(r5)
	add	r0, r3
	adc	r2
	ch	16(r5), 20(r5), 24(r5)
	add	r0, r2
	mov	KP(sp), r0
	addl	(r0), 2(r0)
	add	$4, KP(sp)
	addl	(r4), 2(r4)
	add	$4, r4
	/* e = d + t1; the new a starts as t1 */
	add	r3, 14(r5)
	adc	12(r5)
	add	r2, 12(r5)
	mov	r2, -4(r5)
	mov	r3, -2(r5)
	/* a = t1 + S0(a) + Maj(a,b,c) */
	clr	r2
	clr	r3
	rot	(r5), 2(r5), 2
	rot	(r5), 2(r5), 13
	rot	2(r5), (r5), 6			/* 22 */
	maj	2(r5), 6(r5), 10(r5)
	add	r0, r3
	adc	r2
	maj	(r5), 4(r5), 8(r5)
	add	r0, r2
	add	r3, -2(r5)
	adc	-4(r5)
	add	r2, -4(r5)
	sub	$4, r5
	dec	N(sp)
	beq	6f
	jmp	5b
6:	/* h[0..7] += a..h */
	mov	ARGS(sp), r1
	mov	$8, r0
7:	add	2(r5), 2(r1)
	adc	(r1)
	add	(r5), (r1)
	add	$4, r5
	add	$4, r1
	sob	r0, 7b
	add	$FRAME, sp
	mov	(sp)+, r5
	mov	(sp)+, r4
	mov	(sp)+, r3
	mov	(sp)+, r2
	rts	pc
