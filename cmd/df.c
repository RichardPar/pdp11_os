/* Free space on the root and mounted disks. */
#include <libc.h>
int main(void)
{
	struct dfree d;
	char n[8];
	int i, pc;
	printf("Disk        KB     Used     Free  Full  On\n");
	for (i = 0; i < 31; i++) {	/* rp0, rl0-rl3, rk0-rk7, rp1-rp7, tu0-tu1, rp0, ra0-ra7 */
		if (getdf(i, &d) < 0)
			continue;
		pc = (int)((d.nblocks - d.nfree) * 100 / d.nblocks);
		printf("%s   %8lu %8lu %8lu  %3d%%  %s\n", i ? diskname(i - 1, n) : "rp0",
		       d.nblocks / 2, (d.nblocks - d.nfree) / 2, d.nfree / 2, pc, d.on);
	}
	return 0;
}
