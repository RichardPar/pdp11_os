/ The functions of pmath.c, called as 2.11BSD's libm was: the argument is on the stack, the
/ result comes back in fr0.
.globl _sqrt, _exp, _log, _sin, _cos, _atan
.globl _pxm_sqrt, _pxm_exp, _pxm_log, _pxm_sin, _pxm_cos, _pxm_atan

_sqrt:	mov	$_pxm_sqrt,r0
	br	call
_exp:	mov	$_pxm_exp,r0
	br	call
_log:	mov	$_pxm_log,r0
	br	call
_sin:	mov	$_pxm_sin,r0
	br	call
_cos:	mov	$_pxm_cos,r0
	br	call
_atan:	mov	$_pxm_atan,r0
call:
	mov	sp,r1
	add	$2,r1
	mov	r1,-(sp)
	jsr	pc,(r0)
	tst	(sp)+
	movf	2(sp),fr0
	rts	pc
