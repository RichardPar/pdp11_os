/* ARP, IPv4 and ICMP echo on /dev/eth0.  Addresses are 4 bytes in network
 * order.  No fragments, no IP options in what is sent. */
#include <ip.h>

int ipanswer;
unsigned char ipmac[6], ipaddr[4], ipmask[4], ipgw[4];
unsigned char ipbuf[1600];		/* the frame last received */
static unsigned char out[1514];
static int fd;
static unsigned ident;
static volatile int expired;

#define NARP 8
static struct { unsigned char ip[4], mac[6], used; } arp[NARP];
static int arpnext;

static void tick(int s) { (void)s; expired = 1; alarm(1); }	/* again, if read was missed */

static int same(const unsigned char *a, const unsigned char *b, int n)
{
	while (n--)
		if (*a++ != *b++)
			return 0;
	return 1;
}

int ipparse(const char *s, unsigned char *a)
{
	int i, v, n;
	for (i = 0; i < 4; i++) {
		for (v = n = 0; *s >= '0' && *s <= '9' && n < 3; s++, n++)
			v = v * 10 + *s - '0';
		if (!n || v > 255 || *s != (i < 3 ? '.' : 0))
			return -1;
		a[i] = v;
		s++;
	}
	return 0;
}

unsigned ipsum(const unsigned char *p, unsigned n, unsigned long s)
{
	for (; n > 1; n -= 2, p += 2)
		s += (unsigned)p[0] << 8 | p[1];
	if (n)
		s += (unsigned)p[0] << 8;
	while (s >> 16)
		s = (s & 0xffff) + (s >> 16);
	return ~(unsigned)s;
}

/* /etc/net: address, netmask, gateway, one to a line. */
int ipopen(void)
{
	static unsigned char *const v[3] = { ipaddr, ipmask, ipgw };
	struct modinfo m;
	char l[40];
	int i, f;

	if ((f = open("/etc/net", O_RDONLY)) < 0) {
		perror("/etc/net");
		return -1;
	}
	for (i = 0; i < 3; ) {
		if (getline(f, l, sizeof l) < 0 || (l[0] != '#' && ipparse(l, v[i++]) < 0)) {
			fprintf(2, "/etc/net: need address, netmask and gateway, one to a line\n");
			close(f);
			return -1;
		}
	}
	close(f);
	if (getmod(&m) < 0) {
		fprintf(2, "no network driver loaded; see modload\n");
		return -1;
	}
	memcpy(ipmac, m.mac, 6);
	if ((fd = open("/dev/eth0", O_RDWR)) < 0) {
		perror("/dev/eth0");
		return -1;
	}
	signal(SIGALRM, tick);
	return 0;
}

static int sendarp(int op, const unsigned char *mac, const unsigned char *ip)
{
	static const unsigned char h[10] = { 8, 6, 0, 1, 8, 0, 6, 4, 0, 0 };
	unsigned char f[42];
	memset(f, 0, sizeof f);
	if (op == 1)
		memset(f, 0377, 6);
	else {
		memcpy(f, mac, 6);
		memcpy(f + 32, mac, 6);
	}
	memcpy(f + 12, h, 10);
	f[21] = op;
	memcpy(f + 22, ipmac, 6);
	memcpy(f + 28, ipaddr, 4);
	memcpy(f + 38, ip, 4);
	return write(fd, f, sizeof f);
}

static void learn(const unsigned char *ip, const unsigned char *mac, int add)
{
	int i;
	for (i = 0; i < NARP; i++)
		if (arp[i].used && same(arp[i].ip, ip, 4)) {
			memcpy(arp[i].mac, mac, 6);
			return;
		}
	if (!add)
		return;
	i = arpnext++ % NARP;
	arp[i].used = 1;
	memcpy(arp[i].ip, ip, 4);
	memcpy(arp[i].mac, mac, 6);
}

/* Handle one frame: ARP here, and echo requests.  The length of the IP packet
 * if it is for the caller, else 0. */
static int input(int n)
{
	unsigned char *p = ipbuf + 14;
	unsigned len, hl;

	if (n >= 42 && ipbuf[12] == 8 && ipbuf[13] == 6) {
		if (p[0] || p[1] != 1 || p[2] != 8 || p[3] || p[4] != 6 || p[5] != 4)
			return 0;
		len = same(p + 24, ipaddr, 4);
		learn(p + 14, p + 8, len);
		if (len && p[7] == 1)
			sendarp(2, p + 8, p + 14);
		return 0;
	}
	if (n < 34 || ipbuf[12] != 8 || ipbuf[13] || p[0] >> 4 != 4)
		return 0;
	hl = (p[0] & 15) * 4;
	len = (unsigned)p[2] << 8 | p[3];
	if (hl < 20 || len < hl || len > (unsigned)n - 14 || ipsum(p, hl, 0L) ||
	    p[6] & 077 || p[7] || !same(p + 16, ipaddr, 4))	/* fragment, or not ours */
		return 0;
	for (n = 0; n < 4 && !((p[12 + n] ^ ipaddr[n]) & ipmask[n]); n++)
		;
	if (n == 4)			/* a neighbour: no need to ask */
		learn(p + 12, ipbuf + 6, 1);
	if (p[9] == 1 && len >= hl + 8 && p[hl] == 8) {
		if (!ipanswer)
			return 0;
		if (!ipsum(p + hl, len - hl, 0L)) {
			p[hl] = p[hl + 2] = p[hl + 3] = 0;
			hl = ipsum(p + hl, len - hl, 0L);
			n = (p[0] & 15) * 4;
			p[n + 2] = hl >> 8;
			p[n + 3] = hl;
			ipsend(p + 12, 1, p + n, len - n);
		}
		return 0;
	}
	return len;
}

/* Wait up to secs (0: for ever) for an IP packet, left at ipbuf + 14.  Its
 * length, 0 when time is up or a pseudo-terminal has output, -1 on an error. */
int iprecv(int secs)
{
	long end = time() + secs;
	int n;

	for (;;) {
		expired = 0;
		if (secs)
			alarm(1);
		n = read(fd, ipbuf, sizeof ipbuf);
		alarm(0);
		if (n < 0 && errno != EINTR)
			return -1;
		if (n == 0)		/* a pseudo-terminal has output (netd) */
			return 0;
		if (n > 0 && (n = input(n)) > 0)
			return n;
		if (secs && time() >= end)
			return 0;
	}
}

/* Up to a second for an ARP reply.  Only ARP is handled: anything else that
 * arrives now is dropped, and its sender will repeat it. */
static int arpwait(const unsigned char *hop)
{
	static unsigned char b[1600];
	int n;

	expired = 0;
	alarm(1);
	while (!expired) {
		n = read(fd, b, sizeof b);
		if (n < 0 && errno != EINTR) {
			alarm(0);
			return -1;
		}
		if (n < 42 || b[12] != 8 || b[13] != 6 || !same(b + 38, ipaddr, 4))
			continue;
		learn(b + 28, b + 22, 1);
		if (b[21] == 1)
			sendarp(2, b + 22, b + 28);
		if (same(b + 28, hop, 4))
			break;
	}
	alarm(0);
	return 0;
}

/* -1 with errno EIO if the next hop does not answer ARP. */
int ipsend(const unsigned char *to, int proto, const void *data, unsigned n)
{
	const unsigned char *hop = to;
	unsigned char dst[4], *p = out + 14;
	unsigned s;
	int i, try;

	if (n > 1480) {
		errno = EINVAL;
		return -1;
	}
	memcpy(dst, to, 4);			/* to may be in ipbuf */
	for (i = 0; i < 4; i++)
		if ((dst[i] ^ ipaddr[i]) & ipmask[i])
			hop = ipgw;
	if (hop != ipgw)
		hop = dst;
	memcpy(p + 20, data, n);		/* so may data */
	for (try = 0; ; try++) {
		for (i = 0; i < NARP && !(arp[i].used && same(arp[i].ip, hop, 4)); i++)
			;
		if (i < NARP)
			break;
		if (try == 3) {
			errno = EIO;
			return -1;
		}
		if (sendarp(1, NULL, hop) < 0)
			return -1;
		if (arpwait(hop) < 0)
			return -1;
	}
	memcpy(out, arp[i].mac, 6);
	out[12] = 8;
	out[13] = 0;
	memset(p, 0, 20);
	p[0] = 0105;
	s = n + 20;
	p[2] = s >> 8;
	p[3] = s;
	p[4] = ++ident >> 8;
	p[5] = ident;
	p[8] = 64;
	p[9] = proto;
	memcpy(p + 12, ipaddr, 4);
	memcpy(p + 16, dst, 4);
	s = ipsum(p, 20, 0L);
	p[10] = s >> 8;
	p[11] = s;
	return write(fd, out, n + 34) < 0 ? -1 : 0;
}
