/* Entry and exit of functions compiled by c1.  The first auto is at -8(r5):
 * below the three registers is a word that 2.11BSD kept for overlays. */
	.text
	.globl	csv, cret
csv:	mov	r5,r0
	mov	sp,r5
	mov	r4,-(sp)
	mov	r3,-(sp)
	mov	r2,-(sp)
	clr	-(sp)
	jsr	pc,(r0)
cret:	mov	r5,r1
	mov	-(r1),r4
	mov	-(r1),r3
	mov	-(r1),r2
	mov	r5,sp
	mov	(sp)+,r5
	rts	pc
