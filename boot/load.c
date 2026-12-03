/* Second-stage loader: reads the kernel from the RP06 and checks it.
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

void halt(void) __attribute__((noreturn));
void load(void);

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

static void cmd(u16 c)
{
	RP->cs1 = c;
	while (RP->cs1 & 1)
		;
}

/* Read n blocks, all on cylinder 0, to a click address. */
static void rd(u16 blk, u16 click, u16 n)
{
	u16 try;
	for (try = 0; try < 8; try++) {
		RP->dc = 0;
		RP->da = blk / 22 << 8 | blk % 22;
		RP->wc = -(n << 8);
		RP->ba = click << 6;
		RP->bae = click >> 10;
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

void load(void)
{
	u16 n, sum, i, b, k;

	put("\r\nboot");
	RP->cs2 = 040;
	cmd(021);
	RP->of = 010000;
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
