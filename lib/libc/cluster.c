/* The cluster, for programs: /etc/cluster, the member table clusterd keeps,
 * and rexec().  The protocol of the programs run is in cmd/clusterd.c.
 *
 * Asking a machine to run a program (TCP, port xport):
 *	server	"PX1" nonce[8]
 *	client	len[2] body[len] tag[16]	body: uid[2] argc[1] argv, each ended by a 0
 *		tag = HMAC-SHA-256 (key, nonce body), the first 16 bytes
 *	server	status[1]: 0 it runs; or CX_* why not
 *	then frames both ways: type[1] n[1] data[n]
 *		client: 'i' standard input, 'e' end of it
 *		server: 'o' output, 'r' errors, 'x' the exit status (one byte), and 'h' with
 *		nothing every CL_BEAT seconds, so a machine that has died is noticed */
#include <libc.h>
#include <poll.h>
#include <strings.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <cluster.h>

static struct clconf conf;
static int ready;

/* ---- /etc/cluster ---- */

int cl_conf(struct clconf *c)
{
	char l[96], *w, *v, *e;
	FILE *f;
	int custom = 0;
	memset(c, 0, sizeof *c);
	strcpy(c->name, "pdp11");
	c->port = CL_PORT;
	c->xport = CL_XPORT;
	strcpy(c->allow[0], "/bin/");
	c->nallow = 1;
	if (!(f = fopen(CL_FILE, "r")))
		return -1;
	while (fgets(l, sizeof l, f)) {
		w = l + strspn(l, " \t");
		if (*w == '#' || *w == '\n' || !*w)
			continue;
		v = w + strcspn(w, " \t\n");
		if (*v)
			*v++ = 0;
		v += strspn(v, " \t");
		if ((e = strchr(v, '\n')))
			*e = 0;
		if (!strcmp(w, "name") && *v)
			strncpy(c->name, v, sizeof c->name - 1);
		else if (!strcmp(w, "key") && *v) {
			strncpy(c->key, v, sizeof c->key);
			c->keylen = strlen(v) > sizeof c->key ? sizeof c->key : strlen(v);
		} else if (!strcmp(w, "port") && atoi(v) > 0)
			c->port = atoi(v);
		else if (!strcmp(w, "xport") && atoi(v) > 0)
			c->xport = atoi(v);
		else if (!strcmp(w, "root"))
			c->root = *v == 'y';
		else if (!strcmp(w, "allow") && *v && strlen(v) < sizeof c->allow[0] && c->nallow < CL_NALLOW) {
			if (!custom)
				c->nallow = 0;		/* the first allow replaces the default */
			custom = 1;
			strcpy(c->allow[c->nallow++], v);
		}
	}
	fclose(f);
	return 0;
}

/* HMAC-SHA-256 (the key is at most 32 bytes, under a block), 16 bytes of it. */
void cl_hmac(u8 *tag, const char *key, u16 klen, const u8 *m, u16 n)
{
	static u8 b[64 + 600];
	u8 in[32], k[64];
	int i;
	if (n > 600)
		n = 600;
	memset(k, 0, 64);
	memcpy(k, key, klen > 32 ? 32 : klen);
	for (i = 0; i < 64; i++)
		b[i] = k[i] ^ 0x36;
	memcpy(b + 64, m, n);
	sha256(in, b, 64 + n);
	for (i = 0; i < 64; i++)
		b[i] = k[i] ^ 0x5c;
	memcpy(b + 64, in, 32);
	sha256(in, b, 64 + 32);
	memcpy(tag, in, 16);
}

int cl_init(void)
{
	if (!ready) {
		cl_conf(&conf);
		ready = 1;
	}
	if (geteuid() != getuid()) {		/* set-user-ID root: the key is read, now be the caller */
		unsigned g = getgid();
		setgid(g);
		setuid(getuid());
	}
	return conf.keylen ? 0 : -1;
}

/* ---- the table ---- */

/* The next word of a line, or 0. */
static char *word(char **p)
{
	char *s = *p + strspn(*p, " \t"), *e;
	if (!*s || *s == '\n')
		return 0;
	e = s + strcspn(s, " \t\n");
	*p = *e ? e + 1 : e;
	*e = 0;
	return s;
}

int cl_members(struct clmember *t, int max)
{
	char l[100], *p, *w;
	struct clmember *m;
	struct timespec ts;
	FILE *f;
	int n = 0, a, b, c, d;
	long now, last;
	if (!(f = fopen(CL_TABLE, "r")))
		return -1;
	clockget(CLOCK_MONOTONIC, &ts);
	now = ts.tv_sec;
	/* ip name state up freekb procs nproc xport exec last */
	while (n < max && fgets(l, sizeof l, f)) {
		p = l;
		if (!(w = word(&p)) || sscanf(w, "%d.%d.%d.%d", &a, &b, &c, &d) != 4)
			continue;
		m = &t[n];
		memset(m, 0, sizeof *m);
		m->ip[0] = a, m->ip[1] = b, m->ip[2] = c, m->ip[3] = d;
		if (!(w = word(&p)))
			continue;
		strncpy(m->name, w, sizeof m->name - 1);
		if (!(w = word(&p)))
			continue;
		m->state = !strcmp(w, "self") ? CL_SELF : !strcmp(w, "up") ? CL_UP : CL_DEAD;
		m->up = (w = word(&p)) ? strtoul(w, 0, 10) : 0;
		m->freekb = (w = word(&p)) ? atoi(w) : 0;
		m->procs = (w = word(&p)) ? atoi(w) : 0;
		m->nproc = (w = word(&p)) ? atoi(w) : 0;
		m->xport = (w = word(&p)) ? atoi(w) : 0;
		m->exec = (w = word(&p)) ? atoi(w) : 0;
		last = (w = word(&p)) ? atol(w) : now;
		last = now - last;
		m->age = last < 0 ? 0 : last > 65000L ? 65000 : (u16)last;
		/* a table nobody has written for a while: the daemon is gone */
		if (m->state == CL_UP && m->age > CL_DOWN)
			m->state = CL_DEAD;
		n++;
	}
	fclose(f);
	return n;
}

struct clmember *cl_find(struct clmember *t, int n, const char *name)
{
	int i;
	for (i = 0; i < n; i++)
		if (!strcasecmp(t[i].name, name))
			return &t[i];
	return 0;
}

struct clmember *cl_pick(struct clmember *t, int n, int remote)
{
	struct clmember *best = 0;
	int i;
	for (i = 0; i < n; i++) {
		if (t[i].state == CL_DEAD || !t[i].exec || t[i].nproc < t[i].procs + 3)
			continue;
		if (remote && t[i].state == CL_SELF)
			continue;
		if (!best || t[i].freekb > best->freekb)
			best = &t[i];
	}
	return best;
}

/* ---- rexec ---- */

static int readn(int s, u8 *b, int n)
{
	int k, got = 0;
	while (got < n) {
		if ((k = read(s, b + got, n - got)) <= 0)
			return -1;
		got += k;
	}
	return got;
}

static int writen(int s, const u8 *b, int n)
{
	int k;
	while (n > 0) {
		if ((k = write(s, b, n)) <= 0)
			return -1;
		b += k, n -= k;
	}
	return 0;
}

/* A connection to ip:port, or -1: five seconds to answer. */
static int dial(const u8 *ip, u16 port)
{
	struct sockaddr_in sin;
	struct pollfd p;
	int s, e = 0;
	socklen_t el = sizeof e;
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0)
		return -1;
	fcntl(s, F_SETFL, O_NONBLOCK);
	memset(&sin, 0, sizeof sin);
	sin.sin_family = AF_INET;
	memcpy(&sin.sin_addr, ip, 4);
	sin.sin_port = htons(port);
	if (connect(s, (struct sockaddr *)&sin, sizeof sin) < 0 && errno != EINPROGRESS)
		goto bad;
	p.fd = s;
	p.events = POLLOUT;
	if (poll(&p, 1, 5000) <= 0) {
		errno = ETIMEDOUT;
		goto bad;
	}
	getsockopt(s, SOL_SOCKET, SO_ERROR, &e, &el);
	if (e) {
		errno = e;
		goto bad;
	}
	fcntl(s, F_SETFL, 0);
	return s;
bad:
	e = errno;
	close(s);
	errno = e;
	return -1;
}

static long now(void)
{
	struct timespec t;
	clockget(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

/* The relay: what comes in goes on, and the output comes back.  This is the
 * process whose exit status is the program's. */
static void relay(int s, int in, int out, int err)
{
	u8 rb[300], ib[200], f[2 + 200];
	struct pollfd p[2];
	int rn = 0, n, k, i, fd;
	long heard = now();
	for (;;) {
		p[0].fd = s;
		p[0].events = POLLIN;
		p[1].fd = in;			/* -1: poll leaves it be */
		p[1].events = POLLIN;
		if (poll(p, 2, 5000) < 0 && errno != EINTR)
			_exit(255);
		if (now() - heard > 4 * CL_BEAT)		/* the server says it is there every CL_BEAT */
			_exit(255);
		if (p[1].revents & (POLLIN | POLLHUP | POLLERR)) {
			n = read(in, ib, sizeof ib);
			f[0] = n > 0 ? 'i' : 'e';
			f[1] = n > 0 ? n : 0;
			if (n > 0)
				memcpy(f + 2, ib, n);
			if (writen(s, f, 2 + (n > 0 ? n : 0)) < 0)
				_exit(255);
			if (n <= 0)
				in = -1;
		}
		if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) {
			if ((n = read(s, rb + rn, sizeof rb - rn)) <= 0)
				_exit(255);		/* the machine or the net is gone */
			rn += n;
			heard = now();
		}
		for (i = 0; rn - i >= 2 && rn - i >= 2 + rb[i + 1]; i += 2 + k) {
			k = rb[i + 1];
			if (rb[i] == 'x')
				_exit(k ? rb[i + 2] : 0);
			fd = rb[i] == 'o' ? out : rb[i] == 'r' ? err : -1;
			if (fd >= 0 && writen(fd, rb + i + 2, k) < 0) {	/* nobody reads it: drop it */
				if (rb[i] == 'o')
					out = -1;
				else
					err = -1;
			}
		}
		if (i) {
			rn -= i;
			memmove(rb, rb + i, rn);
		}
	}
}

int rexec(const char *node, char *const argv[], int in, int out, int err)
{
	static const u8 loop[4] = { 127, 0, 0, 1 };
	struct clmember t[CL_MAX], *m = 0;
	u8 body[520], nonce[8 + 520], ip[4], st;
	struct in_addr a;
	u16 port;
	int s, n, i, len, pid;
	struct timespec ts;

	if (cl_init() < 0) {
		errno = EACCES;			/* no key to speak with */
		return -1;
	}
	if (!argv || !argv[0] || argv[0][0] != '/') {
		errno = EINVAL;
		return -1;
	}
	port = conf.xport;
	n = cl_members(t, CL_MAX);
	if (!node || !strcmp(node, "any") || !strcmp(node, "other")) {
		if (n < 0 || !(m = cl_pick(t, n, node && node[0] == 'o'))) {
			errno = n < 0 ? ENETDOWN : ENOENT;
			return -1;
		}
	} else if (!strcmp(node, "self") || !strcmp(node, "localhost"))
		memcpy(ip, loop, 4);
	else if (n > 0 && (m = cl_find(t, n, node)))
		;
	else if (inet_aton(node, &a))
		memcpy(ip, &a, 4);
	else {
		errno = ENOENT;
		return -1;
	}
	if (m) {
		if (m->state == CL_DEAD) {
			errno = EHOSTUNREACH;
			return -1;
		}
		memcpy(ip, m->state == CL_SELF ? loop : m->ip, 4);
		if (m->xport)
			port = m->xport;
	}
	if ((s = dial(ip, port)) < 0)
		return -1;
	if (readn(s, nonce, 3 + 8) < 0 || memcmp(nonce, "PX1", 3)) {
		close(s);
		errno = ECONNRESET;
		return -1;
	}
	memmove(nonce, nonce + 3, 8);
	len = 0;
	body[len++] = getuid() >> 8;
	body[len++] = getuid();
	body[len++] = 0;
	for (i = 0; argv[i]; i++) {
		n = strlen(argv[i]) + 1;
		if (len + n > 500 || i >= 255) {
			close(s);
			errno = E2BIG;
			return -1;
		}
		memcpy(body + len, argv[i], n);
		len += n;
	}
	body[2] = i;
	memcpy(nonce + 8, body, len);
	{
		u8 msg[2 + 520 + 16];
		msg[0] = len >> 8;
		msg[1] = len;
		memcpy(msg + 2, body, len);
		cl_hmac(msg + 2 + len, conf.key, conf.keylen, nonce, 8 + len);
		if (writen(s, msg, 2 + len + 16) < 0 || readn(s, &st, 1) < 0) {
			close(s);
			errno = ECONNRESET;
			return -1;
		}
	}
	if (st) {
		close(s);
		errno = st == 1 ? EACCES : st == 2 ? EPERM : st == 3 ? ENOENT : EAGAIN;
		return -1;
	}
	clockget(CLOCK_MONOTONIC, &ts);
	if ((pid = fork()) < 0) {
		close(s);
		return -1;
	}
	if (pid == 0) {
		signal(SIGPIPE, SIG_IGN);
		relay(s, in, out, err);
	}
	close(s);
	return pid;
}
