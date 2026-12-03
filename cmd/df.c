/* Free space on the root and mounted disks. */
#include <libc.h>
int main(void)
{
	struct dfree d;
	int i, pc;
	printf("Disk        KB     Used     Free  Full  On\n");
	for (i = 0; i < 5; i++) {
		if (getdf(i, &d) < 0)
			continue;
		pc = (int)((d.nblocks - d.nfree) * 100 / d.nblocks);
		printf("%s%d   %8lu %8lu %8lu  %3d%%  %s\n", i ? "rl" : "rp", i ? i - 1 : 0,
		       d.nblocks / 2, (d.nblocks - d.nfree) / 2, d.nfree / 2, pc, d.on);
	}
	return 0;
}
