/* clusterd: the machines on the network that belong together.
 *
 * Every few seconds it broadcasts a beacon (UDP, CL_PORT) with this
 * machine's name and what is free on it, and listens for the others'.  Who
 * is there it keeps in /tmp/cluster, for cluster(1), and for rexec(), crun(1)
 * and cpar(1), which start programs on one of them.  Those it serves on
 * TCP CL_XPORT, for whoever knows the key: see lib/libc/cluster.c for what
 * is said, and cluster(5) for /etc/cluster.
 *
 * clusterd [-f]: -f stays in the foreground, and says who comes and goes.
 * Start it in /etc/rc after netd. */
#include <libc.h>
#include <poll.h>
#include <strings.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/sockreq.h>
#include <cluster.h>

#define BLEN 62			/* a beacon: see beacon() */
#define MAXKIDS 4		/* programs run for others at once */

static struct clconf conf;
static int fg, ud = -1, ls = -1, kids;
static char myname[16];

struct peer {
	u8 used, ip[4], exec, said;
	char name[16];
	u32 up;
	u16 freekb, procs, nproc, xport;
	long last;
} peer[CL_MAX - 1];

static long now(void)
{
	struct timespec t;
	clockget(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

static void be16(u8 *p, u16 v) { p[0] = v >> 8; p[1] = v; }
static u16 g16(const u8 *p) { return p[0] << 8 | p[1]; }
static void be32(u8 *p, u32 v) { be16(p, v >> 16); be16(p + 2, v); }
static u32 g32(const u8 *p) { return (u32)g16(p) << 16 | g16(p + 2); }

/* ---- the beacon ----
 *	0 "PCL1"  4 flags (1: it runs programs)  5 0  6 xport  8 uptime  12 free KB
 *	14 processes  16 of  18 cluster name[12]  30 host name[16]  46 tag[16] */

static int beacon(u8 *b, long up)
{
	struct minfo k;
	memset(b, 0, BLEN);
	memcpy(b, "PCL1", 4);
	b[4] = conf.keylen ? 1 : 0;
	be16(b + 6, conf.xport);
	be32(b + 8, up);
	if (getmem(&k) == 0) {
		be16(b + 12, k.free);
		be16(b + 14, k.procs);
		be16(b + 16, k.nproc);
	}
	strncpy((char *)b + 18, conf.name, 12);
	strncpy((char *)b + 30, myname, 16);
	if (conf.keylen)
		cl_hmac(b + 46, conf.key, conf.keylen, b, 46);
	return BLEN;
}

static void tell(struct peer *p, const char *what)
{
	if (fg)
		dprintf(2, "clusterd: %s (%d.%d.%d.%d) %s\n", p->name, p->ip[0], p->ip[1], p->ip[2], p->ip[3], what);
}

static void heard(const u8 *b, const u8 *ip, long t)
{
	struct peer *p = 0, *free_ = 0;
	u8 tag[16];
	int i;
	if (memcmp(b, "PCL1", 4) || strncmp((char *)b + 18, conf.name, 12))
		return;
	if ((b[4] & 1) != (conf.keylen ? 1 : 0))
		return;
	if (conf.keylen) {
		cl_hmac(tag, conf.key, conf.keylen, b, 46);
		if (memcmp(tag, b + 46, 16))
			return;			/* not one of ours */
	}
	for (i = 0; i < CL_MAX - 1; i++) {
		if (peer[i].used && !memcmp(peer[i].ip, ip, 4))
			p = &peer[i];
		else if (!peer[i].used && !free_)
			free_ = &peer[i];
	}
	if (!p) {
		if (!(p = free_))
			return;			/* no room */
		memset(p, 0, sizeof *p);
		p->used = 1;
		memcpy(p->ip, ip, 4);
	}
	p->last = t;
	p->exec = b[4] & 1;
	p->xport = g16(b + 6);
	p->up = g32(b + 8);
	p->freekb = g16(b + 12);
	p->procs = g16(b + 14);
	p->nproc = g16(b + 16);
	memcpy(p->name, b + 30, 15);
	p->name[15] = 0;
	if (!p->said) {
		p->said = 1;
		tell(p, "is up");
	}
}

/* Who is there, to /tmp/cluster: this machine first. */
static void write_table(const struct ifinfo *f, long t)
{
	FILE *o;
	struct minfo k;
	struct peer *p;
	char nm[16];
	int i;
	if (!(o = fopen(CL_TABLE ".new", "w")))
		return;
	memset(&k, 0, sizeof k);
	getmem(&k);
	strcpy(nm, myname);
	for (i = 0; nm[i]; i++)
		if (nm[i] == ' ')
			nm[i] = '_';
	fprintf(o, "%d.%d.%d.%d %s self %ld %u %u %u %u %d %ld\n", f->addr[0], f->addr[1], f->addr[2], f->addr[3],
		nm, t, k.free, k.procs, k.nproc, conf.xport, conf.keylen ? 1 : 0, t);
	for (p = peer; p < peer + CL_MAX - 1; p++) {
		if (!p->used)
			continue;
		fprintf(o, "%d.%d.%d.%d %s %s %ld %u %u %u %u %d %ld\n", p->ip[0], p->ip[1], p->ip[2], p->ip[3],
			p->name, t - p->last > CL_DOWN ? "down" : "up", p->up + (t - p->last), p->freekb, p->procs,
			p->nproc, p->xport, p->exec, p->last);
	}
	fclose(o);
	chmod(CL_TABLE ".new", 0644);
	rename(CL_TABLE ".new", CL_TABLE);
}

/* ---- programs run for the others ---- */

static int readn(int s, u8 *b, int n)
{
	int k, got = 0;
	while (got < n) {
		if ((k = read(s, b + got, n - got)) <= 0)
			return -1;
		got += k;
	}
	return 0;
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

static void status(int s, int st)
{
	u8 c = st;
	write(s, &c, 1);
}

static int allowed(const char *path)
{
	int i;
	if (strstr(path, ".."))
		return 0;
	for (i = 0; i < conf.nallow; i++)
		if (!strncmp(path, conf.allow[i], strlen(conf.allow[i])))
			return 1;
	return 0;
}

/* The caller of the program, and the program: the process that was forked for them. */
static void session(int s)
{
	static u16 ctr;
	u8 hdr[3 + 8], lenb[2], body[520], msg[8 + 520], tag[16], want[16], dg[32];
	u8 fr[2 + 200], ib[256], rb[300];
	char *av[32];
	struct pollfd p[4];
	struct passwd pw;
	struct timespec ts;
	int len, argc, i, uid, pid, st, k, n, rn = 0, inn = 0;
	int pin[2], pout[2], perr[2], o = 1, e = 1, w;
	long beat = 0, t;
	char *a;

	signal(SIGPIPE, SIG_IGN);
	alarm(20);			/* the sign-in is quick or nothing */
	clockget(CLOCK_MONOTONIC, &ts);
	memcpy(hdr, "PX1", 3);
	ts.tv_sec += getpid() + ++ctr;		/* a nonce: nothing the same twice, and the key stays out of it */
	sha256(dg, (u8 *)&ts, sizeof ts);
	memcpy(hdr + 3, dg, 8);
	if (writen(s, hdr, 11) < 0 || readn(s, lenb, 2) < 0)
		_exit(1);
	len = g16(lenb);
	if (len < 4 || len > 500 || readn(s, body, len) < 0 || readn(s, tag, 16) < 0)
		_exit(1);
	memcpy(msg, hdr + 3, 8);
	memcpy(msg + 8, body, len);
	cl_hmac(want, conf.key, conf.keylen, msg, 8 + len);
	if (memcmp(want, tag, 16)) {
		sleep(1);
		status(s, 1);
		_exit(1);
	}
	uid = g16(body);
	argc = body[2];
	if (argc < 1 || argc > 31)
		_exit(1);
	for (a = (char *)body + 3, i = 0; i < argc; i++) {
		if (a >= (char *)body + len)
			_exit(1);
		av[i] = a;
		a += strlen(a) + 1;
	}
	av[argc] = 0;
	if (a != (char *)body + len || !allowed(av[0]) || (!uid && !conf.root)) {
		status(s, 2);
		_exit(1);
	}
	if (!getpwuid(uid, &pw) || access(av[0], X_OK) < 0) {
		status(s, 3);
		_exit(1);
	}
	if (pipe(pin) < 0 || pipe(pout) < 0 || pipe(perr) < 0 || (pid = fork()) < 0) {
		status(s, 4);
		_exit(1);
	}
	if (pid == 0) {
		setsid();
		dup2(pin[0], 0);
		dup2(pout[1], 1);
		dup2(perr[1], 2);
		for (i = 3; i < 20; i++)
			close(i);
		signal(SIGPIPE, SIG_DFL);
		alarm(0);
		if (setgid(pw.gid) < 0 || setuid(pw.uid) < 0)
			_exit(126);
		if (chdir(pw.home) < 0)
			chdir("/");
		setenv("PATH", "/bin", 1);
		setenv("HOME", pw.home, 1);
		setenv("USER", pw.name, 1);
		execv(av[0], av);
		_exit(127);
	}
	alarm(0);
	close(pin[0]);
	close(pout[1]);
	close(perr[1]);
	status(s, 0);
	fcntl(pin[1], F_SETFL, O_NONBLOCK);
	/* frames in: 'i' data, 'e' the end of it.  Frames out: 'o', 'r', and at the end 'x'. */
	while (o || e) {
		i = 0;				/* the frames that have come, while the last data is gone */
		while (!inn && rn - i >= 2 && rn - i >= 2 + rb[i + 1]) {
			k = rb[i + 1];
			if (rb[i] == 'i' && k) {
				memcpy(ib, rb + i + 2, k);
				inn = k;
			} else if (rb[i] == 'e' && pin[1] >= 0) {
				close(pin[1]);
				pin[1] = -1;
			}
			i += 2 + k;
		}
		if (i) {
			rn -= i;
			memmove(rb, rb + i, rn);
		}
		if (inn && pin[1] < 0)
			inn = 0;
		if (inn && (w = write(pin[1], ib, inn)) != 0) {
			if (w > 0) {
				memmove(ib, ib + w, inn - w);
				inn -= w;
			} else if (errno != EAGAIN) {		/* it does not read: no more of that */
				inn = 0;
				close(pin[1]);
				pin[1] = -1;
			}
		}
		p[0].fd = s;
		p[0].events = inn || rn >= (int)sizeof rb ? 0 : POLLIN;
		p[1].fd = o ? pout[0] : -1;
		p[1].events = POLLIN;
		p[2].fd = e ? perr[0] : -1;
		p[2].events = POLLIN;
		p[3].fd = inn ? pin[1] : -1;
		p[3].events = POLLOUT;
		if (poll(p, 4, 5000) < 0 && errno != EINTR)
			break;
		if ((t = now()) - beat >= CL_BEAT) {	/* "still here": the caller gives up on us after 20 s without a word */
			fr[0] = 'h', fr[1] = 0;
			if (writen(s, fr, 2) < 0)
				goto lost;
			beat = t;
		}
		if (p[0].revents & (POLLIN | POLLHUP | POLLERR) && p[0].events) {
			if ((n = read(s, rb + rn, sizeof rb - rn)) <= 0)
				goto lost;
			rn += n;
		}
		if (o && p[1].revents & (POLLIN | POLLHUP)) {
			if ((n = read(pout[0], fr + 2, 200)) <= 0)
				o = 0;
			else if (fr[0] = 'o', fr[1] = n, writen(s, fr, 2 + n) < 0)
				goto lost;
		}
		if (e && p[2].revents & (POLLIN | POLLHUP)) {
			if ((n = read(perr[0], fr + 2, 200)) <= 0)
				e = 0;
			else if (fr[0] = 'r', fr[1] = n, writen(s, fr, 2 + n) < 0)
				goto lost;
		}
	}
	waitpid(pid, &st, 0);
	fr[0] = 'x';
	fr[1] = 1;
	fr[2] = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
	writen(s, fr, 3);
	_exit(0);
lost:					/* the caller is gone: so is the program */
	kill(pid, SIGHUP);
	kill(pid, SIGKILL);
	waitpid(pid, &st, 0);
	_exit(1);
}

static void serve(void)
{
	struct sockaddr_in sin;
	socklen_t sl = sizeof sin;
	int s, pid;
	if ((s = accept(ls, (struct sockaddr *)&sin, &sl)) < 0)
		return;
	if (kids >= MAXKIDS) {
		status(s, 4);
		close(s);
		return;
	}
	if ((pid = fork()) == 0) {
		close(ls);
		close(ud);
		session(s);
		_exit(0);
	}
	close(s);
	if (pid > 0)
		kids++;
}

static void reap(void)
{
	int st;
	while (kids > 0 && waitnb(&st) > 0)
		kids--;
}

static int udpsock(void)
{
	struct sockaddr_in sin;
	int s, one = 1;
	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0)
		return -1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
	memset(&sin, 0, sizeof sin);
	sin.sin_family = AF_INET;
	sin.sin_port = htons(conf.port);
	if (bind(s, (struct sockaddr *)&sin, sizeof sin) < 0) {
		close(s);
		return -1;
	}
	return s;
}

static int tcpsock(void)
{
	struct sockaddr_in sin;
	int s, one = 1;
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0)
		return -1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	memset(&sin, 0, sizeof sin);
	sin.sin_family = AF_INET;
	sin.sin_port = htons(conf.xport);
	if (bind(s, (struct sockaddr *)&sin, sizeof sin) < 0 || listen(s, 2) < 0) {
		close(s);
		return -1;
	}
	return s;
}

int main(int argc, char **argv)
{
	struct sockaddr_in to, from;
	struct pollfd p[2];
	struct ifinfo f;
	socklen_t fl;
	u8 b[BLEN + 8], bc[4];
	long next = 0, t;
	int i, n, pid;

	if (argc > 1 && !strcmp(argv[1], "-f"))
		fg = 1;
	else if (argc > 1) {
		dprintf(2, "usage: clusterd [-f]\n");
		return 2;
	}
	cl_conf(&conf);
	gethostname(myname, sizeof myname);
	if ((ud = udpsock()) < 0) {
		perror("clusterd");
		return 1;
	}
	if (conf.keylen && (ls = tcpsock()) < 0) {
		perror("clusterd: exec port");
		return 1;
	}
	if (!fg) {
		if ((pid = fork()) != 0)
			return pid < 0;
		setsid();
		close(0);
		open("/dev/null", O_RDWR);
		dup2(0, 1);
		dup2(0, 2);
	}
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	for (;;) {
		p[0].fd = ud;
		p[0].events = POLLIN;
		p[1].fd = ls;			/* -1 without a key: no programs are run */
		p[1].events = POLLIN;
		poll(p, 2, 1000);
		reap();
		t = now();
		if (p[0].revents & POLLIN) {
			fl = sizeof from;
			n = recvfrom(ud, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
			if (n == BLEN && ifget(&f) == 0 && memcmp(&from.sin_addr, f.addr, 4))
				heard(b, (u8 *)&from.sin_addr, t);
		}
		if (ls >= 0 && p[1].revents & POLLIN)
			serve();
		if (t < next)
			continue;
		next = t + CL_BEAT;
		if (ifget(&f) < 0 || !(f.flags & IF_UP) || !(f.addr[0] | f.addr[1] | f.addr[2] | f.addr[3]))
			continue;		/* no address yet */
		for (i = 0; i < 4; i++)
			bc[i] = f.addr[i] | ~f.mask[i];
		memset(&to, 0, sizeof to);
		to.sin_family = AF_INET;
		memcpy(&to.sin_addr, bc, 4);
		to.sin_port = htons(conf.port);
		n = beacon(b, t);
		sendto(ud, b, n, 0, (struct sockaddr *)&to, sizeof to);
		for (i = 0; i < CL_MAX - 1; i++) {
			if (!peer[i].used)
				continue;
			if (t - peer[i].last > CL_GONE) {
				tell(&peer[i], "is gone");
				peer[i].used = 0;
			} else if (t - peer[i].last > CL_DOWN && peer[i].said) {
				peer[i].said = 0;
				tell(&peer[i], "is down");
			}
		}
		write_table(&f, t);
	}
}
