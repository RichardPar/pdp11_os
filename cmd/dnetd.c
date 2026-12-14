/* dnetd: DECnet Phase IV, as an endnode on the Ethernet.  The DECnet socket
 * server, as netd is the Internet's: the kernel passes it the AF_DECnet
 * socket calls and the data (see <sys/dnreq.h>).
 *
 *   routing layer: endnode hellos to the routers every HELLO seconds; data
 *     goes to the designated router, or straight to a node heard directly
 *   NSP: logical links, segmented messages, acknowledgement and go-back-N
 *     retransmission, the peer's segment or message flow control, and
 *     interrupt messages (acknowledged; their data is dropped)
 *   session control: objects by number or name, access control and
 *     connect data, deferred acceptance
 *   MIRROR (object 25), built in, unless a program listens for it: it
 *     sends back each message, for loop tests from other nodes
 *   nmld, started here, for NML (object 19): what this node is called
 *
 * /etc/decnet holds this node's address and name ("63.152 PDPOS").  The
 * card takes the DECnet address AA-00-04-00-xx-xx; netd follows.
 *
 * With AUTO for the address ("AUTO PDPOS", or just "AUTO") a MOP load server
 * on the Ethernet gives it (MOP AUTOCONFIG, as cppdecnet has).  The answer is
 * kept in /etc/dnauto, in the same form, and renewed while dnetd runs.
 *
 * The designated router's hellos also say how far apart they are, which tells
 * whether the line clock is the 50 or 60 Hz the kernel takes it to be.
 *
 * dnetd [-f]: -f stays in the foreground. */
#include <libc.h>
#include <ctype.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/sockreq.h>
#include <sys/dnreq.h>
#include <netdnet/dn.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>

#define NS 16			/* sockets: the kernel's NSOCK */
#define SEGMAX 512		/* the most data in a segment we take */
#define MSGMAX 1472		/* the longest SOCK_SEQPACKET message */
#define NQ 6			/* segments a link holds to send or resend */
#define WIN 4			/* of those, sent and not yet acknowledged */
#define NBUF 24			/* segment buffers, shared */
#define NASM 3			/* message reassembly buffers, shared */
#define MAXBACK 4
#define HELLO 15		/* seconds between our hellos */
#define LOOPQ 4			/* messages to this node, queued */

#define K_NONE 0
#define K_SOCK 1		/* a socket, not yet anything else */
#define K_LISTEN 2
#define K_LINK 3

/* NSP message flags */
#define M_DATA 0x00
#define M_BOM 0x20
#define M_EOM 0x40
#define M_LS 0x10
#define M_INT 0x30
#define M_ACK 0x04
#define M_OACK 0x14
#define M_CA 0x24
#define M_NOP 0x08
#define M_CI 0x18
#define M_RCI 0x68
#define M_CC 0x28
#define M_DI 0x38
#define M_DC 0x48

struct buf {
	u8 used;
	u16 len;		/* NSP header and data */
	u8 d[16 + SEGMAX];
};

struct link {
	u8 kind, type, state, asked, closing, defer;
	u8 fc;			/* the peer's flow control: 0 none, 1 segment, 2 message */
	u8 xoff, cagot, dead, nback, stalled, mirror;
	u16 laddr, raddr, node, segsize;
	u8 back[MAXBACK];	/* links waiting for accept */
	/* sending */
	u16 nxt;		/* next new segment number */
	u8 qb[NQ], qn, sent;	/* buffers, oldest first; how many sent */
	int credit;		/* the peer's flow control allowance */
	u8 more;		/* the socket has data there was no room for: see out() */
	u16 tries;
	u32 rtime;		/* when to resend */
	u16 rto;
	u16 oth;		/* our next other-data number (link service) */
	/* receiving */
	u16 rcvd;		/* last data segment taken in order */
	u16 orcvd;		/* last other-data segment */
	int ra;		/* reassembly buffer, or -1 */
	/* session control */
	struct dnsa me, peer;
	char acc[3][DN_MAXACCL + 1];	/* user, password, account: ours or theirs */
	u8 opt[DN_MAXOPTL], optl;	/* connect data to send */
	u8 ropt[DN_MAXOPTL], roptl;	/* and as received */
	u16 reason;		/* why it went */
	u8 disd[DN_MAXOPTL], disl;
	u16 uid;
};

static struct link L[NS];
static struct buf B[NBUF];
static struct { int used; u16 len; u8 d[MSGMAX]; } A[NASM];
static int ctl, eth;
static u16 me;			/* area << 10 | node */
static char myname[8];
static u8 mymac[6];
static u8 frame[1600], txf[1600], msg[MSGMAX + 16];
static u16 nextaddr;
static u32 nowms, nexthello;

static struct {
	u16 addr;
	u8 mac[6], prio, level;
	u16 timer;
	u32 heard;
	u8 have;		/* mac is a router's: kept after it goes quiet */
} rt;				/* the designated router */

#define NDIRECT 16
static struct { u16 node; u32 heard; } direct[NDIRECT];
/* Who says hello on this Ethernet, for ncp only: routing does not use it. */
static struct { u16 node, timer; u32 heard; u8 router; } nbr[DN_MAXNODES];
static struct { u16 len, from; u8 d[16 + SEGMAX]; } loopq[LOOPQ];
static int nloop;
static struct dninfo info;

static const u8 allrouters[6] = { 0xab, 0, 0, 3, 0, 0 };
static const u8 allendnodes[6] = { 0xab, 0, 0, 4, 0, 0 };

static void say(const char *a, const char *b)
{
	write(2, "dnetd: ", 7);
	write(2, a, strlen(a));
	if (b)
		write(2, b, strlen(b));
	write(2, "\n", 1);
}

static u32 clock_ms(void)
{
	struct timespec t;
	clockget(CLOCK_MONOTONIC, &t);
	return (u32)t.tv_sec * 1000 + t.tv_nsec / 1000000L;
}

static void put16(u8 *p, u16 v) { p[0] = v; p[1] = v >> 8; }
static u16 get16(const u8 *p) { return p[0] | p[1] << 8; }
static u16 seqadd(u16 a, int n) { return (a + n) & 07777; }
static int after(u16 a, u16 b)	/* a is later than b */
{
	u16 d = (a - b) & 07777;
	return d && d < 2048;
}

/* ---- the kernel ---- */

static void reply(int k, int r, int made, const void *d, u16 n)
{
	u16 h[3 + 61];
	h[0] = r;
	h[1] = made;
	h[2] = n;
	if (n)
		memcpy(&h[3], d, n);
	sock(SOCK_REPLY, ctl, h, 6 + n, k);
}

static void setflags(int k, u16 set, u16 clear)
{
	sock(SOCK_FLAGS, ctl, 0, clear, k, set);
}

static void seterr(int k, int e)
{
	sock(SOCK_FLAGS, ctl, 0, 0, k, (u16)e << 8);
}

/* ---- the routing layer ---- */

static void macof(u8 *m, u16 node)
{
	m[0] = 0xaa;
	m[1] = 0;
	m[2] = 4;
	m[3] = 0;
	m[4] = node;
	m[5] = node >> 8;
}

/* A frame of protocol 60-xx, with its length word. */
static void sendframe(u8 proto, const u8 *dst, const u8 *p, u16 n)
{
	u16 len = 16 + n;
	memcpy(txf, dst, 6);
	memcpy(txf + 6, mymac, 6);
	txf[12] = 0x60;
	txf[13] = proto;
	put16(txf + 14, n);
	memcpy(txf + 16, p, n);
	if (len < 60) {
		memset(txf + len, 0, 60 - len);
		len = 60;
	}
	if (write(eth, txf, len) > 0)
		info.tx++;
}

static void ethsend(const u8 *dst, const u8 *p, u16 n)
{
	sendframe(0x03, dst, p, n);
}

/* ---- MOP AUTOCONFIG ----
 *
 * The program CONFIG_xxxx is asked for by MOP load (60-01), xxxx being our
 * address in hex, or FFFF for none: first of the load assistance multicast,
 * then of the server that volunteers, whose one memory load is a text file:
 * ADDRESS, EXPIRES, SERVER, and perhaps NAME and CHANGED.  To renew an
 * address the request must come from that address's AA-00-04-00 MAC. */

#define LEASE "/etc/dnauto"
#define MOP_LOAD 0		/* memory load with transfer address */
#define MOP_VOLUNTEER 3
#define MOP_PROGRAM 8		/* request program */
#define MOP_ACK 10		/* request memory load */

static const u8 loadservers[6] = { 0xab, 0, 0, 1, 0, 0 };
static u8 autoaddr;		/* /etc/decnet says AUTO */
static char confname[7];	/* the name it gives, which wins */
static u16 lease;		/* the address in LEASE, or 0 */
static long expires;		/* when it runs out; 0 never */
static u8 mstate;		/* 1: looking for a server; 2: asked one */
static u8 mserver[6];
static u32 mdue;		/* when to renew */
static char given[64];		/* what to tell about the last answer */

/* "area.node" at s: the address, or 0.  end: what follows. */
static u16 addrof(const char *s, char **end)
{
	char *p, *e;
	unsigned a, n;
	a = strtoul(s, &p, 10);
	if (*p != '.')
		return 0;
	n = strtoul(p + 1, &e, 10);
	if (e == p + 1 || !a || a > 63 || !n || n > 1023)
		return 0;
	if (end)
		*end = e;
	return a << 10 | n;
}

static void setname(char *to, const char *s)
{
	int i;
	while (*s == ' ' || *s == '\t')
		s++;
	for (i = 0; i < 6 && isalnum((u8)s[i]); i++)
		to[i] = toupper((u8)s[i]);
	memset(to + i, 0, 7 - i);
}

static void loadlease(void)
{
	char b[80], *e;
	u16 a;
	int f;
	lease = 0;
	expires = 0;
	if ((f = open(LEASE, O_RDONLY)) < 0)
		return;
	while (fdgetline(f, b, sizeof b) >= 0) {
		if (!strncmp(b, "# expires ", 10))
			expires = atol(b + 10);
		else if (b[0] != '#' && (a = addrof(b, &e))) {
			lease = a;
			setname(myname, e);
		}
	}
	close(f);
	if (confname[0])
		memcpy(myname, confname, 7);
}

static void savelease(void)
{
	char b[160];
	int f, n;
	n = snprintf(b, sizeof b, "# From MOP AUTOCONFIG, written by dnetd: this node's address and name.\n"
		     "%u.%u %s\n# expires %ld\n", lease >> 10, lease & 1023, myname, expires);
	if ((f = open(LEASE, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0 || write(f, b, n) != n)
		say("cannot write " LEASE ": ", strerror(errno));
	if (f >= 0)
		close(f);
}

static void mopask(const u8 *dst)
{
	static const char hex[] = "0123456789ABCDEF";
	u8 m[17];
	u16 a = lease ? lease : 0xffff;
	int i;
	m[0] = MOP_PROGRAM;
	m[1] = 0;		/* device */
	m[2] = 1;		/* MOP format */
	m[3] = 3;		/* a management image */
	m[4] = 11;
	memcpy(m + 5, "CONFIG_", 7);
	for (i = 0; i < 4; i++)
		m[12 + i] = hex[a >> (12 - 4 * i) & 15];
	m[16] = 0;		/* processor */
	sendframe(0x01, dst, m, sizeof m);
}

/* "2026-12-18T21:00:00Z", or NEVER (0). */
static long expiry(char *s)
{
	struct tm t;
	int v[6], i;
	if (!strncmp(s, "NEVER", 5))
		return 0;
	for (i = 0; i < 6; i++) {
		v[i] = strtoul(s, &s, 10);
		if (*s)
			s++;
	}
	memset(&t, 0, sizeof t);
	t.tm_year = v[0] - 1900;
	t.tm_mon = v[1] - 1;
	t.tm_mday = v[2];
	t.tm_hour = v[3];
	t.tm_min = v[4];
	t.tm_sec = v[5];
	return timegm(&t);
}

/* The file: 1 if it gave an address, now in lease, and it is saved. */
static int mopfile(const u8 *d, u16 n)
{
	char text[200], name[7], from[20], *s, *e;
	long until = 0;
	u16 a = 0;
	if (n >= sizeof text)
		n = sizeof text - 1;
	memcpy(text, d, n);
	text[n] = 0;
	name[0] = from[0] = 0;
	for (s = text; *s; s = e) {
		for (e = s; *e && *e != '\r' && *e != '\n'; e++)
			;
		while (*e == '\r' || *e == '\n')
			*e++ = 0;
		if (!strncmp(s, "ADDRESS ", 8))
			a = addrof(s + 8, 0);
		else if (!strncmp(s, "NAME ", 5))
			setname(name, s + 5);
		else if (!strncmp(s, "EXPIRES ", 8))
			until = expiry(s + 8);
		else if (!strncmp(s, "SERVER ", 7))
			snprintf(from, sizeof from, "%s", s + 7);
	}
	if (!a)
		return 0;
	lease = a;
	expires = until;
	memcpy(myname, confname[0] ? confname : name, 7);
	snprintf(given, sizeof given, "%u.%u %s, from %s", a >> 10, a & 1023, myname, from);
	savelease();
	return 1;
}

/* A frame while a request is out: 1 when the address has come. */
static int mopinput(int n)
{
	static const u8 got[3] = { MOP_ACK, 1, 0 };
	u8 *p = frame + 16;
	u16 len;
	if (!mstate || n < 17 || frame[12] != 0x60 || frame[13] != 0x01 || memcmp(frame, mymac, 6))
		return 0;
	len = get16(frame + 14);
	if (!len || len > (u16)(n - 16))
		return 0;
	if (mstate == 1 && p[0] == MOP_VOLUNTEER) {
		memcpy(mserver, frame + 6, 6);
		mstate = 2;
		mopask(mserver);
	} else if (mstate == 2 && p[0] == MOP_LOAD && len >= 10 && !p[1] && !memcmp(frame + 6, mserver, 6)) {
		sendframe(0x01, mserver, got, sizeof got);
		if (mopfile(p + 6, len - 10)) {	/* less the transfer address */
			mstate = 0;
			return 1;
		}
	}
	return 0;
}

/* Ask for an address, with the card as the request needs it: as the address
 * we had, to renew it, or its own. */
static int mopget(int tries)
{
	struct pollfd p;
	struct modinfo mi;
	u8 m[6];
	u32 until;
	int n, got = 0;
	if ((eth = open("/dev/eth0", O_RDWR | O_NONBLOCK)) < 0) {
		say("/dev/eth0: ", strerror(errno));
		return -1;
	}
	memset(m, 0, 6);
	if (lease)
		macof(m, lease);
	if (fcntl(eth, F_SETMAC, m) < 0 || getmod(&mi) < 0) {
		say("cannot set the card's address: ", strerror(errno));
		close(eth);
		return -1;
	}
	memcpy(mymac, mi.mac, 6);
	p.fd = eth;
	p.events = POLLIN;
	while (!got && tries-- > 0) {
		mstate = 1;
		mopask(loadservers);
		until = clock_ms() + 2000;
		while (!got && (long)(until - clock_ms()) > 0) {
			kpoll(&p, 1, 200L);
			while (!got && (n = read(eth, frame, sizeof frame)) > 0)
				got = mopinput(n);
		}
	}
	mstate = 0;
	close(eth);
	return got ? 0 : -1;
}

/* This node's address, for AUTO: from a load server, or, with none to be
 * heard, the one we had if it has not run out. */
static int configure(int tries)
{
	loadlease();
	if (!mopget(tries))
		say("address ", given);
	else if (lease && (!expires || expires > time(0)))
		say("no load server answered: keeping the address in " LEASE, 0);
	else
		return -1;
	me = lease;
	return 0;
}

/* Renew half way to the expiry, but at least every five minutes: the expiry
 * is by the server's clock, and ours may not have been set to match. */
static void renewlater(void)
{
	long s = (expires - time(0)) / 2;
	if (s > 300)
		s = 300;
	if (s < 30)
		s = 30;
	mdue = nowms + s * 1000;
}

/* An answer to a renewal.  Another address: start again as that one. */
static void renewed(void)
{
	if (lease != me) {
		say("the address has changed to ", given);
		_exit(0);		/* the watching process restarts us */
	}
	renewlater();
}

static void hello(void)
{
	u8 h[34];
	memset(h, 0, sizeof h);
	h[0] = 0x0d;		/* endnode hello */
	h[1] = 2;		/* routing layer 2.0.0 */
	macof(h + 4, me);
	h[10] = 3;		/* endnode */
	put16(h + 11, 1498);	/* block size */
	if (rt.addr)		/* area 13, seed 14..21 */
		memcpy(h + 22, rt.mac, 6);
	put16(h + 28, HELLO);
	h[31] = 2;		/* test data */
	h[32] = h[33] = 0xaa;
	ethsend(allrouters, h, sizeof h);
	nexthello = nowms + HELLO * 1000L;
}

static int isdirect(u16 node)
{
	int i;
	for (i = 0; i < NDIRECT; i++)
		if (direct[i].node == node && nowms - direct[i].heard < 3L * HELLO * 1000)
			return 1;
	return 0;
}

static void heard(u16 node)
{
	int i, old = 0;
	for (i = 0; i < NDIRECT; i++) {
		if (direct[i].node == node)
			break;
		if (direct[i].heard < direct[old].heard)
			old = i;
	}
	if (i == NDIRECT)
		i = old;
	direct[i].node = node;
	direct[i].heard = nowms;
}

/* An endnode's or a router's hello: both carry the node at 8. */
static void neighbour(const u8 *p, u16 n)
{
	u8 router = (*p & 0x0f) == 0x0b;
	u16 node, timer;
	int i, old = 0;
	if (n < (router ? 17 : 30) || p[1] != 2)
		return;
	node = get16(p + 8);
	timer = get16(p + (router ? 15 : 28));
	if (!node || node == me)
		return;
	for (i = 0; i < DN_MAXNODES; i++) {
		if (nbr[i].node == node)
			break;
		if (nbr[i].heard < nbr[old].heard)
			old = i;
	}
	if (i == DN_MAXNODES)
		i = old;
	nbr[i].node = node;
	nbr[i].timer = timer ? timer : HELLO;
	nbr[i].router = router ? 2 : 0;
	nbr[i].heard = nowms;
}

/* Add to ncp's list, once. */
static int listnode(struct dnnode *l, int n, u16 node, u8 router, u32 when)
{
	u32 age = (nowms - when) / 1000;
	int i;
	for (i = 0; i < n; i++)
		if (l[i].node == node)
			return n;
	if (n == DN_MAXNODES)
		return n;
	l[n].node = node;
	l[n].router = router;
	l[n].age = age > 255 ? 255 : age;
	return n + 1;
}

static void nspin(u16 from, u8 *p, u16 n);
static void returned(u8 *p, u16 n);

/* An NSP message to a node.  rqr: return it if it cannot be delivered. */
static void route(u16 node, const u8 *p, u16 n, int rqr)
{
	u8 h[21 + 16 + SEGMAX], dst[6];
	if (node == me) {
		if (nloop < LOOPQ && n <= sizeof loopq[0].d) {
			loopq[nloop].len = n;
			loopq[nloop].from = me;
			memcpy(loopq[nloop++].d, p, n);
		}
		return;
	}
	if (n > sizeof h - 21)
		return;
	memset(h, 0, 21);
	h[0] = 0x06 | (rqr ? 0x08 : 0);	/* long data header */
	macof(h + 3, node);
	macof(h + 11, me);
	memcpy(h + 21, p, n);
	/* A router that has missed a few hellos is more likely busy or its
	 * hello lost than gone: keep sending to it rather than to a node that
	 * is not on this Ethernet.  Its next hello puts it right. */
	if (isdirect(node) || !(rt.addr || rt.have)) {
		h[0] |= 0x20;			/* intra-Ethernet */
		macof(dst, node);
	} else
		memcpy(dst, rt.mac, 6);
	ethsend(dst, h, 21 + n);
}

/* The line clock's rate, by a hello every timer seconds from the same router.
 * Our milliseconds are ticks taken to be at the kernel's rate, so a wrong rate
 * shows as a gap 6/5 or 5/6 of the right one.  Changed only when three gaps
 * running say so: a lost, late or extra hello starts again. */
static void timeclock(u16 router, u16 timer)
{
	static u16 from;
	static u32 last;
	static u8 votes;
	struct machinfo m;
	u32 t;
	u16 hz = 0, same = router == from;
	t = same && machinfo(&m) >= 0 ? (nowms - last) * m.hz / (timer * 100L) : 0;
	from = router;
	last = nowms;
	if (t >= 480 && t <= 520)
		hz = 50;
	else if (t >= 576 && t <= 624)
		hz = 60;
	if (!hz || hz == m.hz) {
		votes = 0;
		return;
	}
	if (++votes < 3)
		return;
	votes = 0;
	from = 0;		/* the gap under way has both rates in it */
	sethz(hz);
}

static void routerhello(const u8 *src, u8 *p, u16 n)
{
	u16 addr, timer;
	u8 prio, level;
	if (n < 18 || p[1] != 2)
		return;
	addr = get16(p + 8);
	if (addr >> 10 != me >> 10)
		return;			/* another area's */
	level = (p[10] & 3) == 1 ? 2 : 1;
	prio = p[13];
	timer = get16(p + 15);
	if (rt.addr && rt.addr != addr && nowms - rt.heard < 3L * rt.timer * 1000 &&
	    (prio < rt.prio || (prio == rt.prio && addr < rt.addr)))
		return;			/* not the designated one */
	if (rt.addr != addr) {
		rt.addr = addr;
		memcpy(rt.mac, src, 6);
		rt.have = 1;
		rt.prio = prio;
		rt.level = level;
		rt.timer = timer ? timer : HELLO;
		rt.heard = nowms;
		hello();		/* name it as our neighbour */
	}
	rt.prio = prio;
	rt.timer = timer ? timer : HELLO;
	rt.heard = nowms;
	timeclock(addr, rt.timer);
}

static void ethinput(void)
{
	int n;
	u16 len, k, src, dst;
	u8 *p;
	while ((n = read(eth, frame, sizeof frame)) > 0) {
		if (mopinput(n)) {
			renewed();
			continue;
		}
		if (n < 17 || frame[12] != 0x60 || frame[13] != 0x03)
			continue;	/* not the routing layer's */
		if (memcmp(frame, mymac, 6) && memcmp(frame, allendnodes, 6) &&
		    memcmp(frame, allrouters, 6))
			continue;
		info.rx++;
		len = get16(frame + 14);
		if (len > n - 16)
			continue;
		p = frame + 16;
		if (*p & 0x80) {	/* padding */
			k = *p & 0x7f;
			if (k >= len)
				continue;
			p += k;
			len -= k;
		}
		if (*p & 1) {		/* control */
			if ((*p & 0x0f) == 0x0b || (*p & 0x0f) == 0x0d)
				neighbour(p, len);
			/* only what is sent to endnodes chooses our router */
			if ((*p & 0x0f) == 0x0b && memcmp(frame, allrouters, 6))
				routerhello(frame + 6, p, len);
			continue;
		}
		if ((*p & 7) != 6 || len < 21)
			continue;	/* only long data headers on the Ethernet */
		dst = get16(p + 7);
		src = get16(p + 15);
		if (*p & 0x10) {	/* ours, come back (addresses swapped or not) */
			if (src == me || dst == me)
				returned(p + 21, len - 21);
			continue;
		}
		if (dst != me)
			continue;
		if (*p & 0x20)
			heard(src);
		nspin(src, p + 21, len - 21);
	}
}

/* ---- buffers ---- */

static int bget(void)
{
	int i;
	for (i = 0; i < NBUF; i++)
		if (!B[i].used) {
			B[i].used = 1;
			return i;
		}
	return -1;
}
static int nfree(void)
{
	int i, n = 0;
	for (i = 0; i < NBUF; i++)
		n += !B[i].used;
	return n;
}

/* ---- NSP: sending ---- */

static int linkof(u16 laddr)
{
	int k;
	if (!laddr)
		return -1;
	for (k = 0; k < NS; k++)
		if (L[k].kind == K_LINK && L[k].laddr == laddr)
			return k;
	return -1;
}

static u16 newaddr(void)
{
	do
		nextaddr++;
	while (!nextaddr || linkof(nextaddr) >= 0);
	return nextaddr;
}

static void ctlmsg(u16 node, u8 flag, u16 dst, u16 src, u16 reason, const u8 *d, u8 dl)
{
	u8 m[8 + DN_MAXOPTL];
	int n = 5;
	m[0] = flag;
	put16(m + 1, dst);
	put16(m + 3, src);
	if (flag == M_DI || flag == M_DC) {
		put16(m + 5, reason);
		n = 7;
		if (flag == M_DI) {
			m[n++] = dl;
			memcpy(m + n, d, dl);
			n += dl;
		}
	}
	if (flag == M_CA)
		n = 3;
	route(node, m, n, 0);
}

static void ack(struct link *l, int other, int nak)
{
	u8 m[7];
	m[0] = other ? M_OACK : M_ACK;
	put16(m + 1, l->raddr);
	put16(m + 3, l->laddr);
	put16(m + 5, 0x8000 | (nak ? 0x1000 : 0) | (other ? l->orcvd : l->rcvd));
	route(l->node, m, 7, 0);
}

/* The connect data of a CI or CC: session control's part. */
static int conndata(struct link *l, u8 *p)
{
	u8 *q = p;
	int i, n;
	if (l->peer.objnum || !l->peer.namel) {
		*q++ = 0;			/* format 0: a number */
		*q++ = l->peer.objnum;
	} else {
		*q++ = 1;			/* format 1: a name */
		*q++ = 0;
		*q++ = l->peer.namel;
		memcpy(q, l->peer.name, l->peer.namel);
		q += l->peer.namel;
	}
	*q++ = 1;				/* source: format 1, our name */
	*q++ = 0;
	n = l->me.namel ? l->me.namel : 5;
	*q++ = n;
	memcpy(q, l->me.namel ? l->me.name : "DNETD", n);
	q += n;
	*q++ = 0x03;				/* menu: access control and data */
	for (i = 0; i < 3; i++) {
		n = strlen(l->acc[i]);
		*q++ = n;
		memcpy(q, l->acc[i], n);
		q += n;
	}
	*q++ = l->optl;
	memcpy(q, l->opt, l->optl);
	q += l->optl;
	return q - p;
}

static void sendci(struct link *l, int again)
{
	u8 m[9 + 2 * (3 + DN_MAXOBJL) + 1 + 3 * (1 + DN_MAXACCL) + 1 + DN_MAXOPTL];
	m[0] = again ? M_RCI : M_CI;
	put16(m + 1, 0);
	put16(m + 3, l->laddr);
	m[5] = 0x01;			/* services: no flow control asked of them */
	m[6] = 2;			/* NSP 4.0 */
	put16(m + 7, SEGMAX);
	route(l->node, m, 9 + conndata(l, m + 9), 1);
}

static void sendcc(struct link *l)
{
	u8 m[10 + DN_MAXOPTL];
	m[0] = M_CC;
	put16(m + 1, l->raddr);
	put16(m + 3, l->laddr);
	m[5] = 0x01;
	m[6] = 2;
	put16(m + 7, SEGMAX);
	m[9] = l->optl;
	memcpy(m + 10, l->opt, l->optl);
	route(l->node, m, 10 + l->optl, 0);
}

/* Send (again) segment i of the queue. */
static void xmit(struct link *l, int i)
{
	struct buf *b = &B[l->qb[i]];
	put16(b->d + 5, 0x8000 | l->rcvd);	/* the latest ack, too */
	route(l->node, b->d, b->len, 0);
	info.txdata++;
}

static void retimer(struct link *l)
{
	l->rtime = nowms + l->rto;
}

/* Send what the window and the peer's flow control allow. */
static void push(struct link *l)
{
	struct buf *b;
	while (l->sent < l->qn && l->sent < WIN && !l->xoff) {
		b = &B[l->qb[l->sent]];
		if (l->fc && l->credit <= 0)
			break;
		if (l->fc == 1 || (l->fc == 2 && b->d[0] & M_EOM))
			l->credit--;
		if (!l->sent)
			retimer(l);
		xmit(l, l->sent++);
	}
}

/* A whole message, made into segments: 0 if there is no room for it. */
static int queuemsg(struct link *l, const u8 *d, int n)
{
	struct buf *b;
	int i, r, segs = n ? (n + l->segsize - 1) / l->segsize : 1;
	if (l->qn + segs > NQ || nfree() < segs)
		return 0;
	for (i = 0; i < segs; i++) {
		b = &B[l->qb[l->qn++] = bget()];
		r = n - i * l->segsize;
		if (r > l->segsize)
			r = l->segsize;
		b->d[0] = (i ? 0 : M_BOM) | (i == segs - 1 ? M_EOM : 0);
		put16(b->d + 1, l->raddr);
		put16(b->d + 3, l->laddr);
		put16(b->d + 7, l->nxt);
		l->nxt = seqadd(l->nxt, 1);
		memcpy(b->d + 9, d + i * l->segsize, r);
		b->len = 9 + r;
	}
	return 1;
}

/* Data from the socket, made into segments.  What finds no room stays in the
 * socket, which asks for attention only when something is written to it: so
 * l->more has work() come back, when acknowledgements may have made room. */
static void out(int k)
{
	struct link *l = &L[k];
	struct sockstat st;
	struct buf *b;
	int r, n, segs;

	l->more = 0;
	if (l->kind != K_LINK || l->state != DL_RUN || l->dead)
		return;
	for (;;) {
		if (sock(SOCK_STAT, ctl, &st, sizeof st, k) < 0 || !st.ocnt)
			break;
		if (l->type == SOCK_SEQPACKET) {
			n = st.next - 10;
			segs = n ? (n + l->segsize - 1) / l->segsize : 1;
			if (l->qn + segs > NQ || nfree() < segs) {
				l->more = 1;
				break;
			}
			if ((r = sock(SOCK_PULL, ctl, msg, sizeof msg, k, 0)) < 10)
				break;
			queuemsg(l, msg + 10, r - 10);
		} else {
			if (l->qn >= NQ || nfree() < 1) {
				l->more = 1;
				break;
			}
			if ((r = sock(SOCK_PULL, ctl, msg, l->segsize, k, 0)) <= 0)
				break;
			b = &B[l->qb[l->qn++] = bget()];
			b->d[0] = M_BOM | M_EOM;
			put16(b->d + 1, l->raddr);
			put16(b->d + 3, l->laddr);
			put16(b->d + 7, l->nxt);
			l->nxt = seqadd(l->nxt, 1);
			memcpy(b->d + 9, msg, r);
			b->len = 9 + r;
		}
	}
	push(l);
}

/* The peer has everything up to n. */
static void acked(struct link *l, u16 n, int nak)
{
	struct buf *b;
	int i, k = 0;
	for (i = 0; i < l->sent; i++) {
		b = &B[l->qb[i]];
		if (after(get16(b->d + 7) & 07777, n))
			break;
		b->used = 0;
		k++;
	}
	if (k) {
		memmove(l->qb, l->qb + k, l->qn - k);
		l->qn -= k;
		l->sent -= k;
		l->tries = 0;
		l->rto = 2000;
		retimer(l);
	}
	if (nak)
		for (i = 0; i < l->sent; i++)
			xmit(l, i);
	push(l);
}

/* ---- session control ---- */

static int errof(u16 reason)
{
	switch (reason) {
	case DNR_NORMAL:
	case DNR_COMPLETE:
		return 0;
	case DNR_NODENAME:
	case DNR_UNREACH:
		return EHOSTUNREACH;
	case DNR_ACCESS:
	case DNR_ACCOUNT:
		return EACCES;
	case DNR_TIMEOUT:
		return ETIMEDOUT;
	case DNR_OBJECT:
	case DNR_OBJNAME:
	case DNR_RESOURCES:
	case DNR_BUSY:
	case DNR_NODES:
	case DNR_PROCS:
	case DNR_NOLINK:
		return ECONNREFUSED;
	}
	return ECONNRESET;
}

static void freelink(int k)
{
	struct link *l = &L[k];
	int i, j;
	for (i = 0; i < NS; i++)	/* not waiting to be accepted any more */
		for (j = 0; j < L[i].nback; j++)
			if (L[i].back[j] == k) {
				memmove(L[i].back + j, L[i].back + j + 1, --L[i].nback - j);
				if (!L[i].nback)
					setflags(i, 0, SF_ACCEPT);
			}
	for (i = 0; i < l->qn; i++)
		B[l->qb[i]].used = 0;
	if (l->ra >= 0)
		A[l->ra].used = 0;
	memset(l, 0, sizeof *l);
	l->ra = -1;
	sock(SOCK_FREE, ctl, 0, 0, k);
}

/* The link has gone: tell the owner why. */
static void gone(int k, u16 reason)
{
	struct link *l = &L[k];
	int e = errof(reason);
	l->reason = reason;
	l->dead = 1;
	l->state = 0;
	if (l->asked == Q_CONNECT) {
		l->asked = 0;
		reply(k, -(e ? e : ECONNREFUSED), 0, 0, 0);
	} else if (e)
		seterr(k, e);
	setflags(k, SF_EOF | SF_WSHUT, SF_CONN);
	if (l->closing || l->mirror)
		freelink(k);
}

static void disconnect(int k, u16 reason)
{
	struct link *l = &L[k];
	ctlmsg(l->node, M_DI, l->raddr, l->laddr, reason, l->disd, l->disl);
	l->state = DL_DI;
	l->tries = 0;
	l->rto = 3000;
	retimer(l);
}

static void running(int k)
{
	struct link *l = &L[k];
	l->state = DL_RUN;
	l->nxt = l->oth = 1;	/* NSP numbers from 1 */
	l->tries = 0;
	l->rto = 2000;
	setflags(k, SF_CONN, 0);
}

static void confirm(int k)
{
	struct link *l = &L[k];
	sendcc(l);
	running(k);
	l->cagot = 0;		/* until they answer, the CC goes again */
	retimer(l);
}

/* A name field of the connect data: format, object, and a name. */
static u8 *endname(u8 *p, u8 *e, struct dnsa *a)
{
	int n;
	memset(a, 0, sizeof *a);
	if (p + 2 > e)
		return 0;
	a->objnum = p[1];
	if (p[0] == 0)
		return p + 2;
	p += p[0] == 2 ? 6 : 2;
	if (p >= e || (n = *p++) > 16 || p + n > e)
		return 0;
	a->namel = n;
	memcpy(a->name, p, n);
	return p + n;
}

static u8 *image(u8 *p, u8 *e, void *to, int max)
{
	int n;
	if (p >= e || (n = *p) > max || p + 1 + n > e)
		return 0;
	memcpy(to, p + 1, n);
	if (max == DN_MAXACCL)
		((char *)to)[n] = 0;
	return p + 1 + n;
}

static int nameq(const struct dnsa *a, const struct dnsa *b)
{
	int i;
	if (a->namel != b->namel)
		return 0;
	for (i = 0; i < a->namel; i++)
		if (toupper((u8)a->name[i]) != toupper((u8)b->name[i]))
			return 0;
	return 1;
}

/* MIRROR, built in: a link with no program behind it. */
static void mirror(u16 from, u8 *p, struct dnsa src)
{
	struct link *l;
	int j = sock(SOCK_SPARE, ctl, 0, 0, SF_DGRAM);
	if (j < 0) {
		ctlmsg(from, M_DC, get16(p + 3), 0, DNR_RESOURCES, 0, 0);
		return;
	}
	l = &L[j];
	memset(l, 0, sizeof *l);
	l->ra = -1;
	l->kind = K_LINK;
	l->type = SOCK_SEQPACKET;
	l->mirror = 1;			/* freed when it goes */
	l->node = from;
	l->raddr = get16(p + 3);
	l->laddr = newaddr();
	l->fc = p[5] >> 2 & 3;
	l->segsize = get16(p + 7);
	if (l->segsize > SEGMAX || !l->segsize)
		l->segsize = SEGMAX;
	l->peer = src;
	l->me.objnum = 25;
	l->rto = 2000;
	l->optl = 2;			/* the longest message it takes */
	put16(l->opt, MSGMAX - 72);
	ctlmsg(from, M_CA, l->raddr, 0, 0, 0, 0);
	confirm(j);
}

static void connectin(u16 from, u8 *p, u16 n)
{
	struct dnsa dst, src;
	struct link *l;
	u8 *e = p + n, *q, menu;
	u16 raddr = get16(p + 3);
	int k, j;

	for (k = 0; k < NS; k++)	/* a repeat */
		if (L[k].kind == K_LINK && L[k].node == from && L[k].raddr == raddr) {
			if (L[k].state == DL_CR)
				ctlmsg(from, M_CA, raddr, 0, 0, 0, 0);
			return;
		}
	if (n < 9 || !(q = endname(p + 9, e, &dst)) || !(q = endname(q, e, &src)) || q >= e) {
		ctlmsg(from, M_DI, raddr, 0, DNR_OBJNAME, 0, 0);
		return;
	}
	for (k = 0; k < NS; k++)
		if (L[k].kind == K_LISTEN &&
		    (dst.objnum ? L[k].me.objnum == dst.objnum : nameq(&L[k].me, &dst)))
			break;
	if (k == NS && (dst.objnum == 25 || (dst.namel == 6 && nameq(&dst, &(struct dnsa){ 0, 0, 6, "MIRROR" })))) {
		mirror(from, p, src);
		return;
	}
	if (k == NS) {
		ctlmsg(from, M_DI, raddr, 0, DNR_OBJECT, 0, 0);
		return;
	}
	if (L[k].nback >= MAXBACK || (j = sock(SOCK_SPARE, ctl, 0, 0,
	    L[k].type == SOCK_SEQPACKET ? SF_DGRAM : 0)) < 0) {
		ctlmsg(from, M_DC, raddr, 0, DNR_RESOURCES, 0, 0);
		return;
	}
	l = &L[j];
	memset(l, 0, sizeof *l);
	l->ra = -1;
	l->kind = K_LINK;
	l->type = L[k].type;
	l->state = DL_CR;
	l->defer = L[k].defer;
	l->node = from;
	l->raddr = raddr;
	l->laddr = newaddr();
	l->fc = p[5] >> 2 & 3;
	l->segsize = get16(p + 7);
	if (l->segsize > SEGMAX || !l->segsize)
		l->segsize = SEGMAX;
	l->me = L[k].me;
	l->peer = src;
	l->rto = 2000;
	menu = *q++;
	if (menu & 1)
		for (j = 0; j < 3 && q; j++)
			q = image(q, e, l->acc[j], DN_MAXACCL);
	if (q && menu & 2 && q < e && *q <= DN_MAXOPTL) {
		l->roptl = *q;
		memcpy(l->ropt, q + 1, *q);
	}
	ctlmsg(from, M_CA, raddr, 0, 0, 0, 0);
	L[k].back[L[k].nback++] = l - L;
	setflags(k, SF_ACCEPT, 0);
	if (L[k].asked == Q_ACCEPT) {
		L[k].asked = 0;
		j = L[k].back[0];
		memmove(L[k].back, L[k].back + 1, --L[k].nback);
		if (!L[k].nback)
			setflags(k, 0, SF_ACCEPT);
		{
			struct { u16 family; struct dnsa a; } r;
			r.family = AF_DECnet;
			r.a = L[j].peer;
			r.a.node = L[j].node;
			if (!L[j].defer)
				confirm(j);	/* first: they may write at once */
			reply(k, 0, j + 1, &r, sizeof r);
		}
	}
}

/* ---- NSP: receiving ---- */

/* A whole message for the socket, or for MIRROR to send back: 0 if there
 * is no room for it yet. */
static int whole(int k, u8 *d, u16 n, u16 iroom)
{
	struct link *l = &L[k];
	u16 h[5];
	if (l->mirror) {		/* function 0: back as 1; anything else: 0xff */
		if (l->qn + (n + l->segsize - 1) / l->segsize + 1 > NQ)
			return 0;
		d[0] = n && !d[0] ? 1 : 0xff;
		queuemsg(l, d, d[0] == 1 ? n : 1);
		push(l);
		return 1;
	}
	if (iroom < 12 + n)
		return 0;
	h[0] = n;
	memset(&h[1], 0, 8);
	memcpy(msg, h, 10);
	memmove(msg + 10, d, n);
	sock(SOCK_PUSH, ctl, msg, 10 + n, k);
	return 1;
}

/* A data segment in order: into the socket, if there is room. */
static int deliver(int k, u8 flags, u8 *d, u16 n)
{
	struct link *l = &L[k];
	struct sockstat st;
	int a;

	st.iroom = 0;
	if (!l->mirror && sock(SOCK_STAT, ctl, &st, sizeof st, k) < 0)
		return 0;
	if (l->type != SOCK_SEQPACKET) {
		if (st.iroom < n)
			return 0;
		sock(SOCK_PUSH, ctl, d, n, k);
		return 1;
	}
	if (flags & M_BOM && flags & M_EOM && l->ra < 0)
		return whole(k, d, n, st.iroom);
	if (flags & M_BOM) {
		if (l->ra < 0) {
			for (a = 0; a < NASM && A[a].used; a++)
				;
			if (a == NASM)
				return 0;
			A[a].used = 1;
			l->ra = a;
		}
		A[l->ra].len = 0;
	}
	if (l->ra < 0)
		return 1;		/* a middle without a start: dropped */
	a = l->ra;
	if (A[a].len + n > MSGMAX)
		n = MSGMAX - A[a].len;	/* too long: cut */
	if (flags & M_EOM) {
		if (A[a].len + n > MSGMAX - 10)
			n = MSGMAX - 10 - A[a].len;
		memcpy(A[a].d + A[a].len, d, n);
		if (!whole(k, A[a].d, A[a].len + n, st.iroom))
			return 0;	/* (the start stays for the next try) */
		A[a].used = 0;
		l->ra = -1;
		return 1;
	}
	memcpy(A[a].d + A[a].len, d, n);
	A[a].len += n;
	return 1;
}

/* The optional ack fields after the addresses. */
static u8 *acks(struct link *l, u8 *p, u8 *e, int other)
{
	u16 v;
	int i;
	for (i = 0; i < 2 && p + 2 <= e; i++) {
		v = get16(p);
		if (!(v & 0x8000))
			break;
		p += 2;
		switch (v >> 12 & 7) {
		case 0:
		case 1:
			if (!other)
				acked(l, v & 07777, (v >> 12 & 7) == 1);
			break;
		case 2:
		case 3:
			if (other)
				acked(l, v & 07777, (v >> 12 & 7) == 3);
			break;
		}
	}
	return p;
}

static void nspin(u16 from, u8 *p, u16 n)
{
	struct link *l;
	u8 *e = p + n, f;
	u16 seg;
	int k;

	if (n < 3)
		return;
	f = p[0];
	if (f == M_CI || f == M_RCI) {
		if (n >= 9)
			connectin(from, p, n);
		return;
	}
	if (f == M_NOP)
		return;
	k = linkof(get16(p + 1));
	if (k < 0 || L[k].node != from) {
		if (f != M_DC && f != M_CA && n >= 5)	/* nobody here: no link */
			ctlmsg(from, M_DC, get16(p + 3), get16(p + 1), DNR_NOLINK, 0, 0);
		return;
	}
	l = &L[k];
	if (f == M_CA) {
		if (l->state == DL_CI) {
			l->cagot = 1;
			l->tries = 0;
			l->rto = 60000;	/* the other end may take its time */
			retimer(l);
		}
		return;
	}
	if (n < 5)
		return;
	if (f == M_CC) {
		if (l->state == DL_CI && n >= 9) {
			l->raddr = get16(p + 3);
			l->fc = p[5] >> 2 & 3;
			l->segsize = get16(p + 7);
			if (!l->segsize || l->segsize > SEGMAX)
				l->segsize = SEGMAX;
			l->roptl = 0;
			if (n > 9 && p[9] <= DN_MAXOPTL && 10 + p[9] <= n) {
				l->roptl = p[9];
				memcpy(l->ropt, p + 10, p[9]);
			}
			running(k);
			l->rcvd = 0;
			ack(l, 0, 0);
			if (l->asked == Q_CONNECT) {
				l->asked = 0;
				reply(k, 0, 0, 0, 0);
			}
			out(k);
		} else if (l->state == DL_RUN)
			ack(l, 0, 0);	/* our ack was lost */
		return;
	}
	if (l->raddr != get16(p + 3) && l->state != DL_CI)
		return;
	if (f == M_DI) {
		l->raddr = get16(p + 3);
		ctlmsg(from, M_DC, l->raddr, l->laddr, DNR_COMPLETE, 0, 0);
		if (n >= 7) {
			l->reason = get16(p + 5);
			l->disl = 0;
			if (n > 7 && p[7] <= DN_MAXOPTL && 8 + p[7] <= n) {
				l->disl = p[7];
				memcpy(l->disd, p + 8, p[7]);
			}
		}
		if (!l->dead)
			gone(k, n >= 7 ? get16(p + 5) : 0);
		return;
	}
	if (f == M_DC) {
		if (l->state == DL_DI || l->closing || l->mirror)
			freelink(k);
		else if (!l->dead)
			gone(k, n >= 7 ? get16(p + 5) : DNR_NOLINK);
		return;
	}
	if (l->state == DL_RUN && !l->cagot)
		l->cagot = 1;		/* they have our CC */
	if (f == M_ACK || f == M_OACK) {
		acks(l, p + 5, e, f == M_OACK);
		return;
	}
	if (f == M_LS || f == M_INT) {
		p = acks(l, p + 5, e, 1);
		if (p + 2 > e)
			return;
		seg = get16(p) & 07777;
		if (seg == seqadd(l->orcvd, 1)) {
			l->orcvd = seg;
			if (f == M_LS && p + 4 <= e) {
				if ((p[2] & 3) == 1)
					l->xoff = 1;
				else if ((p[2] & 3) == 2)
					l->xoff = 0;
				if ((p[2] >> 2 & 3) == 0)
					l->credit += (signed char)p[3];
				push(l);
			}
		}
		ack(l, 1, 0);
		return;
	}
	if ((f & 0x9f) == 0) {		/* data segment */
		if (l->state != DL_RUN)
			return;
		p = acks(l, p + 5, e, 0);
		if (p + 2 > e)
			return;
		seg = get16(p) & 07777;
		p += 2;
		if (seg == seqadd(l->rcvd, 1)) {
			info.rxdata++;
			if (deliver(k, f, p, e - p)) {
				l->rcvd = seg;
				l->stalled = 0;
				ack(l, 0, 0);
			} else {
				l->stalled = 1;	/* no room: they send it again */
				info.dropped++;
			}
		} else
			ack(l, 0, 0);
		return;
	}
}

/* A CI that could not be delivered. */
static void returned(u8 *p, u16 n)
{
	int k;
	if (n < 5 || (p[0] != M_CI && p[0] != M_RCI))
		return;
	if ((k = linkof(get16(p + 3))) >= 0 && L[k].state == DL_CI)
		gone(k, DNR_UNREACH);
}

/* ---- timers ---- */

static void timers(void)
{
	struct link *l;
	int k, i;
	if ((long)(nowms - nexthello) >= 0)
		hello();
	if (autoaddr && expires && (long)(nowms - mdue) >= 0) {
		mstate = 1;
		mopask(loadservers);
		mdue = nowms + 30000L;	/* again, if nothing comes */
	}
	if (rt.addr && nowms - rt.heard > 3L * rt.timer * 1000) {
		rt.addr = 0;		/* the router has gone */
		hello();
	}
	for (k = 0; k < NS; k++) {
		l = &L[k];
		if (l->kind != K_LINK || l->dead || !l->state || (long)(nowms - l->rtime) < 0)
			continue;
		switch (l->state) {
		case DL_CI:
			if (++l->tries > (l->cagot ? 1 : 4)) {
				gone(k, DNR_TIMEOUT);
				continue;
			}
			if (!l->cagot)
				sendci(l, 1);
			l->rto = l->cagot ? 60000 : 5000;
			break;
		case DL_CR:
			if (++l->tries > 24) {	/* two minutes unanswered */
				l->state = 0;
				disconnect(k, DNR_TIMEOUT);
			}
			l->rto = 5000;
			break;
		case DL_RUN:
			if (!l->cagot) {	/* the CC is not answered */
				if (++l->tries > 6) {
					gone(k, DNR_TIMEOUT);
					continue;
				}
				sendcc(l);
				l->rto = 5000;
				break;
			}
			if (l->stalled) {	/* room now? ask for it again */
				l->stalled = 0;
				ack(l, 0, 1);
			}
			if (!l->sent) {
				l->rto = 2000;
				break;
			}
			if (++l->tries > 10) {
				ctlmsg(l->node, M_DI, l->raddr, l->laddr, DNR_TIMEOUT, 0, 0);
				gone(k, DNR_TIMEOUT);
				continue;
			}
			for (i = 0; i < l->sent; i++)
				xmit(l, i);
			info.rexmit++;
			if (l->rto < 16000)
				l->rto *= 2;
			break;
		case DL_DI:
			if (++l->tries > 3) {
				if (l->closing || l->mirror)
					freelink(k);
				else
					gone(k, l->reason);
				continue;
			}
			ctlmsg(l->node, M_DI, l->raddr, l->laddr, l->reason, l->disd, l->disl);
			break;
		}
		retimer(l);
	}
}

/* ---- requests ---- */

/* Kept out of line, with a pointer: gcc 14 (-mlra), inlining the indexed
 * form into request(), reloaded a spilled index from the wrong stack slot
 * after pushing memcpy's arguments, and the reply then overran the stack. */
static __attribute__((noinline)) int pack3(char acc[3][DN_MAXACCL + 1], u8 *d)
{
	u8 *p = d;
	int i, n;
	for (i = 0; i < 3; i++) {
		n = strlen(acc[i]);
		*p++ = n;
		memcpy(p, acc[i], n);
		p += n;
	}
	return p - d;
}

static int setopt(int k, struct dnreq *q, u16 uid)
{
	struct link *l = &L[k];
	u8 *d = q->u.data;
	int i, n, at = 0;
	(void)uid;
	if (q->a != SOL_DECNET)
		return 0;
	switch (q->b) {
	case DSO_CONACCESS:	/* counted strings: user, password, account */
		for (i = 0; i < 3; i++) {
			n = d[at++];
			if (n > DN_MAXACCL || at + n > DNREQ)
				return -EINVAL;
			memcpy(l->acc[i], d + at, n);
			l->acc[i][n] = 0;
			at += n;
		}
		return 0;
	case DSO_CONDATA:
	case DSO_DISDATA:
		if ((n = get16(d + 2)) > DN_MAXOPTL)
			return -EINVAL;
		if (q->b == DSO_CONDATA) {
			l->optl = n;
			memcpy(l->opt, d + 4, n);
		} else {
			l->disl = n;
			memcpy(l->disd, d + 4, n);
		}
		return 0;
	case DSO_ACCEPTMODE:
		l->defer = q->c == ACC_DEFER;
		return 0;
	case DSO_CONACCEPT:
		if (l->kind != K_LINK || l->state != DL_CR)
			return -EINVAL;
		confirm(k);
		return 0;
	case DSO_CONREJECT:
		if (l->kind != K_LINK || l->state != DL_CR)
			return -EINVAL;
		l->reason = q->c;
		disconnect(k, q->c);
		l->dead = 1;
		setflags(k, SF_EOF | SF_WSHUT, 0);
		return 0;
	}
	return 0;
}

static void getopt_(int k, struct dnreq *q)
{
	struct link *l = &L[k];
	u8 d[DNREQ];
	int n = 0;
	struct linkinfo_dn li;
	if (q->a != SOL_DECNET) {
		reply(k, q->a == SOL_SOCKET && q->b == SO_TYPE ? l->type : 0, 0, 0, 0);
		return;
	}
	switch (q->b) {
	case DSO_CONACCESS:
		n = pack3(l->acc, d);
		break;
	case DSO_CONDATA:
	case DSO_DISDATA:
		put16(d, q->b == DSO_DISDATA ? l->reason : 0);
		n = q->b == DSO_CONDATA ? l->roptl : l->disl;
		put16(d + 2, n);
		memcpy(d + 4, q->b == DSO_CONDATA ? l->ropt : l->disd, n);
		n += 4;
		break;
	case DSO_LINKINFO:
		li.idn_segsize = l->segsize;
		li.idn_linkstate = l->state == DL_RUN ? LL_RUNNING : l->state == DL_CI || l->state == DL_CR ?
				   LL_CONNECTING : l->state == DL_DI ? LL_DISCONNECTING : LL_INACTIVE;
		memcpy(d, &li, n = sizeof li);
		break;
	case DSO_ACCEPTMODE:
		reply(k, l->defer, 0, 0, 0);
		return;
	default:
		reply(k, -ENOPROTOOPT, 0, 0, 0);
		return;
	}
	reply(k, n, 0, d, n);
}

static void fillinfo(void)
{
	int k;
	info.addr = me;
	memcpy(info.name, myname, 8);
	memcpy(info.mac, mymac, 6);
	info.router = rt.addr;
	memcpy(info.rmac, rt.mac, 6);
	info.hello = HELLO;
	info.rtimer = rt.timer;
	info.rlevel = rt.level;
	info.rprio = rt.prio;
	info.links = 0;
	info.maxlinks = NS;
	for (k = 0; k < NS; k++)
		info.links += L[k].kind == K_LINK;
	info.ondirect = 0;
	for (k = 0; k < NDIRECT; k++)
		info.ondirect += direct[k].node && nowms - direct[k].heard < 3L * HELLO * 1000;
}

static void request(int k)
{
	struct { u16 zero, uid, n; struct dnreq q; } m;
	struct dnreq *q = &m.q;
	struct link *l = &L[k];
	struct { u16 family; struct dnsa a; } sa;
	struct dnlink dl[4];
	int r = 0, i, n;

	memset(&m, 0, sizeof m);
	if (sock(SOCK_TAKE, ctl, &m, sizeof m, k) < 6)
		return;
	switch (q->op) {
	case Q_SOCKET:
		memset(l, 0, sizeof *l);
		l->ra = -1;
		if (q->a != AF_DECnet)
			r = -EAFNOSUPPORT;
		else if (q->b != SOCK_SEQPACKET && q->b != SOCK_STREAM)
			r = -EPROTOTYPE;
		else if (q->c && q->c != DNPROTO_NSP)
			r = -EPROTONOSUPPORT;
		else {
			l->kind = K_SOCK;
			l->type = q->b;
			l->uid = m.uid;
		}
		break;
	case Q_BIND:
		if (l->kind != K_SOCK)
			r = -EINVAL;
		else if (q->u.sa.objnum && m.uid)
			r = -EACCES;	/* numbered objects are root's */
		else if (q->u.sa.namel > DN_MAXOBJL)
			r = -EINVAL;
		else {
			for (i = 0; i < NS; i++)
				if (L[i].kind && i != k && (L[i].me.objnum || L[i].me.namel) &&
				    (q->u.sa.objnum ? L[i].me.objnum == q->u.sa.objnum : nameq(&L[i].me, &q->u.sa)) &&
				    L[i].kind == K_LISTEN)
					r = -EADDRINUSE;
			if (!r)
				l->me = q->u.sa;
		}
		break;
	case Q_LISTEN:
		if (l->kind == K_LISTEN)
			break;
		if (l->kind != K_SOCK || (!l->me.objnum && !l->me.namel))
			r = -EINVAL;
		else
			l->kind = K_LISTEN;
		break;
	case Q_ACCEPT:
		if (l->kind != K_LISTEN)
			r = -EINVAL;
		else if (l->nback) {
			i = l->back[0];
			memmove(l->back, l->back + 1, --l->nback);
			if (!l->nback)
				setflags(k, 0, SF_ACCEPT);
			sa.family = AF_DECnet;
			sa.a = L[i].peer;
			sa.a.node = L[i].node;
			if (!L[i].defer)
				confirm(i);	/* first: they may write at once */
			reply(k, 0, i + 1, &sa, sizeof sa);
			return;
		} else if (q->a)
			r = -EAGAIN;
		else {
			l->asked = Q_ACCEPT;
			return;
		}
		break;
	case Q_CONNECT:
		if (l->kind == K_LINK)
			r = l->state == DL_RUN ? -EISCONN : l->state == DL_CI ? -EALREADY : -EINVAL;
		else if (l->kind != K_SOCK)
			r = -EINVAL;
		else if (!q->u.sa.objnum && !q->u.sa.namel)
			r = -EINVAL;
		else if (!rt.addr && !rt.have && q->u.sa.node && q->u.sa.node != me && !isdirect(q->u.sa.node) &&
			 q->u.sa.node >> 10 != me >> 10)
			r = -ENETUNREACH;
		else {
			l->kind = K_LINK;
			l->node = q->u.sa.node ? q->u.sa.node : me;
			l->peer = q->u.sa;
			l->laddr = newaddr();
			l->state = DL_CI;
			l->rto = 5000;
			retimer(l);
			sendci(l, 0);
			if (q->a)
				r = -EINPROGRESS;
			else {
				l->asked = Q_CONNECT;
				return;
			}
		}
		break;
	case Q_SHUTDOWN:
		break;
	case Q_NAME:
		sa.family = AF_DECnet;
		if (q->a) {
			if (l->kind != K_LINK)
				r = -ENOTCONN;
			sa.a = l->peer;
			sa.a.node = l->node;
		} else {
			sa.a = l->me;
			sa.a.node = me;
		}
		if (!r) {
			reply(k, 0, 0, &sa, sizeof sa);
			return;
		}
		break;
	case Q_SETOPT:
		r = setopt(k, q, m.uid);
		break;
	case Q_GETOPT:
		getopt_(k, q);
		return;
	case Q_IFGET:
		fillinfo();
		reply(k, 0, 0, &info, sizeof info);
		return;
	case Q_NODES: {
		struct dnnode nl[DN_MAXNODES];
		memset(nl, 0, sizeof nl);
		n = 0;
		if (rt.addr && nowms - rt.heard < 3L * rt.timer * 1000)
			n = listnode(nl, n, rt.addr, 1, rt.heard);
		for (i = 0; i < DN_MAXNODES; i++)
			if (nbr[i].node && nowms - nbr[i].heard < 3L * nbr[i].timer * 1000)
				n = listnode(nl, n, nbr[i].node, nbr[i].router, nbr[i].heard);
		for (i = 0; i < NDIRECT; i++)
			if (direct[i].node && nowms - direct[i].heard < 3L * HELLO * 1000)
				n = listnode(nl, n, direct[i].node, 0, direct[i].heard);
		reply(k, n, 0, nl, n * sizeof nl[0]);
		return;
	}
	case Q_LINKS:			/* a: the first; up to 4 */
		memset(dl, 0, sizeof dl);
		for (i = n = 0; i < NS && n < 4; i++)
			if (L[i].kind == K_LINK && i >= q->a) {
				dl[n].laddr = L[i].laddr;
				dl[n].raddr = L[i].raddr;
				dl[n].node = L[i].node;
				dl[n].state = L[i].dead ? 0 : L[i].state;
				dl[n].sock = i;
				memcpy(dl[n].obj, L[i].peer.namel ? L[i].peer.name : "", L[i].peer.namel);
				if (!L[i].peer.namel && L[i].peer.objnum) {
					u8 o = L[i].peer.objnum;
					char *t = dl[n].obj;
					*t++ = '#';
					if (o >= 100)
						*t++ = '0' + o / 100;
					if (o >= 10)
						*t++ = '0' + o / 10 % 10;
					*t = '0' + o % 10;
				}
				dl[n].uid = L[i].uid;
				n++;
			}
		reply(k, n, 0, dl, n * sizeof dl[0]);
		return;
	default:
		r = -EINVAL;
	}
	reply(k, r, 0, 0, 0);
}

static void service(int k)
{
	struct link *l = &L[k];
	struct sockstat st;
	int i;

	if (sock(SOCK_STAT, ctl, &st, sizeof st, k) < 0) {
		if (l->kind)
			memset(l, 0, sizeof *l), l->ra = -1;
		return;
	}
	if (st.req == 1)
		request(k);
	if (st.state == 3 && !l->closing) {	/* its owner has closed it */
		l->closing = 1;
		l->asked = 0;
		if (l->kind == K_LISTEN) {
			for (i = 0; i < l->nback; i++) {
				L[l->back[i]].closing = 1;
				disconnect(l->back[i], DNR_OBJECT);
			}
			l->nback = 0;
		}
		if (l->kind == K_LINK && l->state == DL_DI)
			return;		/* freed when the DC comes */
		if (l->kind != K_LINK || l->dead) {
			freelink(k);
			return;
		}
		if (l->state == DL_CR) {
			disconnect(k, DNR_ABORT);
			return;
		}
		if (l->state == DL_CI) {	/* they will hear nothing more */
			freelink(k);
			return;
		}
	}
	out(k);
	if (l->closing && l->kind == K_LINK && l->state == DL_RUN && !l->qn) {
		sock(SOCK_STAT, ctl, &st, sizeof st, k);
		if (!st.ocnt)
			disconnect(k, DNR_NORMAL);
	}
	if (l->stalled && st.iroom > 1024) {
		l->stalled = 0;
		ack(l, 0, 1);		/* room again: send it now */
	}
}

/* ---- setting up ---- */

static int readconf(void)
{
	char b[64], *e;
	int f;
	if ((f = open("/etc/decnet", O_RDONLY)) < 0)
		return -1;
	while (fdgetline(f, b, sizeof b) >= 0) {
		if (b[0] == '#' || !b[0])
			continue;
		close(f);
		if (toupper((u8)b[0]) == 'A' && toupper((u8)b[1]) == 'U' && toupper((u8)b[2]) == 'T' &&
		    toupper((u8)b[3]) == 'O' && (!b[4] || isspace((u8)b[4]))) {
			autoaddr = 1;
			setname(confname, b + 4);
			return 0;
		}
		if (!(me = addrof(b, &e)))
			return -1;
		setname(myname, e);
		return 0;
	}
	close(f);
	return -1;
}

/* The card and the channel to the kernel, opened afresh. */
static int startcard(void)
{
	if ((eth = open("/dev/eth0", O_RDWR | O_NONBLOCK)) < 0) {
		say("/dev/eth0: ", strerror(errno));
		return -1;
	}
	if (fcntl(eth, F_SETMAC, mymac) < 0) {
		say("cannot set the card's address: ", strerror(errno));
		close(eth);
		return -1;
	}
	if ((ctl = sock(SOCK_SERVE, 0, 0, 0, SRV_DECNET)) < 0) {
		say(strerror(errno), 0);
		close(eth);
		return -1;
	}
	return 0;
}

/* The routing and NSP work: does not return. */
static void work(void)
{
	struct pollfd p[2];
	unsigned ev;
	int k, n, i;

	memset(L, 0, sizeof L);
	memset(&rt, 0, sizeof rt);
	memset(direct, 0, sizeof direct);
	nloop = 0;
	for (k = 0; k < NS; k++)
		L[k].ra = -1;
	nowms = clock_ms();
	nextaddr = (u16)(nowms ^ getpid());
	if (autoaddr)
		renewlater();
	hello();
	/* NML, so other nodes can ask this one its name: in a grandchild, as
	 * it needs this loop running to bind. */
	if ((n = fork()) == 0) {
		close(ctl);
		close(eth);
		if (fork() == 0)
			execl("/bin/nmld", "nmld", "-f", (char *)0);
		_exit(0);
	}
	if (n > 0)
		waitpid(n, 0, 0);

	p[0].fd = ctl;
	p[0].events = POLLIN;
	p[1].fd = eth;
	p[1].events = POLLIN;
	for (;;) {
		kpoll(p, 2, nloop ? 0L : 200L);
		nowms = clock_ms();
		ethinput();
		/* To this node: as if received.  Each leaves the queue before it is
		 * looked at, or a full window would leave no room for its acks. */
		for (i = nloop; i; i--) {
			n = loopq[0].len;
			memcpy(frame, loopq[0].d, n);
			memmove(loopq, loopq + 1, --nloop * sizeof loopq[0]);
			nspin(me, frame, n);
		}
		ev = (unsigned)sock(SOCK_EVENTS, ctl, 0, 0);
		for (k = 0; k < NS; k++)
			/* unasked: one with more to send, or closed by its owner
			 * and to be disconnected once all is acknowledged */
			if (ev & 1u << k || L[k].more || (L[k].closing && L[k].state == DL_RUN))
				service(k);
		timers();
	}
}

static volatile int worker;

static void stopall(int sig)
{
	(void)sig;
	if (worker > 0)
		kill(worker, SIGTERM);
	_exit(0);
}

int main(int argc, char **argv)
{
	int n, st, have = 1, fg = argc >= 2 && !strcmp(argv[1], "-f");
	struct dninfo d;

	if (readconf() < 0) {
		say("/etc/decnet must give this node's address and name, as 63.152 PDPOS or AUTO PDPOS", 0);
		return 1;
	}
	if (autoaddr) {
		/* Not under a running dnetd: asking changes the card's address. */
		if (!dnet_info(&d)) {
			say("already running", 0);
			return 1;
		}
		if ((have = !configure(4)) == 0)
			say("no MOP load server answered: still asking", 0);
	} else
		unlink(LEASE);		/* an old one would give a wrong name */
	if (have) {
		macof(mymac, me);
		if (startcard() < 0)
			return 1;
	}
	if (fg) {
		signal(SIGPIPE, SIG_IGN);
		if (!have) {
			while (configure(1) < 0)
				sleep(30);
			macof(mymac, me);
			if (startcard() < 0)
				return 1;
		}
		work();
	}
	if ((n = fork()) != 0)
		return n < 0;
	setpgrp();
	close(0);
	open("/dev/null", O_RDWR);
	dup2(0, 1);
	dup2(0, 2);
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGTERM, stopall);
	/* From here this process only watches: the work is in a child, and if
	 * that dies (a fault, killed, or given another address) the card and the
	 * kernel channel are closed, which tells every link's user, and it is
	 * started again. */
	for (;;) {
		if (!have) {
			while (autoaddr && configure(1) < 0)
				sleep(30);
			macof(mymac, me);
			while (startcard() < 0)
				sleep(3);
		}
		if ((worker = fork()) == 0) {
			signal(SIGTERM, SIG_DFL);
			work();
		}
		close(ctl);
		close(eth);
		if (worker > 0)
			waitpid(worker, &st, 0);
		worker = 0;
		have = 0;
		sleep(3);
	}
}
