/* netd: the network.  lwIP drives the card (/dev/eth0) and the loopback
 * interface; netd serves the sockets of every other process through the
 * kernel (see sys/kern/sock.c and <sys/sockreq.h>).
 *
 * /etc/net: this machine's address (or "dhcp"), netmask, gateway, and
 * optionally a name server, one to a line.
 *
 * netd [-f]: -f stays in the foreground. */
#include <libc.h>
#include <sys/sockreq.h>
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/raw.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/timeouts.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"

#define NS 16		/* the kernel's sockets */
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOCK_RAW 3
#define SOL_SOCKET 1
#define SO_REUSEADDR 2
#define SO_TYPE 3
#define SO_ERROR 4
#define SO_BROADCAST 6
#define SO_SNDBUF 7
#define SO_RCVBUF 8
#define SO_KEEPALIVE 9
#define IPPROTO_TCP 6
#define TCP_NODELAY 1
#define MAXBACK 4

enum { K_NONE, K_TCP, K_UDP, K_RAW };
enum { C_NEW, C_LISTEN, C_CONNECTING, C_CONN };

struct conn {
	u8 type, state, asked;	/* asked: a request that waits (Q_ACCEPT, ...) */
	u8 eof, wshut, closing, soerr;
	u8 nback, maxback, back[MAXBACK];	/* accepted, for accept() */
	union { struct tcp_pcb *tcp; struct udp_pcb *udp; struct raw_pcb *raw; void *any; } pcb;
	struct pbuf *rx;	/* received, not yet given to the socket */
	u16 rxoff;
} conn[NS];

static int eth = -1, ctl;
static struct netif ethif;
static u8 mac[6], usedhcp;
static u8 buf[1536];

/* The time in milliseconds.  lwIP asks for it constantly and each ask is a
 * system call and a 32-bit divide, so the loop reads the clock once a pass
 * (tick()) and sys_now() hands back that. */
static u32 nowms;

/* The clock moves at most once a tick, and this is called each time round the
 * loop: the 32-bit division (in software) only when it has moved. */
static void tick(void)
{
	static struct timespec last;
	struct timespec t;
	clockget(CLOCK_MONOTONIC, &t);
	if (t.tv_nsec == last.tv_nsec && t.tv_sec == last.tv_sec)
		return;
	last = t;
	nowms = t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

u32_t sys_now(void)
{
	return nowms;
}

/* ---- the card ---- */

static u32 rxn, txn;		/* frames, for ifconfig */

/* A frame in one pbuf, as lwIP builds most (the headers in front of the
 * data), goes to the card as it is; a chain is gathered first.  The driver
 * pads a short frame. */
static err_t linkout(struct netif *n, struct pbuf *p)
{
	static u8 f[1514];
	const void *d = p->payload;
	u16 len = p->len;
	(void)n;
	if (len != p->tot_len) {
		len = pbuf_copy_partial(p, f, sizeof f, 0);
		d = f;
	}
	if (write(eth, d, len) > 0)
		txn++;
	return ERR_OK;
}

static err_t ethinit(struct netif *n)
{
	n->name[0] = 'e';
	n->name[1] = 't';
	n->output = etharp_output;
	n->linkoutput = linkout;
	n->mtu = 1500;
	n->hwaddr_len = 6;
	memcpy(n->hwaddr, mac, 6);
	n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
	return ERR_OK;
}

/* A pool pbuf holds a whole frame, so the card's frames are read straight
 * into one.  With none to be had, a frame is read into buf and lost. */
_Static_assert(PBUF_POOL_BUFSIZE >= 1514, "a pool pbuf holds a frame");
static void ethinput(void)
{
	struct pbuf *p;
	int n;
	for (;;) {
		p = pbuf_alloc(PBUF_RAW, 1514, PBUF_POOL);
		if ((n = p ? read(eth, p->payload, 1514) : read(eth, buf, sizeof buf)) <= 0) {
			if (p)
				pbuf_free(p);
			return;
		}
		rxn++;
		if (!p)
			continue;
		pbuf_realloc(p, n);
		if (ethif.input(p, &ethif) != ERR_OK)
			pbuf_free(p);
	}
}

/* ---- talking to the kernel ---- */

static void reply(int k, int r, int made, const void *d, u16 n)
{
	u16 h[3 + 32];
	h[0] = r;
	h[1] = made;
	h[2] = n;
	memcpy(&h[3], d, n);
	sock(SOCK_REPLY, ctl, h, 6 + n, k);
}

static void setflags(int k, u16 set, u16 clear)
{
	sock(SOCK_FLAGS, ctl, 0, clear, k, set);
}

static void tosa(struct sa *s, const ip_addr_t *ip, u16 port)
{
	s->family = AF_INET;
	s->port[0] = port >> 8;
	s->port[1] = port;
	memcpy(s->addr, &ip_2_ip4(ip)->addr, 4);
}
static void fromsa(const struct sa *s, ip_addr_t *ip, u16 *port)
{
	memcpy(&ip_2_ip4(ip)->addr, s->addr, 4);
	*port = s->port[0] << 8 | s->port[1];
}

static int errno_of(err_t e, int connecting)
{
	switch (e) {
	case ERR_MEM: case ERR_BUF: return ENOBUFS;
	case ERR_TIMEOUT: return ETIMEDOUT;
	case ERR_RTE: return ENETUNREACH;
	case ERR_INPROGRESS: return EINPROGRESS;
	case ERR_USE: return EADDRINUSE;
	case ERR_ALREADY: return EALREADY;
	case ERR_ISCONN: return EISCONN;
	case ERR_CONN: return ENOTCONN;
	case ERR_ABRT: return connecting ? ETIMEDOUT : ECONNABORTED;
	case ERR_RST: return connecting ? ECONNREFUSED : ECONNRESET;
	case ERR_CLSD: return ENOTCONN;
	case ERR_VAL: case ERR_ARG: return EINVAL;
	default: return EIO;
	}
}

/* ---- lwIP's callbacks ---- */

static void in(int k);
static void out(int k);

static int kof(void *arg) { return (int)(u16)arg; }

static err_t tcprecv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
	struct conn *c = &conn[kof(arg)];
	(void)err;
	if (!p) {
		c->eof = 1;
	} else if (c->closing) {	/* nobody to read it */
		tcp_recved(pcb, p->tot_len);
		pbuf_free(p);
		return ERR_OK;
	} else if (c->rx)
		pbuf_cat(c->rx, p);
	else
		c->rx = p;
	in(kof(arg));
	return ERR_OK;
}

static err_t tcpsent(void *arg, struct tcp_pcb *pcb, u16_t len)
{
	(void)pcb, (void)len;
	out(kof(arg));
	return ERR_OK;
}

static err_t tcppoll(void *arg, struct tcp_pcb *pcb)
{
	(void)pcb;
	in(kof(arg));
	out(kof(arg));
	return ERR_OK;
}

static void dropconn(int k);

/* lwIP has freed the pcb */
static void tcperr(void *arg, err_t err)
{
	int k = kof(arg), e;
	struct conn *c = &conn[k];
	e = errno_of(err, c->state == C_CONNECTING);
	c->pcb.any = 0;
	if (c->closing) {
		dropconn(k);
		return;
	}
	c->soerr = e;
	c->eof = 1;
	if (c->asked == Q_CONNECT) {
		c->asked = 0;
		reply(k, -e, 0, 0, 0);
	}
	c->state = C_NEW;
	setflags(k, SF_EOF | SF_WSHUT | e << 8, SF_CONN);
}

static void hook(int k, struct tcp_pcb *p)
{
	tcp_arg(p, (void *)(u16)k);
	tcp_recv(p, tcprecv);
	tcp_sent(p, tcpsent);
	tcp_err(p, tcperr);
	tcp_poll(p, tcppoll, 2);
}

static err_t connected(void *arg, struct tcp_pcb *pcb, err_t err)
{
	int k = kof(arg);
	struct conn *c = &conn[k];
	(void)pcb, (void)err;
	c->state = C_CONN;
	setflags(k, SF_CONN, 0);
	if (c->asked == Q_CONNECT) {
		c->asked = 0;
		reply(k, 0, 0, 0, 0);
	}
	out(k);
	return ERR_OK;
}

static err_t accepted(void *arg, struct tcp_pcb *np, err_t err)
{
	int k = kof(arg), n;
	struct conn *c = &conn[k], *d;
	struct sa sa;

	if (err != ERR_OK || !np)
		return ERR_VAL;
	if (c->nback >= c->maxback && c->asked != Q_ACCEPT) {
		tcp_abort(np);
		return ERR_ABRT;
	}
	if ((n = sock(SOCK_SPARE, ctl, 0, 0, 0)) < 0) {
		tcp_abort(np);
		return ERR_ABRT;
	}
	d = &conn[n];
	memset(d, 0, sizeof *d);
	d->type = K_TCP;
	d->state = C_CONN;
	d->pcb.tcp = np;
	hook(n, np);
	setflags(n, SF_CONN, 0);
	if (c->asked == Q_ACCEPT) {
		c->asked = 0;
		tosa(&sa, &np->remote_ip, np->remote_port);
		reply(k, 0, n + 1, &sa, sizeof sa);
	} else {
		c->back[c->nback++] = n;
		setflags(k, SF_ACCEPT, 0);
	}
	return ERR_OK;
}

/* A datagram, or for a raw socket the IP packet, as a record for the socket. */
static int record(int k, struct pbuf *p, const ip_addr_t *ip, u16 port)
{
	u16 *h = (u16 *)buf, n = p->tot_len > 1472 ? 1472 : p->tot_len;
	h[0] = n;
	tosa((struct sa *)&h[1], ip, port);
	pbuf_copy_partial(p, buf + 10, n, 0);
	return sock(SOCK_PUSH, ctl, buf, 10 + n, k);	/* 0: full; it is lost */
}

static void udprecv(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *ip, u16_t port)
{
	(void)pcb;
	record(kof(arg), p, ip, port);
	pbuf_free(p);
}

static u8_t rawrecv(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *ip)
{
	(void)pcb;
	record(kof(arg), p, ip, 0);
	return 0;		/* lwIP goes on with it: it answers pings itself */
}

/* ---- data both ways ---- */

static void in(int k)
{
	struct conn *c = &conn[k];
	struct pbuf *q;
	int n;

	while ((q = c->rx)) {
		n = sock(SOCK_PUSH, ctl, (u8 *)q->payload + c->rxoff, q->len - c->rxoff, k);
		if (n <= 0)
			return;
		if (c->pcb.tcp)
			tcp_recved(c->pcb.tcp, n);
		if ((c->rxoff += n) < q->len)
			return;
		c->rxoff = 0;
		c->rx = q->next;	/* not pbuf_dechain, which lets go of the rest */
		q->next = 0;
		q->tot_len = q->len;
		pbuf_free(q);
	}
	if (c->eof && c->type == K_TCP)
		setflags(k, SF_EOF, 0);
}

static void finish(int k);

static void out(int k)
{
	struct conn *c = &conn[k];
	struct sockstat st;
	struct sa *sa = (struct sa *)(buf + 2);
	struct pbuf *p;
	ip_addr_t ip;
	u16 port, room, n;
	int r;

	if (c->type == K_TCP) {
		if (c->state != C_CONN || !c->pcb.tcp) {
			if (c->closing)
				finish(k);
			return;
		}
		for (;;) {
			room = tcp_sndbuf(c->pcb.tcp);
			if (room > sizeof buf)
				room = sizeof buf;
			if (!room || tcp_sndqueuelen(c->pcb.tcp) >= TCP_SND_QUEUELEN - 2)
				break;
			if ((r = sock(SOCK_PULL, ctl, buf, room, k, 1)) <= 0)
				break;
			if (tcp_write(c->pcb.tcp, buf, r, TCP_WRITE_FLAG_COPY) != ERR_OK)
				break;
			sock(SOCK_PULL, ctl, 0, r, k, 2);
		}
		tcp_output(c->pcb.tcp);
		sock(SOCK_STAT, ctl, &st, sizeof st, k);
		if (!st.ocnt && c->wshut == 1) {
			tcp_shutdown(c->pcb.tcp, 0, 1);
			c->wshut = 2;
		}
		if (!st.ocnt && c->closing)
			finish(k);
		return;
	}
	while ((r = sock(SOCK_PULL, ctl, buf, sizeof buf, k, 0)) > 0) {
		n = r - 10;
		if (!(p = pbuf_alloc(c->type == K_UDP ? PBUF_TRANSPORT : PBUF_IP, n, PBUF_RAM)))
			continue;	/* lost, as datagrams may be */
		pbuf_take(p, buf + 10, n);
		fromsa(sa, &ip, &port);
		if (c->type == K_UDP)
			sa->family ? udp_sendto(c->pcb.udp, p, &ip, port) : udp_send(c->pcb.udp, p);
		else
			sa->family ? raw_sendto(c->pcb.raw, p, &ip) : raw_send(c->pcb.raw, p);
		pbuf_free(p);
	}
	if (c->closing)
		finish(k);
}

/* ---- closing ---- */

static void dropconn(int k)
{
	struct conn *c = &conn[k];
	if (c->rx)
		pbuf_free(c->rx);
	memset(c, 0, sizeof *c);
	sock(SOCK_FREE, ctl, 0, 0, k);
}

/* The owner has closed it (or never took it): let it go once its data is out. */
static void finish(int k)
{
	struct conn *c = &conn[k];
	struct tcp_pcb *t;
	int i;

	switch (c->type) {
	case K_TCP:
		if ((t = c->pcb.tcp)) {
			if (c->state == C_LISTEN) {
				for (i = 0; i < c->nback; i++)
					finish(c->back[i]);
				tcp_close(t);
			} else {
				tcp_arg(t, 0);
				tcp_recv(t, 0);		/* lwIP's own: drops what comes */
				tcp_sent(t, 0);
				tcp_err(t, 0);
				tcp_poll(t, 0, 0);
				if (tcp_close(t) != ERR_OK)
					tcp_abort(t);
			}
		}
		break;
	case K_UDP:
		udp_remove(c->pcb.udp);
		break;
	case K_RAW:
		raw_remove(c->pcb.raw);
		break;
	}
	dropconn(k);
}

/* ---- requests ---- */

static void ifinfo(struct ifinfo *f)
{
	const ip_addr_t *d = dns_getserver(0);
	memset(f, 0, sizeof *f);
	memcpy(f->addr, &ip_2_ip4(&ethif.ip_addr)->addr, 4);
	memcpy(f->mask, &ip_2_ip4(&ethif.netmask)->addr, 4);
	memcpy(f->gw, &ip_2_ip4(&ethif.gw)->addr, 4);
	memcpy(f->dns, &ip_2_ip4(d)->addr, 4);
	memcpy(f->mac, mac, 6);
	f->rx = rxn;
	f->tx = txn;
	f->flags = (netif_is_up(&ethif) ? IF_UP : 0) | (usedhcp ? IF_DHCP : 0) |
		   (dhcp_supplied_address(&ethif) ? IF_BOUND : 0) | (eth >= 0 ? IF_LINK : 0);
}

static void found(const char *name, const ip_addr_t *ip, void *arg)
{
	int k = kof(arg);
	(void)name;
	if (conn[k].asked != Q_RESOLVE)
		return;
	conn[k].asked = 0;
	if (ip)
		reply(k, 1, 0, &ip_2_ip4(ip)->addr, 4);
	else
		reply(k, -ENOENT, 0, 0, 0);
}

static int setsopt(struct conn *c, struct sockreq *q)
{
	u8 so = 0;
	if (q->a == SOL_SOCKET) {
		if (q->b == SO_REUSEADDR)
			so = SOF_REUSEADDR;
		else if (q->b == SO_KEEPALIVE)
			so = SOF_KEEPALIVE;
		else if (q->b == SO_BROADCAST)
			so = SOF_BROADCAST;
		if (so && c->pcb.any) {
			if (q->c)
				ip_set_option((struct ip_pcb *)c->pcb.any, so);
			else
				ip_reset_option((struct ip_pcb *)c->pcb.any, so);
		}
		return 0;		/* the rest are taken and ignored */
	}
	if (q->a == IPPROTO_TCP && c->type == K_TCP) {
		if (q->b == TCP_NODELAY && c->pcb.tcp) {
			if (q->c)
				tcp_nagle_disable(c->pcb.tcp);
			else
				tcp_nagle_enable(c->pcb.tcp);
		}
		return 0;
	}
	return q->a == 0 ? 0 : -ENOPROTOOPT;	/* IPPROTO_IP */
}

static int getsopt(struct conn *c, struct sockreq *q)
{
	int r;
	if (q->a == SOL_SOCKET)
		switch (q->b) {
		case SO_ERROR:
			r = c->soerr;
			c->soerr = 0;
			return r;
		case SO_TYPE:
			return c->type == K_TCP ? SOCK_STREAM : c->type == K_UDP ? SOCK_DGRAM : SOCK_RAW;
		case SO_SNDBUF:
		case SO_RCVBUF:
			return 2048;
		case SO_REUSEADDR:
			return c->pcb.any && ip_get_option((struct ip_pcb *)c->pcb.any, SOF_REUSEADDR) != 0;
		}
	return 0;
}

static void request(int k)
{
	struct { u16 zero, uid, n; struct sockreq q; } m;
	struct conn *c = &conn[k];
	struct sockreq *q = &m.q;
	struct sa sa;
	struct ifinfo f;
	ip_addr_t ip, ip2, ip3;
	u16 port;
	int r = 0, i;
	err_t e;

	memset(&m, 0, sizeof m);
	if (sock(SOCK_TAKE, ctl, &m, sizeof m, k) < 6)
		return;
	switch (q->op) {
	case Q_SOCKET:
		memset(c, 0, sizeof *c);
		if (q->a != AF_INET)
			r = -EAFNOSUPPORT;
		else if (q->b == SOCK_STREAM && (q->c == 0 || q->c == 6)) {
			c->type = K_TCP;
			if ((c->pcb.tcp = tcp_new()))
				hook(k, c->pcb.tcp);
		} else if (q->b == SOCK_DGRAM && (q->c == 0 || q->c == 17)) {
			c->type = K_UDP;
			if ((c->pcb.udp = udp_new()))
				udp_recv(c->pcb.udp, udprecv, (void *)(u16)k);
		} else if (q->b == SOCK_RAW && q->c == 1) {	/* ICMP */
			c->type = K_RAW;
			if ((c->pcb.raw = raw_new(1)))
				raw_recv(c->pcb.raw, rawrecv, (void *)(u16)k);
		} else
			r = q->b > SOCK_RAW ? -EPROTOTYPE : -EPROTONOSUPPORT;
		if (!r && !c->pcb.any)
			r = -ENOBUFS;
		if (r)
			c->type = K_NONE;
		break;
	case Q_BIND:
		fromsa(&q->u.sa, &ip, &port);
		if (port && port < 1024 && m.uid)
			r = -EACCES;
		else if (c->type == K_TCP && c->pcb.tcp)
			e = tcp_bind(c->pcb.tcp, &ip, port), r = e ? -errno_of(e, 0) : 0;
		else if (c->type == K_UDP)
			e = udp_bind(c->pcb.udp, &ip, port), r = e ? -errno_of(e, 0) : 0;
		else if (c->type == K_RAW)
			r = raw_bind(c->pcb.raw, &ip) ? -EADDRNOTAVAIL : 0;
		else
			r = -EINVAL;
		break;
	case Q_LISTEN: {
		struct tcp_pcb *l;
		if (c->type != K_TCP || !c->pcb.tcp || c->state == C_CONN || c->state == C_CONNECTING) {
			r = c->type == K_TCP ? -EINVAL : -EOPNOTSUPP;
			break;
		}
		if (c->state == C_LISTEN)
			break;
		if (!c->pcb.tcp->local_port)
			tcp_bind(c->pcb.tcp, IP_ADDR_ANY, 0);
		if (!(l = tcp_listen_with_backlog(c->pcb.tcp, MAXBACK))) {
			r = -ENOBUFS;
			break;
		}
		c->pcb.tcp = l;
		tcp_arg(l, (void *)(u16)k);
		tcp_accept(l, accepted);
		c->state = C_LISTEN;
		c->maxback = q->a < 1 ? 1 : q->a > MAXBACK ? MAXBACK : q->a;
		break;
	}
	case Q_ACCEPT:
		if (c->state != C_LISTEN)
			r = -EINVAL;
		else if (c->nback) {
			i = c->back[0];
			memmove(c->back, c->back + 1, --c->nback);
			if (!c->nback)
				setflags(k, 0, SF_ACCEPT);
			if (conn[i].pcb.tcp)
				tosa(&sa, &conn[i].pcb.tcp->remote_ip, conn[i].pcb.tcp->remote_port);
			else
				memset(&sa, 0, sizeof sa);
			reply(k, 0, i + 1, &sa, sizeof sa);
			return;
		} else if (q->a)
			r = -EAGAIN;
		else {
			c->asked = Q_ACCEPT;
			return;
		}
		break;
	case Q_CONNECT:
		fromsa(&q->u.sa, &ip, &port);
		if (c->type == K_UDP) {
			if (q->u.sa.family == AF_INET)
				r = udp_connect(c->pcb.udp, &ip, port) ? -EINVAL : 0;
			else
				udp_disconnect(c->pcb.udp);
			setflags(k, SF_CONN, 0);
			break;
		}
		if (c->type == K_RAW) {
			r = raw_connect(c->pcb.raw, &ip) ? -EINVAL : 0;
			break;
		}
		if (c->state == C_CONN)
			r = -EISCONN;
		else if (c->state == C_CONNECTING)
			r = -EALREADY;
		else if (c->state == C_LISTEN || !c->pcb.tcp)
			r = c->soerr ? -c->soerr : -EINVAL;
		else if ((e = tcp_connect(c->pcb.tcp, &ip, port, connected)))
			r = -errno_of(e, 1);
		else {
			c->state = C_CONNECTING;
			if (q->a)
				r = -EINPROGRESS;
			else {
				c->asked = Q_CONNECT;
				return;
			}
		}
		break;
	case Q_SHUTDOWN:
		if (c->type == K_TCP && c->state != C_CONN)
			r = -ENOTCONN;
		else {
			if (q->a != 1)		/* SHUT_RD, SHUT_RDWR */
				setflags(k, SF_EOF, 0);
			if (q->a != 0) {
				setflags(k, SF_WSHUT, 0);
				if (c->type == K_TCP && !c->wshut)
					c->wshut = 1;
			}
		}
		break;
	case Q_NAME:
		memset(&sa, 0, sizeof sa);
		sa.family = AF_INET;
		if (c->type == K_TCP && c->pcb.tcp) {
			if (q->a && c->state != C_CONN)
				r = -ENOTCONN;
			else if (q->a)
				tosa(&sa, &c->pcb.tcp->remote_ip, c->pcb.tcp->remote_port);
			else
				tosa(&sa, &c->pcb.tcp->local_ip, c->pcb.tcp->local_port);
		} else if (c->type == K_UDP) {
			if (q->a && !(c->pcb.udp->flags & UDP_FLAGS_CONNECTED))
				r = -ENOTCONN;
			else if (q->a)
				tosa(&sa, &c->pcb.udp->remote_ip, c->pcb.udp->remote_port);
			else
				tosa(&sa, &c->pcb.udp->local_ip, c->pcb.udp->local_port);
		} else if (q->a)
			r = -ENOTCONN;
		if (!r) {
			reply(k, 0, 0, &sa, sizeof sa);
			return;
		}
		break;
	case Q_SETOPT:
		r = setsopt(c, q);
		break;
	case Q_GETOPT:
		r = getsopt(c, q);
		break;
	case Q_RESOLVE:
		q->u.name[sizeof q->u.name - 1] = 0;
		if (!strcmp(q->u.name, "localhost"))
			ip4_addr_set_u32(ip_2_ip4(&ip), PP_HTONL(0x7f000001UL)), e = ERR_OK;
		else
			e = dns_gethostbyname(q->u.name, &ip, found, (void *)(u16)k);
		if (e == ERR_OK) {
			reply(k, 1, 0, &ip_2_ip4(&ip)->addr, 4);
			return;
		}
		if (e == ERR_INPROGRESS) {
			c->asked = Q_RESOLVE;
			return;
		}
		r = -ENOENT;
		break;
	case Q_IFGET:
		ifinfo(&f);
		reply(k, 0, 0, &f, sizeof f);
		return;
	case Q_IFSET:
		if (m.uid) {
			r = -EPERM;
			break;
		}
		memcpy(&f, q->u.data, sizeof f);
		memcpy(&ip_2_ip4(&ip)->addr, f.addr, 4);
		memcpy(&ip_2_ip4(&ip2)->addr, f.mask, 4);
		memcpy(&ip_2_ip4(&ip3)->addr, f.gw, 4);
		if (f.flags & IF_DHCP) {
			usedhcp = 1;
			dhcp_start(&ethif);
		} else {
			if (usedhcp)
				dhcp_release_and_stop(&ethif);
			usedhcp = 0;
			netif_set_addr(&ethif, ip_2_ip4(&ip), ip_2_ip4(&ip2), ip_2_ip4(&ip3));
		}
		memcpy(&ip_2_ip4(&ip)->addr, f.dns, 4);
		if (ip_2_ip4(&ip)->addr)
			dns_setserver(0, &ip);
		if (f.flags & IF_UP)
			netif_set_up(&ethif);
		else
			netif_set_down(&ethif);
		break;
	default:
		r = -EINVAL;
	}
	reply(k, r, 0, 0, 0);
}

static void service(int k)
{
	struct conn *c = &conn[k];
	struct sockstat st;

	if (sock(SOCK_STAT, ctl, &st, sizeof st, k) < 0) {
		if (c->type)		/* freed: should not happen */
			memset(c, 0, sizeof *c);
		return;
	}
	if (st.req == 1)
		request(k);
	if (st.state == 3) {		/* its owner has closed it */
		if (c->asked)
			c->asked = 0;
		if (!c->closing) {
			c->closing = 1;
			if (c->rx) {
				if (c->pcb.tcp)
					tcp_recved(c->pcb.tcp, c->rx->tot_len);
				pbuf_free(c->rx);
				c->rx = 0;
			}
		}
		if (c->type == K_NONE) {
			dropconn(k);
			return;
		}
	}
	in(k);
	out(k);
}

/* ---- setting up ---- */

/* Complaints, without stdio: netd has little room. */
static void say(const char *a, const char *b, const char *c)
{
	write(2, "netd: ", 6);
	write(2, a, strlen(a));
	if (b) {
		write(2, b, strlen(b));
		if (c) {
			write(2, c, strlen(c));
		}
	}
	write(2, "\n", 1);
}

static void readconf(ip4_addr_t *a, ip4_addr_t *m, ip4_addr_t *g, ip_addr_t *d)
{
	char l[64];
	int f, i = 0;
	ip4_addr_t *v[3] = { a, m, g };

	if ((f = open("/etc/net", O_RDONLY)) < 0)
		return;
	while (i < 4 && fdgetline(f, l, sizeof l) >= 0) {
		if (l[0] == '#' || !l[0])
			continue;
		if (i == 0 && !strcmp(l, "dhcp"))
			usedhcp = 1;
		else if (i < 3 && !ip4addr_aton(l, v[i]))
			say("/etc/net: bad address ", l, 0);
		else if (i == 3 && !ip4addr_aton(l, ip_2_ip4(d)))
			say("/etc/net: bad name server ", l, 0);
		i++;
	}
	close(f);
}

int main(int argc, char **argv)
{
	struct modinfo mi;
	u32 macseen = 0;
	struct pollfd p[2];
	ip4_addr_t a, m, g;
	ip_addr_t d;
	u32 t;
	unsigned ev;
	int k, n;

	ip4_addr_set_zero(&a);
	ip4_addr_set_zero(&m);
	ip4_addr_set_zero(&g);
	ip_addr_set_zero(&d);
	readconf(&a, &m, &g, &d);
	if (getmod(&mi) >= 0) {
		memcpy(mac, mi.mac, 6);
		if ((eth = open("/dev/eth0", O_RDWR | O_NONBLOCK)) < 0)
			say("/dev/eth0: ", strerror(errno), 0);
	} else
		say("no network driver loaded (see modload): loopback only", 0, 0);
	if ((ctl = sock(SOCK_SERVE, 0, 0, 0, SRV_INET)) < 0) {
		say(strerror(errno), 0, 0);
		return 1;
	}
	if (argc < 2 || strcmp(argv[1], "-f")) {
		if ((n = fork()) != 0)
			return n < 0;
		setpgrp();
		close(0);
		open("/dev/null", O_RDWR);
		dup2(0, 1);
		dup2(0, 2);
	}
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	srand((unsigned)time(0) ^ getpid());

	tick();
	lwip_init();
	if (eth >= 0) {
		netif_add(&ethif, &a, &m, &g, 0, ethinit, ethernet_input);
		netif_set_default(&ethif);
		netif_set_link_up(&ethif);
		netif_set_up(&ethif);
		if (usedhcp)
			dhcp_start(&ethif);
	}
	if (!ip_addr_isany(&d))
		dns_setserver(0, &d);
	else if (!ip4_addr_isany(&g))
		dns_setserver(0, (ip_addr_t *)&g);

	p[0].fd = ctl;
	p[0].events = POLLIN;
	p[1].fd = eth;
	p[1].events = POLLIN;
	for (;;) {
		tick();
		t = sys_timeouts_sleeptime();
		if (t > 500)
			t = 500;
		kpoll(p, eth >= 0 ? 2 : 1, (long)t);
		tick();
		if (eth >= 0)
			ethinput();
		if (eth >= 0 && sys_now() - macseen > 2000) {	/* dnetd may change it */
			macseen = sys_now();
			if (getmod(&mi) >= 0 && memcmp(mi.mac, mac, 6)) {
				memcpy(mac, mi.mac, 6);
				memcpy(ethif.hwaddr, mac, 6);
				if (!ip4_addr_isany_val(*netif_ip4_addr(&ethif)))
					etharp_gratuitous(&ethif);
			}
		}
		ev = (unsigned)sock(SOCK_EVENTS, ctl, 0, 0);
		for (k = 0; k < NS; k++)
			if (ev & 1u << k)
				service(k);
		netif_poll_all();
		sys_check_timeouts();
	}
}
