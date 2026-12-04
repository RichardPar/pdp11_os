/* Sockets, poll, select and name lookup.  netd does the work: each call
 * that is not a read or write is a request to it (see <sys/sockreq.h>). */
#include <libc.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <sys/sockreq.h>
#include <sys/dnreq.h>
#include <netdnet/dn.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <stdarg.h>

static int ifioctl(unsigned long, struct ifreq *);

int poll(struct pollfd *p, nfds_t n, int ms)
{
	return kpoll(p, n, ms < 0 ? -1L : (long)ms);
}

int select(int nfds, fd_set *r, fd_set *w, fd_set *e, struct timeval *tv)
{
	struct pollfd p[FD_SETSIZE];
	fd_set rr, ww;
	int n = 0, i, k, cnt = 0;
	long ms;

	if (nfds > FD_SETSIZE)
		nfds = FD_SETSIZE;
	FD_ZERO(&rr);
	FD_ZERO(&ww);
	for (i = 0; i < nfds; i++) {
		short ev = (r && FD_ISSET(i, r) ? POLLIN : 0) | (w && FD_ISSET(i, w) ? POLLOUT : 0);
		if (ev || (e && FD_ISSET(i, e))) {
			p[n].fd = i;
			p[n].events = ev;
			p[n++].revents = 0;
		}
	}
	ms = !tv ? -1L : tv->tv_sec * 1000 + (tv->tv_usec + 999) / 1000;
	if ((k = kpoll(p, n, ms)) < 0)
		return -1;
	for (i = 0; i < n; i++) {
		if (p[i].revents & POLLNVAL) {
			errno = EBADF;
			return -1;
		}
		if (p[i].events & POLLIN && p[i].revents & (POLLIN | POLLHUP | POLLERR))
			FD_SET(p[i].fd, &rr), cnt++;
		if (p[i].events & POLLOUT && p[i].revents & (POLLOUT | POLLERR | POLLHUP))
			FD_SET(p[i].fd, &ww), cnt++;
	}
	if (r)
		*r = rr;
	if (w)
		*w = ww;
	if (e)
		FD_ZERO(e);
	return cnt;
}

/* ---- the socket calls ---- */

#define QHEAD 8		/* op, a, b, c */

static int ask(int fd, struct sockreq *q, int n, int room)
{
	return sock(SOCK_ASK, fd, q, n, 0, room);
}

static int nonblocking(int fd)
{
	int f = fcntl(fd, F_GETFL);
	return f >= 0 && f & O_NONBLOCK;
}

int socket(int domain, int type, int proto)
{
	struct sockreq q;
	int t = type & 017, fd;
	q.op = Q_SOCKET;
	q.a = domain;
	q.b = t;
	q.c = proto;
	if (domain == AF_DECnet)	/* dnetd's: messages are records */
		fd = sock(SOCK_NEW, (t == SOCK_SEQPACKET ? SF_DGRAM : 0) | SRV_DECNET << 8, &q, QHEAD);
	else if (domain != AF_INET) {
		errno = EAFNOSUPPORT;
		return -1;
	} else
		fd = sock(SOCK_NEW, t == SOCK_STREAM ? 0 : SF_DGRAM, &q, QHEAD);
	if (fd < 0)
		return -1;
	if (type & SOCK_NONBLOCK)
		fcntl(fd, F_SETFL, O_NONBLOCK);
	return fd;
}

int socketpair(int d, int t, int p, int *sv)
{
	(void)d, (void)t, (void)p, (void)sv;
	errno = EAFNOSUPPORT;
	return -1;
}

static int addrreq(int fd, int op, int a, const struct sockaddr *sa, socklen_t len)
{
	struct sockreq q;
	if (sa && sa->sa_family == AF_DECnet) {
		const struct sockaddr_dn *d = (const struct sockaddr_dn *)sa;
		struct dnreq r;
		if (len < sizeof *d || d->sdn_objnamel > DN_MAXOBJL) {
			errno = EINVAL;
			return -1;
		}
		memset(&r, 0, sizeof r);
		r.op = op;
		r.a = a;
		r.u.sa.node = d->sdn_add.a_addr[0] | d->sdn_add.a_addr[1] << 8;
		r.u.sa.objnum = d->sdn_objnum;
		r.u.sa.namel = d->sdn_objnamel;
		memcpy(r.u.sa.name, d->sdn_objname, d->sdn_objnamel);
		return sock(SOCK_ASK, fd, &r, QHEAD + sizeof r.u.sa, 0, 0);
	}
	if (!sa || len < 8) {
		errno = EINVAL;
		return -1;
	}
	q.op = op;
	q.a = a;
	memcpy(&q.u.sa, sa, 8);
	return ask(fd, &q, QHEAD + 8, 0);
}

int bind(int fd, const struct sockaddr *sa, socklen_t len)
{
	return addrreq(fd, Q_BIND, 0, sa, len) < 0 ? -1 : 0;
}

int connect(int fd, const struct sockaddr *sa, socklen_t len)
{
	return addrreq(fd, Q_CONNECT, nonblocking(fd), sa, len) < 0 ? -1 : 0;
}

int listen(int fd, int backlog)
{
	struct sockreq q;
	q.op = Q_LISTEN;
	q.a = backlog;
	return ask(fd, &q, QHEAD, 0) < 0 ? -1 : 0;
}

/* Fill a sockaddr_in from the 8 bytes netd sends, or a sockaddr_dn from
 * dnetd's family and struct dnsa. */
static void outaddr(const void *sa, struct sockaddr *to, socklen_t *len)
{
	struct sockaddr_in a;
	if (!to || !len)
		return;
	if (*(const u16 *)sa == AF_DECnet) {
		const struct dnsa *s = (const struct dnsa *)((const u16 *)sa + 1);
		struct sockaddr_dn d;
		memset(&d, 0, sizeof d);
		d.sdn_family = AF_DECnet;
		d.sdn_objnum = s->objnum;
		d.sdn_objnamel = s->namel;
		memcpy(d.sdn_objname, s->name, s->namel);
		d.sdn_add.a_len = 2;
		d.sdn_add.a_addr[0] = s->node;
		d.sdn_add.a_addr[1] = s->node >> 8;
		memcpy(to, &d, *len < sizeof d ? *len : sizeof d);
		*len = sizeof d;
		return;
	}
	memset(&a, 0, sizeof a);
	memcpy(&a, sa, 8);
	a.sin_family = AF_INET;
	memcpy(to, &a, *len < sizeof a ? *len : sizeof a);
	*len = sizeof a;
}

int accept4(int fd, struct sockaddr *sa, socklen_t *len, int flags)
{
	union { struct sockreq q; u16 r[12]; } u;
	int n;
	u.q.op = Q_ACCEPT;
	u.q.a = nonblocking(fd);
	if ((n = ask(fd, &u.q, QHEAD, sizeof u.r)) < 0)
		return -1;
	outaddr(&u.r, sa, len);
	if (flags & SOCK_NONBLOCK)
		fcntl(n, F_SETFL, O_NONBLOCK);
	return n;
}
int accept(int fd, struct sockaddr *sa, socklen_t *len) { return accept4(fd, sa, len, 0); }

int shutdown(int fd, int how)
{
	struct sockreq q;
	q.op = Q_SHUTDOWN;
	q.a = how;
	return ask(fd, &q, QHEAD, 0) < 0 ? -1 : 0;
}

static int name(int fd, int peer, struct sockaddr *sa, socklen_t *len)
{
	union { struct sockreq q; u16 r[12]; } u;
	u.q.op = Q_NAME;
	u.q.a = peer;
	if (ask(fd, &u.q, QHEAD, sizeof u.r) < 0)
		return -1;
	outaddr(&u.r, sa, len);
	return 0;
}
int getsockname(int fd, struct sockaddr *sa, socklen_t *len) { return name(fd, 0, sa, len); }
int getpeername(int fd, struct sockaddr *sa, socklen_t *len) { return name(fd, 1, sa, len); }

/* DECnet's options carry data both ways. */
static int dnsetopt(int fd, int opt, const void *v, socklen_t len)
{
	struct dnreq r;
	const struct accessdata_dn *a = v;
	int n = 0;
	memset(&r, 0, sizeof r);
	r.op = Q_SETOPT;
	r.a = SOL_DECNET;
	r.b = opt;
	if (opt == DSO_CONACCESS) {
		if (!v || len < sizeof *a || a->acc_userl > DN_MAXACCL || a->acc_passl > DN_MAXACCL ||
		    a->acc_accl > DN_MAXACCL) {
			errno = EINVAL;
			return -1;
		}
		r.u.data[n++] = a->acc_userl;
		memcpy(r.u.data + n, a->acc_user, a->acc_userl);
		n += a->acc_userl;
		r.u.data[n++] = a->acc_passl;
		memcpy(r.u.data + n, a->acc_pass, a->acc_passl);
		n += a->acc_passl;
		r.u.data[n++] = a->acc_accl;
		memcpy(r.u.data + n, a->acc_acc, a->acc_accl);
		n += a->acc_accl;
	} else if (opt == DSO_CONDATA || opt == DSO_DISDATA) {
		if (!v || len < sizeof(struct optdata_dn)) {
			errno = EINVAL;
			return -1;
		}
		memcpy(r.u.data, v, n = sizeof(struct optdata_dn));
	} else
		r.c = v && len >= sizeof(int) ? *(const int *)v : 0;
	return sock(SOCK_ASK, fd, &r, QHEAD + n, 0, 0) < 0 ? -1 : 0;
}

static int dngetopt(int fd, int opt, void *v, socklen_t *len)
{
	struct dnreq r;
	struct accessdata_dn a;
	u8 *d = (u8 *)&r;		/* the reply comes back over the request */
	int n;
	memset(&r, 0, sizeof r);
	r.op = Q_GETOPT;
	r.a = SOL_DECNET;
	r.b = opt;
	if ((n = sock(SOCK_ASK, fd, &r, QHEAD, 0, sizeof r)) < 0)
		return -1;
	if (opt == DSO_CONACCESS) {
		memset(&a, 0, sizeof a);
		memcpy(a.acc_user, d + 1, a.acc_userl = d[0]);
		d += 1 + d[0];
		memcpy(a.acc_pass, d + 1, a.acc_passl = d[0]);
		d += 1 + d[0];
		memcpy(a.acc_acc, d + 1, a.acc_accl = d[0]);
		v && len ? memcpy(v, &a, *len < sizeof a ? *len : sizeof a) : 0;
		if (len)
			*len = sizeof a;
	} else if (opt == DSO_ACCEPTMODE) {
		if (v && len && *len >= sizeof(int))
			*(int *)v = n, *len = sizeof(int);
	} else if (v && len) {
		memcpy(v, d, (socklen_t)n < *len ? (socklen_t)n : *len);
		*len = n;
	}
	return 0;
}

int setsockopt(int fd, int level, int opt, const void *v, socklen_t len)
{
	struct sockreq q;
	if (level == SOL_DECNET)
		return dnsetopt(fd, opt, v, len);
	q.op = Q_SETOPT;
	q.a = level;
	q.b = opt;
	q.c = v && len >= sizeof(int) ? *(const int *)v : v && len ? *(const char *)v : 0;
	return ask(fd, &q, QHEAD, 0) < 0 ? -1 : 0;
}

int getsockopt(int fd, int level, int opt, void *v, socklen_t *len)
{
	struct sockreq q;
	int r;
	if (level == SOL_DECNET)
		return dngetopt(fd, opt, v, len);
	q.op = Q_GETOPT;
	q.a = level;
	q.b = opt;
	if ((r = ask(fd, &q, QHEAD, 0)) < 0)
		return -1;
	if (v && len && *len >= sizeof(int)) {
		memset(v, 0, *len);
		*(int *)v = r;
		if (*len > sizeof(struct linger))
			*len = sizeof(int);
	}
	return 0;
}

/* MSG_DONTWAIT and MSG_NOSIGNAL for one call */
struct around { int fl; sig_t pipe; };
static void before(int fd, int flags, struct around *a)
{
	a->fl = -1;
	if (flags & MSG_DONTWAIT && (a->fl = fcntl(fd, F_GETFL)) >= 0)
		fcntl(fd, F_SETFL, a->fl | O_NONBLOCK);
	a->pipe = flags & MSG_NOSIGNAL ? signal(SIGPIPE, SIG_IGN) : SIG_ERR;
}
static void after(int fd, struct around *a)
{
	int e = errno;
	if (a->fl >= 0)
		fcntl(fd, F_SETFL, a->fl);
	if (a->pipe != SIG_ERR)
		signal(SIGPIPE, a->pipe);
	errno = e;
}

ssize_t sendto(int fd, const void *b, size_t n, int flags, const struct sockaddr *to, socklen_t len)
{
	struct around a;
	int r;
	if (to && len < 8) {
		errno = EINVAL;
		return -1;
	}
	before(fd, flags, &a);
	r = sock(SOCK_SEND, fd, b, n, to);
	after(fd, &a);
	return r;
}
ssize_t send(int fd, const void *b, size_t n, int flags) { return sendto(fd, b, n, flags, 0, 0); }

ssize_t recvfrom(int fd, void *b, size_t n, int flags, struct sockaddr *from, socklen_t *len)
{
	struct around a;
	struct sa sa;
	int r, k;
	size_t got = 0;
	if (flags & (MSG_PEEK | MSG_OOB)) {
		errno = EOPNOTSUPP;
		return -1;
	}
	memset(&sa, 0, sizeof sa);
	before(fd, flags, &a);
	do {
		r = k = sock(SOCK_RECV, fd, (char *)b + got, n - got, from ? &sa : 0);
		if (k > 0)
			got += k;
	} while (flags & MSG_WAITALL && k > 0 && got < n);
	after(fd, &a);
	if (r > 0 && from)
		outaddr(&sa, from, len);
	return got ? (ssize_t)got : r;
}
ssize_t recv(int fd, void *b, size_t n, int flags) { return recvfrom(fd, b, n, flags, 0, 0); }

/* ---- addresses ---- */

int inet_aton(const char *s, struct in_addr *a)
{
	unsigned long v[4];
	unsigned char *b = (unsigned char *)&a->s_addr;
	char *e;
	int n = 0;
	for (;;) {
		if (*s < '0' || *s > '9')
			return 0;
		v[n++] = strtoul(s, &e, 0);
		if (*e != '.' || n == 4)
			break;
		s = e + 1;
	}
	if (*e)
		return 0;
	if (n == 1)		/* a.b.c.d, a.b.c, a.b and a, as of old */
		v[3] = v[0], v[0] = v[0] >> 24, v[1] = v[3] >> 16 & 0377, v[2] = v[3] >> 8 & 0377, v[3] &= 0377;
	else if (n == 2)
		v[3] = v[1] & 0377, v[2] = v[1] >> 8 & 0377, v[1] = v[1] >> 16;
	else if (n == 3)
		v[3] = v[2] & 0377, v[2] >>= 8;
	for (n = 0; n < 4; n++) {
		if (v[n] > 255)
			return 0;
		b[n] = v[n];
	}
	return 1;
}
in_addr_t inet_addr(const char *s)
{
	struct in_addr a;
	return inet_aton(s, &a) ? a.s_addr : INADDR_NONE;
}
const char *inet_ntop(int af, const void *src, char *dst, socklen_t n)
{
	const unsigned char *b = src;
	char t[16];
	if (af != AF_INET) {
		errno = EAFNOSUPPORT;
		return 0;
	}
	sprintf(t, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
	if (strlen(t) >= n) {
		errno = ENOSPC;
		return 0;
	}
	return strcpy(dst, t);
}
char *inet_ntoa(struct in_addr a)
{
	static char b[16];
	inet_ntop(AF_INET, &a, b, sizeof b);
	return b;
}
int inet_pton(int af, const char *s, void *dst)
{
	const char *p;
	int dots = 0;
	if (af != AF_INET) {
		errno = EAFNOSUPPORT;
		return -1;
	}
	for (p = s; *p; p++)	/* only the dotted quad here */
		if (*p == '.')
			dots++;
		else if (*p < '0' || *p > '9')
			return 0;
	return dots == 3 && inet_aton(s, dst);
}

/* ---- names ---- */

int h_errno;

static const struct { const char *name; int port; } serv[] = {
	{ "echo", 7 }, { "discard", 9 }, { "daytime", 13 }, { "ftp", 21 }, { "ssh", 22 },
	{ "telnet", 23 }, { "smtp", 25 }, { "time", 37 }, { "domain", 53 }, { "tftp", 69 },
	{ "finger", 79 }, { "http", 80 }, { "www", 80 }, { "pop3", 110 }, { "ntp", 123 },
	{ "imap", 143 }, { "https", 443 },
};
#define NSERV (sizeof serv / sizeof serv[0])

struct servent *getservbyname(const char *name, const char *proto)
{
	static struct servent s;
	static char *none[1];
	unsigned i;
	for (i = 0; i < NSERV; i++)
		if (!strcmp(serv[i].name, name)) {
			s.s_name = (char *)serv[i].name;
			s.s_aliases = none;
			s.s_port = htons(serv[i].port);
			s.s_proto = (char *)(proto ? proto : "tcp");
			return &s;
		}
	return 0;
}
struct servent *getservbyport(int port, const char *proto)
{
	unsigned i;
	for (i = 0; i < NSERV; i++)
		if (serv[i].port == (int)ntohs(port))
			return getservbyname(serv[i].name, proto);
	return 0;
}

/* Ask netd for a name's address: 0, or an EAI_ error. */
static int resolve(const char *name, struct in_addr *a)
{
	union { struct sockreq q; unsigned char r[4]; } u;
	int s, r, e;
	if (inet_aton(name, a))
		return 0;
	if (strlen(name) >= sizeof u.q.u.name)
		return EAI_NONAME;
	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
		return EAI_SYSTEM;
	u.q.op = Q_RESOLVE;
	strcpy(u.q.u.name, name);
	r = ask(s, &u.q, QHEAD + strlen(name) + 1, 4);
	e = errno;
	close(s);
	errno = e;
	if (r < 0)
		return errno == ENOENT ? EAI_NONAME : errno == EINTR ? EAI_AGAIN : EAI_SYSTEM;
	memcpy(&a->s_addr, u.r, 4);
	return 0;
}

struct hostent *gethostbyname(const char *name)
{
	static struct hostent h;
	static struct in_addr a;
	static char *list[2], *none[1], hname[64];
	int r;
	if ((r = resolve(name, &a))) {
		h_errno = r == EAI_AGAIN ? TRY_AGAIN : r == EAI_NONAME ? HOST_NOT_FOUND : NO_RECOVERY;
		return 0;
	}
	strncpy(hname, name, sizeof hname - 1);
	h.h_name = hname;
	h.h_aliases = none;
	h.h_addrtype = AF_INET;
	h.h_length = 4;
	list[0] = (char *)&a;
	h.h_addr_list = list;
	return &h;
}

struct hostent *gethostbyaddr(const void *addr, socklen_t len, int type)
{
	static char b[16];
	if (type != AF_INET || len < 4) {
		h_errno = NO_RECOVERY;
		return 0;
	}
	inet_ntop(AF_INET, addr, b, sizeof b);
	return gethostbyname(b);
}

const char *hstrerror(int e)
{
	return e == HOST_NOT_FOUND ? "unknown host" : e == TRY_AGAIN ? "try again" : "name server failure";
}

static int portof(const char *s, int *port)
{
	char *e;
	unsigned long v;
	struct servent *sv;
	*port = 0;
	if (!s)
		return 0;
	v = strtoul(s, &e, 10);
	if (*s && !*e && v < 65536) {
		*port = v;
		return 0;
	}
	if ((sv = getservbyname(s, 0))) {
		*port = ntohs(sv->s_port);
		return 0;
	}
	return EAI_SERVICE;
}

int getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **res)
{
	struct addrinfo h, *ai, *last = 0;
	struct sockaddr_in *sin;
	struct in_addr a;
	int port, r, i;
	static const int types[2][2] = { { SOCK_STREAM, IPPROTO_TCP }, { SOCK_DGRAM, IPPROTO_UDP } };

	*res = 0;
	memset(&h, 0, sizeof h);
	if (hints)
		h = *hints;
	if (h.ai_family != AF_UNSPEC && h.ai_family != AF_INET)
		return EAI_FAMILY;
	if (h.ai_socktype && h.ai_socktype != SOCK_STREAM && h.ai_socktype != SOCK_DGRAM && h.ai_socktype != SOCK_RAW)
		return EAI_SOCKTYPE;
	if (!node && !service)
		return EAI_NONAME;
	if ((r = portof(service, &port)))
		return r;
	if (!node)
		a.s_addr = h.ai_flags & AI_PASSIVE ? INADDR_ANY : htonl(INADDR_LOOPBACK);
	else if (h.ai_flags & AI_NUMERICHOST) {
		if (!inet_aton(node, &a))
			return EAI_NONAME;
	} else if ((r = resolve(node, &a)))
		return r;
	for (i = 0; i < 2; i++) {
		if (h.ai_socktype && h.ai_socktype != types[i][0])
			continue;
		if (!(ai = malloc(sizeof *ai + sizeof *sin + (node ? strlen(node) + 1 : 1)))) {
			freeaddrinfo(*res);
			*res = 0;
			return EAI_MEMORY;
		}
		memset(ai, 0, sizeof *ai + sizeof *sin);
		sin = (struct sockaddr_in *)(ai + 1);
		sin->sin_family = AF_INET;
		sin->sin_port = htons(port);
		sin->sin_addr = a;
		ai->ai_family = AF_INET;
		ai->ai_socktype = types[i][0];
		ai->ai_protocol = types[i][1];
		ai->ai_addrlen = sizeof *sin;
		ai->ai_addr = (struct sockaddr *)sin;
		if (h.ai_flags & AI_CANONNAME)
			ai->ai_canonname = strcpy((char *)(sin + 1), node ? node : "");
		if (last)
			last->ai_next = ai;
		else
			*res = ai;
		last = ai;
		if (h.ai_socktype == SOCK_RAW)
			break;
	}
	if (!*res && h.ai_socktype == SOCK_RAW) {
		h.ai_socktype = 0;	/* raw: one entry, as for a stream */
		r = getaddrinfo(node, service, &h, res);
		if (!r) {
			freeaddrinfo((*res)->ai_next);
			(*res)->ai_next = 0;
			(*res)->ai_socktype = SOCK_RAW;
			(*res)->ai_protocol = hints->ai_protocol;
		}
		return r;
	}
	return 0;
}

void freeaddrinfo(struct addrinfo *ai)
{
	struct addrinfo *n;
	for (; ai; ai = n) {
		n = ai->ai_next;
		free(ai);
	}
}

const char *gai_strerror(int e)
{
	switch (e) {
	case EAI_NONAME: return "name or service not known";
	case EAI_AGAIN: return "temporary failure in name resolution";
	case EAI_FAIL: return "name server failure";
	case EAI_FAMILY: return "address family not supported";
	case EAI_SOCKTYPE: return "socket type not supported";
	case EAI_SERVICE: return "unknown service";
	case EAI_MEMORY: return "out of memory";
	case EAI_SYSTEM: return strerror(errno);
	}
	return "bad flags";
}

int getnameinfo(const struct sockaddr *sa, socklen_t len, char *host, socklen_t hl, char *srv, socklen_t sl, int flags)
{
	const struct sockaddr_in *s = (const struct sockaddr_in *)sa;
	struct servent *sv;
	char b[8];
	if (len < 8 || s->sin_family != AF_INET)
		return EAI_FAMILY;
	if (host && hl) {
		if (flags & NI_NAMEREQD)
			return EAI_NONAME;	/* no reverse lookups */
		if (!inet_ntop(AF_INET, &s->sin_addr, host, hl))
			return EAI_SYSTEM;
	}
	if (srv && sl) {
		if (!(flags & NI_NUMERICSERV) && (sv = getservbyport(s->sin_port, 0)))
			strncpy(srv, sv->s_name, sl - 1);
		else {
			sprintf(b, "%u", ntohs(s->sin_port));
			strncpy(srv, b, sl - 1);
		}
		srv[sl - 1] = 0;
	}
	return 0;
}

/* ---- the interface ---- */

static int ifreq(int op, struct ifinfo *f)
{
	union { struct sockreq q; struct ifinfo f; } u;
	int s, r, e;
	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
		return -1;
	u.q.op = op;
	if (op == Q_IFSET)
		memcpy(u.q.u.data, f, sizeof *f);
	r = ask(s, &u.q, QHEAD + (op == Q_IFSET ? sizeof *f : 0), sizeof *f);
	e = errno;
	close(s);
	errno = e;
	if (r >= 0 && op == Q_IFGET)
		memcpy(f, &u.f, sizeof *f);
	return r < 0 ? -1 : 0;
}
int ifget(struct ifinfo *f) { return ifreq(Q_IFGET, f); }
int ifset(const struct ifinfo *f) { return ifreq(Q_IFSET, (struct ifinfo *)f); }

static void ifaddr(struct sockaddr *sa, const unsigned char *a)
{
	struct sockaddr_in *in = (struct sockaddr_in *)sa;
	memset(in, 0, sizeof *in);
	in->sin_family = AF_INET;
	memcpy(&in->sin_addr, a, 4);
}

/* The ioctls of <net/if.h> that read the one interface, eth0. */
static int ifioctl(unsigned long req, struct ifreq *r)
{
	struct ifinfo f;
	unsigned char bc[4];
	int i;
	if (strcmp(r->ifr_name, "eth0")) {
		errno = ENXIO;
		return -1;
	}
	if (ifget(&f) < 0)
		return -1;
	switch (req) {
	case SIOCGIFFLAGS:
		r->ifr_flags = IFF_BROADCAST | (f.flags & IF_UP ? IFF_UP | IFF_RUNNING : 0);
		return 0;
	case SIOCGIFADDR:
		ifaddr(&r->ifr_addr, f.addr);
		return 0;
	case SIOCGIFNETMASK:
		ifaddr(&r->ifr_netmask, f.mask);
		return 0;
	case SIOCGIFBRDADDR:
		for (i = 0; i < 4; i++)
			bc[i] = f.addr[i] | ~f.mask[i];
		ifaddr(&r->ifr_broadaddr, bc);
		return 0;
	case SIOCGIFHWADDR:
		memset(&r->ifr_hwaddr, 0, sizeof r->ifr_hwaddr);
		r->ifr_hwaddr.sa_family = 1;		/* ARPHRD_ETHER */
		memcpy(r->ifr_hwaddr.sa_data, f.mac, 6);
		return 0;
	case SIOCGIFMTU:
		r->ifr_mtu = 1500;
		return 0;
	}
	errno = EINVAL;
	return -1;
}

int ioctl(int fd, unsigned long req, ...)
{
	va_list ap;
	int *p, fl, r;
	va_start(ap, req);
	p = va_arg(ap, int *);
	va_end(ap);
	if (req == FIONBIO) {
		if ((fl = fcntl(fd, F_GETFL)) < 0)
			return -1;
		return fcntl(fd, F_SETFL, *p ? fl | O_NONBLOCK : fl & ~O_NONBLOCK);
	}
	if (req == FIONREAD) {
		if ((r = sock(SOCK_NREAD, fd)) < 0)
			return -1;
		*p = r;
		return 0;
	}
	if ((req & ~0xffUL) == 0x8900)
		return ifioctl(req, (struct ifreq *)p);
	errno = ENOTTY;
	return -1;
}
