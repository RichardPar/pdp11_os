/* The same operations on an FP11.  Call these only on a machine with one.
 * int f11_add(num *r, const num *a, const num *b): 1 on overflow (FV).
 * setf and setl are given each time: nothing else here uses the FP11. */
	.text
	.globl	_f11_add, _f11_sub, _f11_mul, _f11_div, _f11_flt, _f11_fix

	.macro	op3 name, insn
\name:	setf
	mov	4(sp), r0
	ldf	(r0), ac0
	mov	6(sp), r0
	\insn	(r0), ac0
	br	store
	.endm

	op3	_f11_add, addf
	op3	_f11_sub, subf
	op3	_f11_mul, mulf
	op3	_f11_div, divf

store:	stfps	r1
	mov	2(sp), r0
	stf	ac0, (r0)
	clr	r0
	bit	$2, r1
	beq	1f
	inc	r0
1:	rts	pc

_f11_flt:
	setf
	setl
	mov	4(sp), r0
	ldcif	(r0), ac0
	seti
	mov	2(sp), r0
	stf	ac0, (r0)
	rts	pc

_f11_fix:
	setf
	setl
	mov	4(sp), r0
	ldf	(r0), ac0
	mov	2(sp), r0
	stcfi	ac0, (r0)
	seti
	rts	pc
