/* First in every link: text 0 is the entry point, data 0 is reserved so
 * that no object has a null address. */
	.data
	.word	0, 0
	.text
	.globl	_start, _main, _exit, ___main
_start:
	mov	(sp), r0
	mov	sp, r1
	tst	(r1)+
	mov	r1, -(sp)
	mov	r0, -(sp)
	jsr	pc, _main
	mov	r0, -(sp)
	jsr	pc, _exit
___main:
	rts	pc
