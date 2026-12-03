/* DEUNA/DELUA Ethernet (Unibus), as a loadable module.  17774510, vector 120.
 * The controller reaches memory through Unibus map registers 1 and 2, which
 * cover one 16 KB block: control area, 2 transmit and 8 receive buffers.
 * The interrupt handler only acknowledges and wakes; the rings are looked at
 * by the calling process, since pcopy is not for interrupt handlers. */
#include "../kern/kernel.h"

struct xuregs { u16 csr0, csr1, csr2, csr3; };
#define XU ((volatile struct xuregs *)0174510)
#define CSR0HI (*(volatile u8 *)0174511)	/* write 1 to clear */
#define UBMAP ((volatile u16 *)0170200)

#define INTE 0100
#define RSET 040
#define DNI 04000
#define PCEI 040000
#define RCBI 02000
#define GETPCBB 1
#define GETCMD 2
#define START 4
#define PDMD 010
#define STOP 017
#define FC_RDPA 2
#define FC_WRF 011

#define OWN 0100000
#define ERRS 040000
#define STF 01000
#define ENF 0400

#define MEM 16384u
#define NTX 2
#define NRX 8
#define BUFSZ 1536
#define MAXFRAME 1514
#define PCB 0			/* offsets in the block */
#define UDB 8
#define TXR 32
#define RXR 64
#define TXB 512
#define RXB (TXB + NTX * BUFSZ)
#define UBA 020000u		/* bus address of the block: map register 1 */

static u16 click;
static u32 pa;
static u8 mac[6];
static u16 txn, rxn;
static volatile u8 starved;
static u32 nrx, ntx, nerr;

static void put(u16 off, const void *p, u16 n) { pcopy(pa + off, kpa(p), n); }
static void get(void *p, u16 off, u16 n) { pcopy(kpa(p), pa + off, n); }

/* Acknowledge everything, give a command with interrupts off, and wait. */
static int cmd(u16 c)
{
	u16 n, i, s;
	CSR0HI = 0377;
	XU->csr0 = c;
	for (i = 0; i < 20; i++)
		for (n = 0; n < 60000u; n++)
			if ((s = XU->csr0) & (DNI | PCEI)) {
				CSR0HI = s >> 8;
				return s & PCEI ? -EIO : 0;
			}
	return -EIO;
}

static int func(u16 w0, u16 w1, u16 w2)
{
	u16 p[4];
	p[0] = w0;
	p[1] = w1;
	p[2] = w2;
	p[3] = 0;
	put(PCB, p, 8);
	return cmd(GETCMD);
}

static int start(void)
{
	int i;

	if (!probe(&XU->csr0))
		return -ENODEV;
	if (!(click = memalloc(CLICKS(MEM))))
		return -ENOMEM;
	pa = CPA(click);
	pzero(pa, MEM);
	*(volatile u16 *)0172516 |= 040;	/* Unibus map on */
	for (i = 0; i < 2; i++) {
		UBMAP[2 + 2 * i] = (u16)(pa + i * 8192L);
		UBMAP[3 + 2 * i] = (u16)((pa + i * 8192L) >> 16);
	}
	XU->csr0 = RSET;		/* a real one tests itself for seconds */
	for (i = 0; i < 20 && !(XU->csr0 & DNI); i++)
		sleep(&now, 0);
	XU->csr2 = UBA + PCB;
	XU->csr3 = 0;
	if (i == 20 || cmd(GETPCBB) || func(FC_RDPA, 0, 0)) {
		XU->csr0 = RSET;
		memfree(click, CLICKS(MEM));
		return -EIO;
	}
	get(mac, PCB + 2, 6);
	return 0;
}

static void stop(void)
{
	XU->csr0 = RSET;		/* no more transfers into our memory */
	memfree(click, CLICKS(MEM));
}

static void intr(void)
{
	u16 s = XU->csr0;
	CSR0HI = s >> 8;
	if (s & RCBI)
		starved = 1;
	wakeup(&rxn);
}

static int open(void)
{
	u16 d[4], u[6];
	int i, err;

	d[3] = 0;
	for (i = 0; i < NTX; i++) {
		d[0] = 0;
		d[1] = UBA + TXB + i * BUFSZ;
		d[2] = 0;
		put(TXR + 8 * i, d, 8);
	}
	for (i = 0; i < NRX; i++) {
		d[0] = BUFSZ;
		d[1] = UBA + RXB + i * BUFSZ;
		d[2] = OWN;
		put(RXR + 8 * i, d, 8);
	}
	u[0] = UBA + TXR;
	u[1] = 4 << 8;			/* words in an entry */
	u[2] = NTX;
	u[3] = UBA + RXR;
	u[4] = 4 << 8;
	u[5] = NRX;
	put(UDB, u, 12);
	txn = rxn = starved = 0;
	if ((err = func(FC_WRF, UBA + UDB, 0)) || (err = cmd(START)))
		return err;
	XU->csr0 = INTE;		/* changing INTE gives no command */
	return 0;
}

static void close(void)
{
	XU->csr0 = 0;			/* interrupts off */
	cmd(STOP);
}

/* One frame, without its CRC. */
static int read(u32 to, u16 n)
{
	u16 d[4], at, len, s;

	for (;;) {
		s = spl(0340);
		for (;;) {
			get(d, at = RXR + 8 * rxn, 8);
			if (!(d[2] & OWN))
				break;
			if (sleep(&rxn, 1) < 0) {
				spl(s);
				return -EINTR;
			}
		}
		spl(s);
		len = (d[3] & 07777) - 4;
		if (d[2] & ERRS || (d[2] & (STF | ENF)) != (STF | ENF) || len > MAXFRAME) {
			nerr++;
			len = 0;
		} else {
			nrx++;
			if (len > n)
				len = n;
			pcopy(to, pa + RXB + rxn * BUFSZ, len);
		}
		d[2] = OWN;
		d[3] = 0;
		put(at + 6, &d[3], 2);
		put(at + 4, &d[2], 2);
		rxn = (rxn + 1) % NRX;
		if (starved) {
			starved = 0;
			XU->csr0 = INTE | PDMD;
		}
		if (len)
			return len;
	}
}

/* One frame: destination, source (filled in by the controller), type, data. */
static int write(u32 from, u16 n)
{
	u16 d[4], at = TXR + 8 * txn, i, k, len = n < 60 ? 60 : n;

	if (n < 14 || n > MAXFRAME)
		return -EINVAL;
	pzero(pa + TXB + txn * BUFSZ, 60);
	pcopy(pa + TXB + txn * BUFSZ, from, n);
	pcopy(pa + TXB + txn * BUFSZ + 6, kpa(mac), 6);
	d[0] = len;
	d[1] = UBA + TXB + txn * BUFSZ;
	d[2] = OWN | STF | ENF;
	d[3] = 0;
	put(at + 6, &d[3], 2);
	put(at, d, 4);
	put(at + 4, &d[2], 2);		/* the owner bit last */
	XU->csr0 = INTE | PDMD;
	for (i = 0; i < 10; i++)	/* a millisecond or so */
		for (k = 0; k < 2000; k++) {
			get(d, at, 8);
			if (!(d[2] & OWN)) {
				txn = (txn + 1) % NTX;
				if (d[2] & ERRS) {
					nerr++;
					return -EIO;
				}
				ntx++;
				return n;
			}
		}
	nerr++;
	return -EIO;
}

static void info(struct modinfo *m)
{
	memcpy(m->mac, mac, 6);
	m->rx = nrx;
	m->tx = ntx;
	m->err = nerr;
}

const struct module module = { "xu", start, stop, intr, open, close, read, write, info };
