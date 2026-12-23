/* ovtest: the base.  Calls into the overlays and between them, through
 * pointers, with setjmp and longjmp, signals, and a fork; prints what each
 * gave, which the host's build of the same code must give too. */
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#ifdef HOST
#include <unistd.h>
#include <sys/wait.h>
#else
#include <libc.h>
#endif
#include "ov.h"

jmp_buf jb;
volatile int sigs;
u32 (*const mix[4])(u32, int) = { 0, ov1_mix, ov2_mix, ov3_mix };

int main(void)
{
	int i, st, wrong = 0;
	u32 a, b;
	pid_t pid;

	printf("mix %lu %lu %lu\n", (unsigned long)ov1_mix(1, 7), (unsigned long)mix[2](2, 4),
	       (unsigned long)mix[3](3, 0));
	printf("grind %u %u %u\n", ov1_grind(1), ov2_grind(2), ov3_grind(3));
	printf("viaptr %lu %lu %lu\n", (unsigned long)ov1_viaptr(5), (unsigned long)ov2_viaptr(6),
	       (unsigned long)ov3_viaptr(7));
	printf("try %lu %lu\n", (unsigned long)ov1_try(4), (unsigned long)ov2_try(9));

	/* signals, from another process, while calls go between overlays */
	signal(SIGALRM, ov3_sig);
	a = ov2_mix(11, 5);
	if ((pid = fork()) == 0) {
		for (i = 0; i < 300; i++)
			kill(getppid(), SIGALRM);
		_exit((int)(ov1_mix(11, 5) & 0177));
	}
	for (i = 0; i < 40; i++)
		if ((b = ov2_mix(11, 5)) != a)
			wrong++;
	waitpid(pid, &st, 0);
	if (WEXITSTATUS(st) != (int)(ov1_mix(11, 5) & 0177))
		wrong++;
	printf("signals %s, fork %s\n", sigs > 0 ? "taken" : "none", wrong ? "WRONG" : "right");
	return wrong != 0;
}
