/* Second-stage loader: reads the kernel from the boot disk and checks it.
 * Block 15 is the header, the kernel follows.  Addresses are in clicks. */
typedef unsigned short u16;

struct rp { u16 cs1, wc, ba, da, cs2, ds, er1, as, la, db, mr, dt, sn, of, dc, cc,
	er2, er3, ec1, ec2, bae, cs3; };
#define RP ((volatile struct rp *)0176700)
#define TPS (*(volatile u16 *)0177564)
#define TPB (*(volatile u16 *)0177566)
#define KISA5 (*(volatile u16 *)0172352)
#define WINDOW ((volatile u16 *)0120000)

#define HDR 15
#define MAXBLK 240
#define SCRATCH 06200		/* just above the loader */
#define MAGIC 0x4b31
#define RA0 23			/* disk device of MSCP unit 0: RA0 in kernel.h */

void halt(void) __attribute__((noreturn));
void load(u16 dev);

static void put(const char *s)
{
	for (; *s; s++) {
		while (!(TPS & 0200))
			;
		TPB = *s;
	}
	while (!(TPS & 0200))
		;
}

static void die(const char *s)
{
	put(s);
	put("\r\n");
	halt();
}

struct rl { u16 cs, ba, da, mp; };
#define RL ((volatile struct rl *)0174400)
static u16 unit;		/* RL drive, in bits 8-9 */

/* 0 if it worked */
static u16 rlcmd(u16 c)
{
	RL->cs = unit | c;
	while (!(RL->cs & 0200))
		;
	return RL->cs & 0100000;
}

/* Read n blocks within one track.  trk = cylinder * 2 + head. */
static void rlrd(u16 trk, u16 sec, u16 click, u16 n)
{
	u16 try, cyl, want = trk >> 1;
	for (try = 0; try < 8; try++) {
		if (!rlcmd(010)) {		/* where are the heads? */
			cyl = RL->mp >> 7;
			RL->da = (want > cyl ? want - cyl : cyl - want) << 7 |
				 (trk & 1) << 4 | (want > cyl ? 5 : 1);
			if (!rlcmd(06)) {	/* seek */
				RL->ba = click << 6;
				RL->da = trk << 6 | sec;
				RL->mp = -(n << 8);
				if (!rlcmd((click >> 10 & 3) << 4 | 014))
					return;
			}
		}
		RL->da = 013;			/* clear errors */
		rlcmd(04);
	}
	die("boot: disk error");
}

static void rdrl(u16 blk, u16 click, u16 n)
{
	u16 trk = 0, k;
	while (blk >= 20) {
		blk -= 20;
		trk++;
	}
	while (n) {
		k = 20 - blk < n ? 20 - blk : n;
		rlrd(trk++, blk << 1, click, k);
		click += k << 3;
		n -= k;
		blk = 0;
	}
}

/* An MSCP disk (UDA50 and the like) at 0172150, one block-sized ring each way,
 * as the boot block sets it up.  The controller's area is here in the loader,
 * which is mapped at 192 KB: the address it sees is 0600000 + the offset into
 * the page.  The Unibus map is off. */
struct ra { u16 ip, sa; };
#define RA ((volatile struct ra *)0172150)
static volatile u16 ra[4 + 4 + 32 + 32];	/* flags, ring descriptors, response packet, command packet */
static u16 raunit;

static u16 rastep(u16 bit, u16 v)
{
	while (!(RA->sa & bit))
		if (RA->sa & 0100000)
			die("boot: controller error");
	RA->sa = v;
	return 0;
}

/* One command, polled.  The packets start 16 and 80 bytes into the area. */
static void racmd(u16 op, u16 len, u16 bc, u16 lo, u16 hi, u16 lbn)
{
	u16 i, base = (u16)ra - 0140000, try;
	volatile u16 *c = &ra[40];
	for (try = 0; try < 8; try++) {
		for (i = 8; i < 72; i++)
			ra[i] = 0;
		c[0] = len;
		c[4] = raunit;
		c[6] = op;
		c[8] = bc;
		c[10] = lo;
		c[11] = hi;
		c[16] = lbn;
		ra[4] = base + 20;
		ra[5] = 3 | 0100000;
		ra[6] = base + 84;
		ra[7] = 3 | 0100000;
		(void)RA->ip;
		while (ra[5] & 0100000)
			;
		if (!(ra[15] & 31))
			return;
	}
	die("boot: disk error");
}

static void rainit(void)
{
	u16 i, base = (u16)ra - 0140000 + 8;
	RA->ip = 0;
	rastep(04000, 0100000);			/* one entry each way, no interrupts */
	rastep(010000, base);
	rastep(020000, 3);
	rastep(040000, 1);
	for (i = 0; i < 60000u && RA->sa; i++)
		;
	racmd(011, 16, 0, 0, 0, 0);		/* online */
}

/* Read n blocks, to a click address below 256 KB. */
static void rdra(u16 blk, u16 click, u16 n)
{
	racmd(041, 32, n << 9, click << 6, click >> 10, blk);
}

static void cmd(u16 c)
{
	RP->cs1 = c;
	while (RP->cs1 & 1)
		;
}

/* Read n blocks, all on cylinder 0, to a click address below 256 KB: cs1 holds
 * the top two bits, and an RH11 has no bae to write. */
static void rdrp(u16 blk, u16 click, u16 n)
{
	u16 try;
	for (try = 0; try < 8; try++) {
		RP->dc = 0;
		RP->da = blk / 22 << 8 | blk % 22;
		RP->wc = -(n << 8);
		RP->ba = click << 6;
		RP->cs1 = (click >> 10 & 3) << 8 | 071;
		while (!(RP->cs1 & 0200))
			;
		if (!(RP->cs1 & 040000))
			return;
		RP->cs2 = 040;
		cmd(011);
		cmd(021);
		RP->of = 010000;
	}
	die("boot: disk error");
}

void load(u16 dev)
{
	void (*rd)(u16, u16, u16) = dev >= RA0 ? rdra : dev ? rdrl : rdrp;
	u16 n, sum, i, b, k;

	put("\r\nboot");
	if (dev >= RA0) {
		raunit = dev - RA0;
		rainit();
	} else if (dev)
		unit = (dev - 1) << 8;
	else {
		RP->cs2 = 040;
		cmd(021);
		RP->of = 010000;
	}
	rd(HDR, SCRATCH, 1);
	KISA5 = SCRATCH;
	n = WINDOW[1];
	sum = WINDOW[2];
	if (WINDOW[0] != MAGIC || n == 0 || n > MAXBLK)
		die(": no kernel");
	for (b = 0; b < n; b += k) {
		k = n - b < 32 ? n - b : 32;
		rd(HDR + 1 + b, b << 3, k);
		put(".");
	}
	for (b = 0; b < n; b++) {
		KISA5 = b << 3;
		for (i = 0; i < 256; i++)
			sum -= WINDOW[i];
	}
	if (sum)
		die(": bad kernel checksum");
	put("\r\n");
}
