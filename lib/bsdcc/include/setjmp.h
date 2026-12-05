typedef int jmp_buf[6];		/* r2-r5, sp, pc */
int setjmp();
void longjmp();
