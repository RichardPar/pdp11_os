/* DECnet names and connections, after Linux's libdnet.  Node names come
 * from /etc/decnet (this node: "63.152 PDPOS") and /etc/dnnodes (one
 * "area.node NAME" a line). */
#include <libc.h>
#include <ctype.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/dnreq.h>
#include <netdnet/dn.h>
#include <poll.h>

static struct dn_naddr na;
static char nname[8];
static struct nodeent ne;
static int lastreason;

/* "63.152", or a number as 29848: the address, or 0. */
static u16 numeric(const char *s)
{
	char *e;
	unsigned long a = strtoul(s, &e, 10), n;
	if (e == s)
		return 0;
	if (*e == '.') {
		n = strtoul(e + 1, &e, 10);
		if (*e || !a || a > 63 || !n || n > 1023)
			return 0;
		return a << 10 | n;
	}
	return *e || a > 65535UL ? 0 : a;
}

/* Look through the files: by name, or by address if name is 0. */
static int lookup(const char *name, u16 addr)
{
	/* dnauto: this node, when /etc/decnet says AUTO */
	static const char *const files[] = { "/etc/decnet", "/etc/dnauto", "/etc/dnnodes" };
	char l[64], *n, *e;
	int f, i, k;
	u16 a;
	for (i = 0; i < 3; i++) {
		if ((f = open(files[i], O_RDONLY)) < 0)
			continue;
		while (fdgetline(f, l, sizeof l) >= 0) {
			for (n = l; *n && *n != ' ' && *n != '\t'; n++)
				;
			if (l[0] == '#' || !*n)
				continue;
			*n++ = 0;
			if (!(a = numeric(l)))
				continue;
			while (*n == ' ' || *n == '\t')
				n++;
			for (e = n; *e && *e != ' ' && *e != '\t' && *e != '#'; e++)
				;
			*e = 0;
			if (!*n || strlen(n) > 6)
				continue;
			if (name ? !strcasecmp(n, name) : a == addr) {
				for (k = 0; n[k]; k++)
					nname[k] = toupper((unsigned char)n[k]);
				nname[k] = 0;
				close(f);
				return a;
			}
		}
		close(f);
	}
	return 0;
}

/* A name the files do not have: ask the designated router's network
 * management listener (object 19) to read that node.  The address, or 0 if
 * DECnet is not running, there is no router, or it does not know the name. */
static u16 askrouter(const char *name)
{
	struct dninfo d;
	struct optdata_dn od;
	struct sockaddr_dn sa;
	struct pollfd p;
	u8 q[3 + 6], r[128];
	int s, n, i, k, letters = 0;
	u16 v = 0;

	/* A node name, copied in upper case to the request.  No calls in this
	 * loop: gcc 14 -mlra lost the string pointer across them. */
	for (k = 0; name[k]; k++) {
		u8 c = name[k];
		if (k == 6)
			return 0;
		if (c >= 'a' && c <= 'z')
			c -= 'a' - 'A';
		if (c >= 'A' && c <= 'Z')
			letters = 1;
		else if (c < '0' || c > '9')
			return 0;
		q[3 + k] = c;
	}
	if (!letters || dnet_info(&d) < 0 || !d.router)
		return 0;
	if ((s = socket(AF_DECnet, SOCK_SEQPACKET, DNPROTO_NSP)) < 0)
		return 0;
	memset(&od, 0, sizeof od);
	od.opt_optl = 3;
	od.opt_data[0] = 4;		/* NICE version: cppdecnet insists */
	setsockopt(s, SOL_DECNET, DSO_CONDATA, &od, sizeof od);
	memset(&sa, 0, sizeof sa);
	sa.sdn_family = AF_DECnet;
	sa.sdn_objnum = 19;
	sa.sdn_add.a_len = 2;
	sa.sdn_add.a_addr[0] = d.router;
	sa.sdn_add.a_addr[1] = d.router >> 8;
	q[0] = 20;			/* read information */
	q[1] = 0;			/* summary, of a node */
	q[2] = k;			/* by name */
	p.fd = s;
	p.events = POLLIN;
	if (!connect(s, (struct sockaddr *)&sa, sizeof sa) && write(s, q, 3 + k) == 3 + k)
		while (poll(&p, 1, 5000) > 0 && (n = read(s, r, sizeof r)) >= 4) {
			if (r[0] == 2)		/* more to come */
				continue;
			i = 4 + r[3];		/* past the status and its message */
			if (r[0] != 1 || i + 3 + k > n || (r[i + 2] & 0x7f) != k ||
			    strncasecmp((char *)r + i + 3, name, k))
				break;
			v = r[i] | r[i + 1] << 8;
			if (!(v >> 10))		/* VMS leaves out its own area */
				v |= d.router & 0176000;
			memcpy(nname, q + 3, k);
			nname[k] = 0;
			break;
		}
	close(s);
	return v;
}

struct dn_naddr *dnet_addr(const char *s)
{
	u16 a = numeric(s);
	if (!a && !(a = lookup(s, 0)) && !(a = askrouter(s)))
		return 0;
	na.a_len = 2;
	na.a_addr[0] = a;
	na.a_addr[1] = a >> 8;
	return &na;
}

char *dnet_ntoa(struct dn_naddr *n)
{
	static char b[12];
	u16 a = n->a_addr[0] | n->a_addr[1] << 8;
	sprintf(b, "%u.%u", a >> 10, a & 01777);
	return b;
}

char *dnet_htoa(struct dn_naddr *n)
{
	u16 a = n->a_addr[0] | n->a_addr[1] << 8;
	return lookup(0, a) ? nname : dnet_ntoa(n);
}

static struct nodeent *entry(u16 a)
{
	na.a_len = 2;
	na.a_addr[0] = a;
	na.a_addr[1] = a >> 8;
	ne.n_name = nname;
	ne.n_addrtype = AF_DECnet;
	ne.n_length = 2;
	ne.n_addr = na.a_addr;
	return &ne;
}

struct nodeent *getnodebyname(const char *s)
{
	u16 a = lookup(s, 0);
	if (!a)
		a = askrouter(s);
	return a ? entry(a) : 0;
}

struct nodeent *getnodebyaddr(const char *addr, int len, int type)
{
	u16 a;
	if (len < 2 || type != AF_DECnet)
		return 0;
	a = (u8)addr[0] | (u8)addr[1] << 8;
	if (!lookup(0, a)) {
		struct dn_naddr t;
		t.a_addr[0] = a;
		t.a_addr[1] = a >> 8;
		strcpy(nname, dnet_ntoa(&t));
	}
	return entry(a);
}

const char *dnet_reason(int r)
{
	switch (r) {
	case DNR_NORMAL: return "no error";
	case DNR_RESOURCES: return "resource allocation failure";
	case DNR_NODENAME: return "unknown node";
	case DNR_SHUTDOWN: return "node shutting down";
	case DNR_OBJECT: return "no such object";
	case DNR_OBJNAME: return "invalid object name";
	case DNR_BUSY: return "object too busy";
	case DNR_ABORT: return "aborted by the other end";
	case DNR_NODES: return "too many connections to the node";
	case DNR_PROCS: return "too many connections to the object";
	case DNR_ACCESS: return "access control rejected";
	case DNR_SERVICES: return "link services mismatch";
	case DNR_ACCOUNT: return "invalid account";
	case DNR_TIMEOUT: return "timed out";
	case DNR_UNREACH: return "node unreachable";
	case DNR_NOLINK: return "no link";
	case DNR_COMPLETE: return "disconnect complete";
	}
	return "unknown reason";
}

int dnet_lastreason(void) { return lastreason; }

/* node, or node"user password account"; and the object, by number or name. */
int dnet_conn(char *node, char *object, int type, u8 *out, int outl, u8 *in, int *inl)
{
	struct sockaddr_dn sa;
	struct accessdata_dn acc;
	struct optdata_dn od;
	struct dn_naddr *a;
	char host[24], *q, *w[3];
	int fd, i, n;
	socklen_t len;

	lastreason = 0;
	memset(&acc, 0, sizeof acc);
	n = strcspn(node, "\":");
	if (n >= (int)sizeof host) {
		errno = EINVAL;
		return -1;
	}
	memcpy(host, node, n);
	host[n] = 0;
	if (node[n] == '"') {		/* "user password account" */
		static char b[3 * (DN_MAXACCL + 1)];
		strncpy(b, node + n + 1, sizeof b - 1);
		if ((q = strchr(b, '"')))
			*q = 0;
		for (i = 0, q = b; i < 3; i++) {
			while (*q == ' ')
				q++;
			w[i] = q;
			while (*q && *q != ' ')
				q++;
			if (*q)
				*q++ = 0;
		}
		acc.acc_userl = strlen(w[0]) < DN_MAXACCL ? strlen(w[0]) : DN_MAXACCL;
		memcpy(acc.acc_user, w[0], acc.acc_userl);
		acc.acc_passl = strlen(w[1]) < DN_MAXACCL ? strlen(w[1]) : DN_MAXACCL;
		memcpy(acc.acc_pass, w[1], acc.acc_passl);
		acc.acc_accl = strlen(w[2]) < DN_MAXACCL ? strlen(w[2]) : DN_MAXACCL;
		memcpy(acc.acc_acc, w[2], acc.acc_accl);
	}
	if (!(a = dnet_addr(host))) {
		lastreason = DNR_NODENAME;
		errno = EHOSTUNREACH;
		return -1;
	}
	memset(&sa, 0, sizeof sa);
	sa.sdn_family = AF_DECnet;
	sa.sdn_add = *a;
	if (*object == '#')
		object++;
	if (isdigit((unsigned char)*object))
		sa.sdn_objnum = atoi(object);
	else {
		if ((n = strlen(object)) > DN_MAXOBJL) {
			errno = EINVAL;
			return -1;
		}
		sa.sdn_objnamel = n;
		for (i = 0; i < n; i++)
			sa.sdn_objname[i] = toupper((unsigned char)object[i]);
	}
	if ((fd = socket(AF_DECnet, type ? type : SOCK_SEQPACKET, DNPROTO_NSP)) < 0)
		return -1;
	if (acc.acc_userl || acc.acc_passl || acc.acc_accl)
		setsockopt(fd, SOL_DECNET, DSO_CONACCESS, &acc, sizeof acc);
	if (out && outl > 0) {
		memset(&od, 0, sizeof od);
		od.opt_optl = outl < DN_MAXOPTL ? outl : DN_MAXOPTL;
		memcpy(od.opt_data, out, od.opt_optl);
		setsockopt(fd, SOL_DECNET, DSO_CONDATA, &od, sizeof od);
	}
	if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
		int e = errno;
		len = sizeof od;
		if (getsockopt(fd, SOL_DECNET, DSO_DISDATA, &od, &len) == 0)
			lastreason = od.opt_status;
		close(fd);
		errno = e;
		return -1;
	}
	if (in && inl) {
		len = sizeof od;
		*inl = 0;
		if (getsockopt(fd, SOL_DECNET, DSO_CONDATA, &od, &len) == 0) {
			*inl = od.opt_optl;
			memcpy(in, od.opt_data, od.opt_optl);
		}
	}
	return fd;
}

/* For ncp: what dnetd knows. */
/* (a reply comes back over the request) */
int dnet_info(struct dninfo *d)
{
	union { struct sockreq q; struct dninfo d; } u;
	int fd, r;
	if ((fd = socket(AF_DECnet, SOCK_SEQPACKET, 0)) < 0)
		return -1;
	u.q.op = Q_IFGET;
	if ((r = sock(SOCK_ASK, fd, &u, 8, 0, sizeof u.d)) >= 0)
		*d = u.d;
	close(fd);
	return r < 0 ? -1 : 0;
}

int dnet_nodes(struct dnnode *l, int max)
{
	union { struct sockreq q; struct dnnode b[DN_MAXNODES]; } u;
	int fd, r;
	if ((fd = socket(AF_DECnet, SOCK_SEQPACKET, 0)) < 0)
		return -1;
	u.q.op = Q_NODES;
	if ((r = sock(SOCK_ASK, fd, &u, 8, 0, sizeof u.b)) >= 0) {
		if (r > max)
			r = max;
		memcpy(l, u.b, r * sizeof l[0]);
	}
	close(fd);
	return r;
}

int dnet_links(struct dnlink *l, int max)
{
	union { struct sockreq q; struct dnlink b[4]; } u;
	struct dnlink *b = u.b;
	int fd, r, n = 0, at = 0;
	if ((fd = socket(AF_DECnet, SOCK_SEQPACKET, 0)) < 0)
		return -1;
	while (n < max) {
		u.q.op = Q_LINKS;
		u.q.a = at;
		if ((r = sock(SOCK_ASK, fd, &u, 8, 0, sizeof u.b)) <= 0)
			break;
		memcpy(l + n, b, (r < max - n ? r : max - n) * sizeof b[0]);
		n += r < max - n ? r : max - n;
		at = b[r - 1].sock + 1;
		if (r < 4)
			break;
	}
	close(fd);
	return n;
}
