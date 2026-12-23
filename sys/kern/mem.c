/**
 * @file mem.c
 * @brief Physical memory: allocator, copy windows, user address translation.
 *
 * The kernel only sees 32K of data space, so anything outside it (user
 * memory, buffer cache, pipes) is reached by pointing a kernel D page at it
 * for the length of a copy.  Pages 4 and 5 are the windows, see pcopy().
 */
#include "kernel.h"

#define KDSA ((volatile u16 *)0172360)
#define UISD ((volatile u16 *)0177600)
#define UDSD ((volatile u16 *)0177620)
#define UISA ((volatile u16 *)0177640)
#define UDSA ((volatile u16 *)0177660)
#define WDST 0100000u	/* kernel D page 4 */
#define WSRC 0120000u	/* kernel D page 5 */

#define UBMAP ((volatile u16 *)0170200)
#define SIZEREG ((volatile u16 *)0177760)	/* 11/70: last click */
#define IOCLICK 0177600u			/* the I/O page, at the top */

/**
 * @brief How much memory is fitted, in clicks.
 *
 * Machines without the size register are asked 8 KB at a time, through the
 * window, until nothing answers.
 */
u16 memsize(void)
{
	u16 c;
	if (probe(SIZEREG))
		return *SIZEREG + 1;
	for (c = 01000; c < IOCLICK; c += 0200) {
		KDSA[4] = c;
		if (!probe((u16 *)WDST))
			break;
	}
	return c;
}

/**
 * @brief The bus address of an 8 KB or shorter buffer, for a DMA device.
 * @param reg  the Unibus map register the device owns: 0 RL11, 1 RK11,
 *             2 RH11, 3 and 4 Ethernet, 5-13 UDA50, 14 Ethernet transmit
 * @param pa   physical address of the buffer
 *
 * With no Unibus map (a Q-bus machine) that is the physical address itself.
 */
u32 dmamap(int reg, u32 pa)
{
	if (QBUS)
		return pa;
	UBMAP[2 * reg] = (u16)pa;
	UBMAP[2 * reg + 1] = (u16)(pa >> 16);
	return (u32)reg << 13;
}

/* Free list of click ranges (64 bytes each), sorted by address. */
#define NMAP 128
static struct { u16 addr, size; } map[NMAP];
static int nmap;

/**
 * @brief First-fit allocate n clicks of physical memory.
 * @return the first click, or 0 if there is no run that long.  Click 0 is
 *         the vector page so it is never a valid answer.
 */
u16 memalloc(u16 n)
{
	int i;
	for (i = 0; i < nmap; i++)
		if (map[i].size >= n) {
			u16 a = map[i].addr;
			map[i].addr += n;
			map[i].size -= n;
			if (!map[i].size)
				for (nmap--; i < nmap; i++)
					map[i] = map[i + 1];
			return a;
		}
	return 0;
}

/**
 * @brief Give clicks back, merging with a free neighbour on either side.
 * @note  Panics if the map is full; 128 fragments means something leaks.
 */
void memfree(u16 a, u16 n)
{
	int i, j;
	if (!n)
		return;
	for (i = 0; i < nmap && map[i].addr < a; i++)
		;
	if (i > 0 && map[i - 1].addr + map[i - 1].size == a) {
		map[i - 1].size += n;
		if (i < nmap && a + n == map[i].addr) {
			map[i - 1].size += map[i].size;
			for (nmap--; i < nmap; i++)
				map[i] = map[i + 1];
		}
		return;
	}
	if (i < nmap && a + n == map[i].addr) {
		map[i].addr = a;
		map[i].size += n;
		return;
	}
	if (nmap == NMAP)
		panic("memory map full");
	for (j = nmap++; j > i; j--)
		map[j] = map[j - 1];
	map[i].addr = a;
	map[i].size = n;
}

u16 memavail(void)
{
	u16 t = 0;
	int i;
	for (i = 0; i < nmap; i++)
		t += map[i].size;
	return t;
}

/* Physical address of a kernel D-space object. */
u32 kpa(const void *p)
{
	u16 va = (u16)p;
	return CPA(KDSA[va >> 13]) + (va & 017777);
}

/**
 * @brief Copy between two physical addresses.
 *
 * Maps dst and src through kernel D pages 4 and 5 and copies at most 8128
 * bytes at a time, so a page offset never carries the copy over the end.
 * The windows are never used by interrupt handlers nor held across a sleep,
 * so no locking is needed.
 */
void pcopy(u32 dst, u32 src, u16 n)
{
	while (n) {
		u16 k = n > 8128 ? 8128 : n;
		KDSA[4] = (u16)(dst >> 6);
		KDSA[5] = (u16)(src >> 6);
		memcpy((void *)(WDST + ((u16)dst & 077)),
		       (void *)(WSRC + ((u16)src & 077)), k);
		dst += k;
		src += k;
		n -= k;
	}
}

void pzero(u32 dst, u16 n)
{
	while (n) {
		u16 k = n > 8128 ? 8128 : n;
		KDSA[4] = (u16)(dst >> 6);
		memset((void *)(WDST + ((u16)dst & 077)), 0, k);
		dst += k;
		n -= k;
	}
}

/**
 * @brief Translate [va, va+n) in the current user D space.
 * @return physical address, or 0 if the range is not mapped.
 *
 * Only two ranges exist: data from 0 up to the break, and the stack page.
 * Each is physically contiguous, so a single translation covers the lot.
 */
u32 upa(u16 va, u16 n)
{
	if (va >= USTACK) {
		u16 o = va - USTACK;
		if (n > USTKSZ - o)
			return 0;
		return CPA(cur->sclick) + o;
	}
	if ((u32)va + n > CPA(cur->dsize))
		return 0;
	return CPA(cur->dclick) + va;
}

/** @brief Copy n bytes from user va into kernel memory k.  -EFAULT if bad. */
int copyin(void *k, u16 va, u16 n)
{
	u32 pa = upa(va, n);
	if (!pa)
		return -EFAULT;
	pcopy(kpa(k), pa, n);
	return 0;
}

/** @brief Copy n bytes from kernel memory k out to user va.  -EFAULT if bad. */
int copyout(u16 va, const void *k, u16 n)
{
	u32 pa = upa(va, n);
	if (!pa)
		return -EFAULT;
	pcopy(pa, kpa(k), n);
	return 0;
}

/**
 * @brief strlen() on a user string.
 * @param max  the string must be shorter than this
 * @return the length, or -1 if it faults or runs out of room.
 *
 * Each run of physically contiguous bytes is mapped once and scanned,
 * rather than going through upa() a byte at a time.
 */
int ustrlen(u16 va, u16 max)
{
	u16 n = 0, a, run, i;
	u32 pa, lim;
	volatile char *p;
	while (n < max) {
		a = va + n;
		if (!(pa = upa(a, 1)))
			return -1;
		lim = a >= USTACK ? (u32)USTKSZ - (u16)(a - USTACK) : CPA(cur->dsize) - a;
		run = max - n;
		if (run > lim)
			run = (u16)lim;
		if (run > 8128)
			run = 8128;
		KDSA[5] = (u16)(pa >> 6);
		p = (volatile char *)(WSRC + ((u16)pa & 077));
		for (i = 0; i < run; i++)
			if (!p[i])
				return n + i;
		n += run;
	}
	return -1;
}

/** @brief Copy a user string, with its NUL, into k.  See ustrlen(). */
int ustr(char *k, u16 va, u16 max)
{
	int n = ustrlen(va, max);
	if (n < 0)
		return -EFAULT;
	return copyin(k, va, n + 1);
}

static __attribute__((noinline)) void seg(volatile u16 *sa, volatile u16 *sd, u16 click, u16 size, u16 acc, int np)
{
	while (np--) {
		u16 n = size > 128 ? 128 : size;
		*sa++ = click;
		*sd++ = n ? (n - 1) << 8 | acc : 0;
		click += 128;
		size -= n;
	}
}

/**
 * @brief Load the user segmentation registers for p.
 *
 * I space gets the (shared, read-only) text, D space the data followed by
 * the stack page in the last segment.  segown remembers whose map is in the
 * hardware so a context switch to the same process can skip this.
 */
struct proc *segown;
void usegs(struct proc *p)
{
	struct text *t = p->text;
	u16 k = t->nov ? t->ovpage : 8;	/* the base below page k, an overlay above */

	segown = p;
	seg(UISA, UISD, t->click, t->nov ? t->base : t->size, 02, k);
	seg(UISA + k, UISD + k, p->ovclick, p->ovsize, 02, 8 - k);
	seg(UDSA, UDSD, p->dclick, p->dsize, 06, 7);
	seg(UDSA + 7, UDSD + 7, p->sclick, 128, 06, 1);
}

void meminfo(struct minfo *m)
{
	u16 big = 0;
	int i;
	for (i = 0; i < nmap; i++)
		if (map[i].size > big)
			big = map[i].size;
	m->total = topclick >> 4;
	m->kernel = kclicks >> 4;
	m->free = memavail() >> 4;
	m->largest = big >> 4;
}

/**
 * @brief Read /dev/zero (minor 1) and /dev/urandom (minor 2); minor 0, /dev/null, is empty.
 *
 * urandom is a xorshift generator stirred with the clock on every read: it is
 * not secure, only unpredictable enough for test data and nonces.
 */
int devmem(u16 minor, u32 pa, u16 n)
{
	static u32 rnd = 2463534242UL;
	u8 buf[32];
	u16 i, c, done = 0;
	if (minor == 1) {
		pzero(pa, n);
		return n;
	}
	if (minor != 2)
		return 0;
	rnd ^= (u32)tickhi << 16 | ticks;
	if (!rnd)
		rnd = 2463534242UL;
	while (done < n) {
		c = n - done > sizeof buf ? sizeof buf : n - done;
		for (i = 0; i < c; i++) {
			rnd ^= rnd << 13;
			rnd ^= rnd >> 17;
			rnd ^= rnd << 5;
			buf[i] = (u8)(rnd >> 8);
		}
		pcopy(pa + done, kpa(buf), c);
		done += c;
	}
	return n;
}
