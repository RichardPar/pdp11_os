/ The start of every compiled Pascal program (obj): a header block of 1024 bytes followed by the
/ p-code.  This is a program of its own, which runs  /bin/px obj args...  (2.11BSD's px_header.c
/ piped the p-code to px.  Here px opens the file, whose name is our argv[0].)
/ Text, then data (strings, in a split I and D program), in the first 1008 bytes.
	.globl	_start
	.text
_start:
	mov	(sp),r1			/ argc
	mov	sp,r2
	add	$2,r2			/ argv
	mov	r1,r0
	add	$2,r0
	asl	r0
	sub	r0,sp			/ a new argv: px, argv[0], argv[1] ... 0
	mov	sp,r4
	mov	r4,r3
	mov	$pxname,(r3)+
	mov	(r2)+,(r3)+
	mov	r1,r0
1:
	mov	(r2)+,(r3)+
	dec	r0
	bgt	1b
	mov	r2,-(sp)		/ the environment follows the last argument
	mov	r4,-(sp)
	mov	$pxpath,-(sp)
	mov	$49.,r0			/ execve
	jsr	pc,sys
	mov	$13.,-(sp)
	mov	$msg,-(sp)
	mov	$2,-(sp)
	mov	$4,r0			/ write
	jsr	pc,sys
	mov	$1,-(sp)
	mov	$1,r0			/ exit
	jsr	pc,sys
sys:					/ the arguments are above the return address
	trap	0
	rts	pc
	.data
	0,0
pxpath:	</bin/px\0>
pxname:	<px\0>
msg:	<px not found\n\0>
