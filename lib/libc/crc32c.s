/* u32 crc32c(u32 c, const u8 *p, u16 n): the CRC-32C (Castagnoli,
 * reflected) of n bytes at p, from c, not inverted at the end: as ext4's
 * metadata_csum and jbd2 use it.  In assembler because ext4 checksums a
 * bitmap and a superblock with it at every block written: from C it was 22
 * instructions a byte, nearly half of extmount's time.  12 here.
 *
 * c is in r4:r5, high word in r4.  A byte: index = (c ^ *p) & 255, then
 * c = c >> 8 ^ tab[index]; ASHC $-8 shifts the pair, and its sign bits are
 * cleared from the high byte.  The table, 256 longs high word first, is made
 * at the first call. */

	.lcomm	tab, 1024

	.text
	.globl	_crc32c
_crc32c:
	mov	r2, -(sp)
	mov	r3, -(sp)
	mov	r4, -(sp)
	mov	r5, -(sp)
	tst	tab+6			/* tab[1], never 0 once made */
	bne	3f
	clr	r3			/* i */
	mov	$tab, r2
4:	clr	r4
	mov	r3, r5
	mov	$8, r1
5:	clc
	ror	r4
	ror	r5
	bcc	6f
	mov	$-32010, r0		/* 0x82f6 */
	xor	r0, r4
	mov	$15224, r0		/* 0x3b78 */
	xor	r0, r5
6:	sob	r1, 5b
	mov	r4, (r2)+
	mov	r5, (r2)+
	inc	r3
	cmp	r3, $256
	blo	4b
3:	mov	10(sp), r4		/* c */
	mov	12(sp), r5
	mov	14(sp), r2		/* p */
	mov	16(sp), r3		/* n */
	beq	2f
1:	movb	(r2)+, r0
	xor	r5, r0
	bic	$-256, r0
	asl	r0
	asl	r0
	ashc	$-8, r4
	bic	$-256, r4
	mov	tab(r0), r1
	xor	r1, r4
	mov	tab+2(r0), r1
	xor	r1, r5
	sob	r3, 1b
2:	mov	r4, r0
	mov	r5, r1
	mov	(sp)+, r5
	mov	(sp)+, r4
	mov	(sp)+, r3
	mov	(sp)+, r2
	rts	pc
