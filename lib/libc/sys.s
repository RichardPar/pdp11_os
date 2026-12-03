/* Error return and signal trampoline. */
	.text
	.globl	cerror, _errno, _sigtramp, _sighand
cerror:
	mov	r0, _errno
	mov	$-1, r0
	mov	$-1, r1
	rts	pc
/* Kernel pushed: signo, pc, ps. */
_sigtramp:
	mov	r0, -(sp)
	mov	r1, -(sp)
	mov	_errno, -(sp)
	mov	6(sp), r0
	mov	r0, -(sp)
	asl	r0
	jsr	pc, *_sighand(r0)
	tst	(sp)+
	mov	(sp)+, _errno
	mov	(sp)+, r1
	mov	(sp)+, r0
	tst	(sp)+
	rtt
