#ifndef _SETJMP_H
#define _SETJMP_H
typedef int jmp_buf[6];		/* r2-r5, sp, pc */
int setjmp(jmp_buf);
void longjmp(jmp_buf, int);
#endif
