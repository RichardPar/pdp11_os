/**
 * @file cry.c
 * @brief The register window of the crypto accelerator of kek (the PDP-11 emulator on the Luckfox):
 *        /dev/crypto, character device 2,4, root only.
 *
 * The device is a memory-mapped Unibus peripheral at 0163000 that hashes and encrypts buffers in
 * physical memory by DMA.  Nothing else has it: on simh and on real hardware every access gives
 * -ENODEV.  The driver is in user space (lib/libc/cry.c); the kernel only reaches the registers and
 * turns an address into a physical one, which user space cannot do.  The kernel text is nearly full.
 *
 * write(2): a list of 4-byte entries, {offset, value}, done in order.  The value goes in the register
 * at that byte offset in the block.  With 0100000 set in the offset, the value is an address in the
 * writer's data space instead, and its physical address (low word, then high) goes in the register at
 * the offset and the one after it: for the source and destination of a DMA.
 * With 040000 set the register is read instead, into the value: the entries are written back.
 */
#include "../kern/kernel.h"

#define CRY ((volatile u16 *)0163000)

/** @brief write(2) on /dev/crypto.  Returns the bytes done (at most 128), or -errno. */
int crywrite(u32 pa, u16 n)
{
	u16 e[64], i, *r;
	u32 p;

	if (!probe(CRY))
		return -ENODEV;
	if (n > sizeof e)
		n = sizeof e;
	pcopy(kpa(e), pa, n);
	for (i = 0; i < n >> 1; i += 2) {
		r = (u16 *)&CRY[(e[i] & 0176) >> 1];
		if (e[i] & 0100000) {
			if (!(p = upa(e[i + 1], 1)))
				return -EFAULT;
			*r++ = (u16)p;
			*r = (u16)(p >> 16);
		} else if (e[i] & 040000)
			e[i + 1] = *r;
		else
			*r = e[i + 1];
	}
	pcopy(pa, kpa(e), n);
	return n;
}
