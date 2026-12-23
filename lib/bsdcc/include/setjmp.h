typedef int jmp_buf[8];		/* r2-r5, sp, pc, overlay, its depth */
int setjmp();
void longjmp();
