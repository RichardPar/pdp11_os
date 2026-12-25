/* DEQNA/DELQA Ethernet (Q-bus), as a loadable module.  17774440, vector 120.
 * Written to the DEQNA, which a DELQA imitates once it is told to.  The card
 * takes 22-bit addresses and follows lists of six-word descriptors.
 *
 * Reception is a ring of NRX descriptors closed by a chain.  One of them, the
 * last taken off, is always left invalid, so that the card stops there rather
 * than write over a frame not yet read; drain() sets it going again.
 * Transmission is one frame at a time, waited for.  The card reads a frame
 * straight from the caller's memory: only its header is copied, to put our
 * address in it, and goes in a descriptor of its own.  The address filter is
 * set by transmitting a "setup" frame, which the card loops back as received. */
#include "ether.h"

#define XQ ((volatile u16 *)0174440)	/* 0-5 read as the station address */
#define RBDL 2			/* written: receive list address, low, high */
#define XBDL 4			/* and transmit list; the high word starts it */
#define VAR XQ[6]
#define CSR XQ[7]

#define RE 01			/* receiver enable */
#define SR 02			/* software reset */
#define XL 020			/* transmit list finished with */
#define RL 040			/* receive list ran out */
#define IE 0100
#define XI 0200			/* write 1 to clear, as RI */
#define IL 0400			/* off is internal loopback */
#define RI 0100000
#define RUN (IL | IE | RE)

/* descriptor word 1, above address bits 16-21 */
#define D_VALID 0100000
#define D_CHAIN 040000
#define D_END 020000		/* last buffer of a frame */
#define D_SETUP 010000
#define D_ODD 0200		/* the last word is only its low byte */
/* status word 1 */
#define ST_UNUSED 0100000	/* with ST_ERR clear: not yet */
#define ST_ERR 040000
#define ST_LOOP 020000		/* a setup frame come back */

#define NRX 8
#define BUFSZ 1536
#define DSZ 12
#define RXR 0			/* offsets in the block */
#define TXR 128
#define SETUP 256
#define SETUPSZ 129		/* over 128: bit 0 asks for all multicast */
#define TXB 512
#define RXB (TXB + BUFSZ)
#define MEM (RXB + NRX * BUFSZ)

static u16 click;
static u32 pa;
static u16 rxn;

static void put(u16 off, const void *p, u16 n) { pcopy(pa + off, kpa(p), n); }
static void get(void *p, u16 off, u16 n) { pcopy(kpa(p), pa + off, n); }

/* Write the descriptor at offset at, for n bytes at physical address a. */
static void desc(u16 at, u16 bits, u32 a, u16 n)
{
	u16 d[6], w = bits | (u16)(a >> 16) | (n & 1 ? D_ODD : 0);

	d[0] = ST_UNUSED;
	d[1] = w & ~D_VALID;
	d[2] = (u16)a;
	d[3] = -((n + 1) >> 1);
	d[4] = ST_UNUSED;
	d[5] = 1;
	put(at, d, DSZ);
	put(at + 2, &w, 2);		/* the valid bit last */
}

static void arm(u16 i, u16 valid) { desc(RXR + DSZ * i, valid, pa + RXB + i * BUFSZ, BUFSZ); }

static void setlist(int reg, u16 off)
{
	XQ[reg] = (u16)(pa + off);
	XQ[reg + 1] = (u16)((pa + off) >> 16);
}

/* Transmit a frame of n bytes at a, followed by m at b if m, and wait for the
 * card to finish.  The status is written to the frame's last descriptor. */
static int send(u16 bits, u32 a, u16 n, u32 b, u16 m)
{
	u16 st, i, k, last = m ? TXR + DSZ : TXR;

	pzero(pa + last + DSZ, DSZ);	/* the list ends after the frame */
	if (m) {
		desc(last, D_VALID | D_END | bits, b, m);
		desc(TXR, D_VALID | bits, a, n);
	} else
		desc(TXR, D_VALID | D_END | bits, a, n);
	setlist(XBDL, TXR);
	for (i = 0; i < 10; i++)	/* a millisecond or so */
		for (k = 0; k < 2000; k++) {
			get(&st, last + 8, 2);
			if (!(st & ST_UNUSED) && CSR & XL)
				return st & ST_ERR ? -EIO : 0;
		}
	return -EIO;
}

/* Our address and broadcast, in the card's layout: two groups of seven
 * addresses, each address down a column of an 8-byte-wide table. */
static int setup(void)
{
	u16 i, j;
	u8 c;

	pzero(pa + SETUP, SETUPSZ + 1);
	for (i = 0; i < 14; i++)
		for (j = 0; j < 6; j++) {
			c = i == 1 ? 0377 : mac[j];
			put(SETUP + (i < 7 ? 1 + i : 0101 + i - 7) + 8 * j, &c, 1);
		}
	return send(D_SETUP, pa + SETUP, SETUPSZ, 0, 0);
}

/* Stop all transfers.  Writing the vector with the top bit clear also puts a
 * DELQA in DEQNA mode. */
static void reset(void)
{
	CSR = SR;
	CSR = 0;
	VAR = 0120;
}

static int start(void)
{
	int i;

	if (!QBUS || !probe(&CSR))
		return -ENODEV;
	if (!(click = memalloc(CLICKS(MEM))))
		return -ENOMEM;
	pa = CPA(click);
	pzero(pa, MEM);
	reset();
	for (i = 0; i < 6; i++)
		mac[i] = dmac[i] = XQ[i];
	return 0;
}

/* A new address, as DECnet wants (AA-00-04-00 and the node), or 0s for the
 * card's own.  Kept across closes and opens until unloaded. */
static int setmac(const u8 *m)
{
	int i;
	for (i = 0; i < 6 && !m[i]; i++)
		;
	memcpy(mac, i == 6 ? dmac : m, 6);
	return users ? setup() : 0;	/* else given when the card starts */
}

static void stop(void)
{
	reset();			/* no more transfers into our memory */
	memfree(click, CLICKS(MEM));
}

static void intr(void)
{
	CSR = RUN | (CSR & (RI | XI));
	wakeup(&ptyout);
}

static int cardopen(void)
{
	u16 d[3], i;

	reset();
	for (i = 0; i < NRX; i++)
		arm(i, i < NRX - 1 ? D_VALID : 0);
	d[0] = D_VALID | D_CHAIN | (u16)(pa >> 16);
	d[1] = (u16)(pa + RXR);
	d[2] = 0;
	put(RXR + DSZ * NRX + 2, d, 6);
	pzero(pa + TXR, 3 * DSZ);
	rxn = 0;
	CSR = IL;
	setlist(RBDL, RXR);
	if (setup()) {
		reset();
		return -EIO;
	}
	CSR = RUN | XI;
	return 0;
}

static void cardclose(void) { reset(); }

/* Move received frames from the card into every queue.  Called at spl 7. */
static void drain(void)
{
	u16 st[2], len;

	for (;;) {
		get(st, RXR + DSZ * rxn + 8, 4);
		if ((st[0] & (ST_UNUSED | ST_ERR)) == ST_UNUSED)
			break;
		len = ((st[0] & 03400) | (st[1] & 0377)) + 60;
		if (!(st[0] & ST_LOOP)) {
			if (st[0] & ST_ERR || len > MAXFRAME)
				nerr++;
			else {
				rndevent(len);
				deliver(pa + RXB + rxn * BUFSZ, len);
			}
		}
		arm(rxn, 0);		/* this one now stops the card */
		arm((rxn + NRX - 1) % NRX, D_VALID);
		rxn = (rxn + 1) % NRX;
	}
	if (CSR & RL)
		setlist(RBDL, RXR + DSZ * rxn);
}

/* One frame: destination, source (filled in here), type, data.  A short one,
 * or one at an odd address, is copied whole; of the rest only the header. */
static int write(u32 from, u16 n)
{
	int err;

	if (n < 14 || n > MAXFRAME)
		return -EINVAL;
	if (n < 60 || (u16)from & 1) {
		pzero(pa + TXB, 60);
		pcopy(pa + TXB, from, n);
		pcopy(pa + TXB + 6, kpa(mac), 6);
		err = send(0, pa + TXB, n < 60 ? 60 : n, 0, 0);
	} else {
		pcopy(pa + TXB, from, 14);
		pcopy(pa + TXB + 6, kpa(mac), 6);
		err = send(0, pa + TXB, 14, from + 14, n - 14);
	}
	if (err) {
		nerr++;
		return -EIO;
	}
	ntx++;
	return n;
}

const struct module module = { "xq", start, stop, intr, open, close, read, write, ready, info, setmac };
