/* netd: the network daemon.  Owns /dev/eth0, answers ARP and ping, and gives
 * telnet connections (port 23) a login on the pseudo-terminals ttyp0-ttyp3,
 * where init has a getty waiting for carrier.  Start it from /etc/rc.
 * TCP here is server side only; segments out of order are dropped and come
 * again. */
#include <ip.h>

#define NCONN 4
#define TXSZ 1024
#define MSS 536
#define WIN 512

#define FIN 1
#define SYN 2
#define RST 4
#define PSH 010
#define ACK 020

#define IAC 255
#define DONT 254
#define DO 253
#define WONT 252
#define WILL 251
#define SB 250
#define T_IP 244
#define SE 240

typedef unsigned long seq;
#define LT(a, b) ((long)((a) - (b)) < 0)

static struct conn {
	unsigned char used, up, ip[4];
	unsigned char closing, fins, finacked, theirfin;	/* fins: FIN sent */
	unsigned port, wnd, mss;
	int pt;				/* master side, or -1 */
	seq una, nxt, max, rcv;		/* una is the number of tx[0] */
	unsigned len;			/* bytes in tx */
	int rto, timer, tries, idle, linger;
	unsigned char ts, tc, cr;	/* telnet parser */
	unsigned char tx[TXSZ];
} conn[NCONN];

static unsigned char seg[20 + 4 + MSS];
static unsigned char *const pkt = ipbuf + 14;

static unsigned get16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }
static seq get32(const unsigned char *p) { return (seq)get16(p) << 16 | get16(p + 2); }
static void put16(unsigned char *p, unsigned v) { p[0] = v >> 8; p[1] = v; }
static void put32(unsigned char *p, seq v) { put16(p, (unsigned)(v >> 16)); put16(p + 2, (unsigned)v); }

static unsigned tcpsum(const unsigned char *ip, const unsigned char *t, unsigned n)
{
	seq s = 6 + (seq)n;
	s += (seq)get16(ip) + get16(ip + 2) + get16(ipaddr) + get16(ipaddr + 2);
	return ipsum(t, n, s);
}

static void tcpout(const unsigned char *ip, unsigned port, seq s, seq a, int flags,
		   unsigned win, const unsigned char *data, unsigned n)
{
	unsigned h = flags & SYN ? 24 : 20;
	memset(seg, 0, 24);
	put16(seg, 23);
	put16(seg + 2, port);
	put32(seg + 4, s);
	if (flags & ACK)
		put32(seg + 8, a);
	seg[12] = h << 2;
	seg[13] = flags;
	put16(seg + 14, win);
	if (flags & SYN) {
		seg[20] = 2;
		seg[21] = 4;
		put16(seg + 22, MSS);
	}
	if (n)
		memcpy(seg + h, data, n);
	put16(seg + 16, tcpsum(ip, seg, h + n));
	ipsend(ip, 6, seg, h + n);
}

static void ack(struct conn *c) { tcpout(c->ip, c->port, c->nxt, c->rcv, ACK, WIN, NULL, 0); }

static void hangup(struct conn *c)
{
	if (c->pt >= 0)
		close(c->pt);		/* drops carrier: the session gets SIGHUP */
	c->pt = -1;
}
static void drop(struct conn *c)
{
	hangup(c);
	c->used = 0;
}

/* Send what may be sent.  force: at least one byte even into a closed window. */
static void output(struct conn *c, int force)
{
	unsigned off, n, w;

	if (!c->up) {
		tcpout(c->ip, c->port, c->una, c->rcv, SYN | ACK, WIN, NULL, 0);
		c->nxt = c->max = c->una + 1;
		return;
	}
	for (;;) {
		off = (unsigned)(c->nxt - c->una);
		if (off >= c->len)
			break;
		n = c->len - off;
		w = c->wnd > off ? c->wnd - off : 0;
		if (!w && force)
			w = 1;
		force = 0;
		if (n > w)
			n = w;
		if (n > c->mss)
			n = c->mss;
		if (!n)
			return;
		tcpout(c->ip, c->port, c->nxt, c->rcv, ACK | PSH, WIN, c->tx + off, n);
		c->nxt += n;
		if (LT(c->max, c->nxt))
			c->max = c->nxt;
	}
	if (c->closing && c->nxt == c->una + c->len && !c->finacked) {
		tcpout(c->ip, c->port, c->nxt, c->rcv, FIN | ACK, WIN, NULL, 0);
		c->fins = 1;
		c->nxt++;
		if (LT(c->max, c->nxt))
			c->max = c->nxt;
	}
}

static int tput(struct conn *c, const unsigned char *p, unsigned n)
{
	if (n > TXSZ - c->len)
		return -1;
	memcpy(c->tx + c->len, p, n);
	c->len += n;
	return 0;
}
static void option(struct conn *c, int verb, int opt)
{
	unsigned char b[3];
	b[0] = IAC;
	b[1] = verb;
	b[2] = opt;
	tput(c, b, 3);
}

/* One byte from the client.  0 if the terminal has no room for it yet. */
static int telnet(struct conn *c, int ch)
{
	unsigned char b = ch;
	int r;

	switch (c->ts) {
	case 0:
		if (ch == IAC) {
			c->ts = 1;
			return 1;
		}
		if (c->cr && (ch == 0 || ch == '\n')) {	/* CR NUL, CR LF: CR */
			c->cr = 0;
			return 1;
		}
	key:
		if (c->pt >= 0) {
			r = write(c->pt, &b, 1);
			if (r == 0)
				return 0;
		}
		c->cr = b == '\r';
		c->ts = 0;
		return 1;
	case 1:
		if (ch == IAC)
			goto key;
		if (ch == T_IP) {
			b = 3;
			goto key;
		}
		c->ts = ch == SB ? 3 : ch >= WILL ? 2 : 0;
		c->tc = ch;
		return 1;
	case 2:				/* we offered to echo and suppress GA */
		if (c->tc == DO && ch != 1 && ch != 3)
			option(c, WONT, ch);
		if (c->tc == WILL)
			option(c, ch == 3 ? DO : DONT, ch);
		c->ts = 0;
		return 1;
	case 3:
		if (ch == IAC)
			c->ts = 4;
		return 1;
	default:
		c->ts = ch == SE ? 0 : 3;
		return 1;
	}
}

/* Take output from the terminal while there is room, doubling IAC. */
static void collect(struct conn *c)
{
	unsigned char b[128];
	unsigned n;
	int i, r;

	while (c->pt >= 0 && (n = (TXSZ - 64 - c->len) / 2) > 0 && TXSZ - 64 > c->len) {
		r = read(c->pt, b, n > sizeof b ? sizeof b : n);
		if (r < 0)		/* EAGAIN: nothing now */
			break;
		if (r == 0) {		/* logged out */
			hangup(c);
			c->closing = 1;
			break;
		}
		for (i = 0; i < r; i++) {
			c->tx[c->len++] = b[i];
			if (b[i] == IAC)
				c->tx[c->len++] = IAC;
		}
	}
}

static void established(struct conn *c)
{
	char dev[] = "/dev/ptm0";

	c->up = 1;
	for (; dev[8] < '0' + NCONN; dev[8]++)
		if ((c->pt = open(dev, O_RDWR)) >= 0)
			break;
	if (c->pt < 0) {
		tput(c, (const unsigned char *)"No free terminals\r\n", 19);
		c->closing = 1;
		return;
	}
	option(c, WILL, 1);
	option(c, WILL, 3);
}

static void tcpin(unsigned n)
{
	unsigned hl = (pkt[0] & 15) * 4, th, port, win, k;
	unsigned char *t = pkt + hl;
	struct conn *c, *f = NULL;
	seq s, a;
	int fl, reply = 0;

	n -= hl;
	if (n < 20 || tcpsum(pkt + 12, t, n))
		return;
	th = (t[12] >> 4) * 4;
	if (th < 20 || th > n)
		return;
	port = get16(t);
	s = get32(t + 4);
	a = get32(t + 8);
	fl = t[13];
	win = get16(t + 14);
	n -= th;
	for (c = conn; c < conn + NCONN; c++) {
		if (!c->used)
			f = c;
		else if (c->port == port && get32(c->ip) == get32(pkt + 12) && get16(t + 2) == 23)
			goto found;
	}
	if (fl & RST)
		return;
	if (get16(t + 2) != 23 || (fl & (SYN | ACK)) != SYN || !f) {
		if (fl & ACK)
			tcpout(pkt + 12, get16(t), a, 0L, RST, 0, NULL, 0);
		else
			tcpout(pkt + 12, get16(t), 0L, s + n + !!(fl & SYN) + !!(fl & FIN), RST | ACK, 0, NULL, 0);
		return;
	}
	c = f;
	memset(c, 0, sizeof *c);
	c->used = 1;
	c->pt = -1;
	memcpy(c->ip, pkt + 12, 4);
	c->port = port;
	c->rcv = s + 1;
	c->wnd = win;
	c->mss = MSS;
	for (k = 20; k + 3 < th && t[k]; k += t[k] == 1 ? 1 : t[k + 1] < 2 ? 40 : t[k + 1])
		if (t[k] == 2 && t[k + 1] == 4) {
			if (get16(t + k + 2) < MSS && get16(t + k + 2) >= 64)
				c->mss = get16(t + k + 2);
			break;
		}
	c->una = c->nxt = c->max = (seq)time() * 4099 + ((seq)port << 7);
	c->rto = 1;
	output(c, 0);
	return;

found:
	c->idle = 0;
	if (fl & RST) {
		if (s == c->rcv)
			drop(c);
		return;
	}
	if (fl & SYN) {			/* ours was lost, or a stray */
		if (c->up)
			ack(c);
		else
			output(c, 0);
		return;
	}
	if (!(fl & ACK))
		return;
	if (LT(c->max, a) || LT(a, c->una)) {
		if (c->up && LT(c->max, a))
			ack(c);
		return;
	}
	if (!c->up) {
		if (a != c->una + 1)
			return;
		c->una++;
		established(c);
		c->timer = c->tries = 0;
	} else if (a != c->una) {
		k = (unsigned)(a - c->una);
		if (k > c->len) {	/* only our FIN lies beyond the data */
			c->finacked = 1;
			k = c->len;
		}
		memcpy(c->tx, c->tx + k, c->len - k);	/* forwards: may overlap */
		c->len -= k;
		c->una = a;
		if (LT(c->nxt, a))
			c->nxt = a;
		c->rto = 1;
		c->timer = 0;
	}
	c->wnd = win;
	c->tries = 0;

	t += th;
	if (n || fl & FIN)
		reply = 1;
	if (LT(s, c->rcv)) {		/* seen some of this before */
		seq d = c->rcv - s;
		if (d > n) {		/* all of it */
			n = 0;
			fl &= ~FIN;
		} else {
			t += (unsigned)d;
			n -= (unsigned)d;
		}
		s = c->rcv;
		reply = 1;
	}
	if (s == c->rcv && !c->theirfin) {
		for (k = 0; k < n && TXSZ - c->len >= 3 && telnet(c, t[k]); k++)
			;
		c->rcv += k;
		if (k == n && fl & FIN) {
			c->rcv++;
			c->theirfin = 1;
			hangup(c);
			c->closing = 1;
		}
	}
	collect(c);
	s = c->nxt;
	output(c, 0);
	if (reply && s == c->nxt)	/* nothing carried the acknowledgement */
		ack(c);
	if (c->finacked && c->theirfin)
		drop(c);
}

/* Once a second. */
static void second(struct conn *c)
{
	if (c->nxt != c->una || c->len || (c->closing && !c->finacked)) {
		if (++c->timer >= c->rto) {
			c->timer = 0;
			if (++c->tries > 8) {
				tcpout(c->ip, c->port, c->max, c->rcv, RST | ACK, 0, NULL, 0);
				drop(c);
				return;
			}
			if (c->rto < 16)
				c->rto *= 2;
			c->nxt = c->una;
			output(c, 1);
		}
	} else if (++c->idle >= 600) {		/* still there? */
		if (c->idle >= 750) {
			drop(c);
			return;
		}
		if (c->idle % 30 == 0)
			tcpout(c->ip, c->port, c->una - 1, c->rcv, ACK, WIN, NULL, 0);
	}
	if (c->finacked && ++c->linger > 10)	/* they never closed */
		drop(c);
}

int main(void)
{
	struct conn *c;
	long last, t;
	int n;

	if (ipopen() < 0)
		return 1;
	ipanswer = 1;
	if ((n = fork()) != 0)
		return n < 0;
	setpgrp();
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	close(0);			/* keep the numbers taken */
	open("/dev/null", O_RDWR);
	dup2(0, 1);
	dup2(0, 2);
	for (last = time(); ; ) {
		if ((n = iprecv(1)) < 0)
			return 1;
		if (n > 0 && pkt[9] == 6)
			tcpin(n);
		t = time();
		for (c = conn; c < conn + NCONN; c++) {
			if (c->used && c->up) {
				collect(c);
				output(c, 0);
			}
			if (c->used && t != last)
				second(c);
		}
		last = t;
	}
}
