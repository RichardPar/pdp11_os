#ifndef _SETJMP_H
#define _SETJMP_H
typedef int jmp_buf[8];		/* r2-r5, sp, pc, overlay, its depth */
int setjmp(jmp_buf);
void longjmp(jmp_buf, int);
#endif
