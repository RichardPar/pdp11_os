/* lwip_pdp11_chksum(const void *p, int len): lwIP's LWIP_CHKSUM, the
 * Internet sum of len bytes at p, not inverted, in host order -- what
 * lwip_standard_chksum returns, but summed in 16 bits: adc folds each carry
 * back in as it happens, where the C keeps a long and folds at the end.
 * The bulk is eight words to a pass, as in memcpy.
 *
 * An odd p: the first byte is summed as the high half of a word, so the rest
 * fall on word boundaries, and the sum is swapped at the end -- the Internet
 * sum is the same either way round but for the order of its bytes.
 * A last odd byte is the low half of a word. */
	.text
	.globl	_lwip_pdp11_chksum
_lwip_pdp11_chksum:
	mov	r2, -(sp)
	mov	r3, -(sp)
	mov	r4, -(sp)
	mov	010(sp), r1		/* p */
	mov	012(sp), r2		/* len */
	clr	r0
	clr	-(sp)			/* nonzero: p was odd */
	tst	r2
	ble	9f
	bit	$1, r1
	beq	1f
	bisb	(r1)+, r0		/* first byte, as a high half */
	swab	r0
	inc	(sp)
	dec	r2
1:	mov	r2, r4			/* its low bit: a byte left at the end */
	asr	r2			/* words */
	beq	6f
	mov	r2, r3
	bic	$0177770, r3		/* the odd words first */
	beq	2f
3:	add	(r1)+, r0
	adc	r0
	sob	r3, 3b
2:	ash	$-3, r2			/* then eights */
	beq	6f
5:	add	(r1)+, r0
	adc	r0
	add	(r1)+, r0
	adc	r0
	add	(r1)+, r0
	adc	r0
	add	(r1)+, r0
	adc	r0
	add	(r1)+, r0
	adc	r0
	add	(r1)+, r0
	adc	r0
	add	(r1)+, r0
	adc	r0
	add	(r1)+, r0
	adc	r0
	sob	r2, 5b
6:	bit	$1, r4
	beq	7f
	clr	r3
	bisb	(r1), r3		/* last byte, as a low half */
	add	r3, r0
	adc	r0
7:	tst	(sp)
	beq	9f
	swab	r0
9:	tst	(sp)+
	mov	(sp)+, r4
	mov	(sp)+, r3
	mov	(sp)+, r2
	rts	pc
