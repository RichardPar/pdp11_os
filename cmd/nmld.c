/* nmld: network management listener, object 19, so that other nodes can
 * ask this one about itself in NICE: VMS's TELL PDPOS SHOW EXECUTOR and
 * SHOW KNOWN NODES, PathNoWorks's pnw-ncp, and cppdecnet's routers, which
 * ask each new neighbour its name ("node @neighbours") and so learn
 * PDPOS without being told.  Phase IV has no other way to learn a name.
 *
 *	nmld [-f]
 *
 * dnetd starts it.  It answers READ NODE (EXECUTOR, KNOWN, ACTIVE,
 * ADJACENT or SIGNIFICANT NODES, or one node by address or name) from
 * /etc/decnet (or /etc/dnauto) and /etc/dnnodes, as ncp shows them; anything else is an
 * unrecognized function.  Nothing can be changed.  -f stays in the
 * foreground. */
#include <libc.h>
#include <ctype.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/dnreq.h>
#include <netdnet/dn.h>
#include <poll.h>

#define F_READ 20
#define E_NODE 0
#define RC_OK 1
#define RC_MORE 2
#define RC_FUNC (-1)
#define RC_COMPONENT (-8)
#define RC_DONE (-128)

static int net;
static u8 out[256];
static int n;
static struct dninfo di;

static void b1(int v) { out[n++] = v; }
static void b2(unsigned v) { out[n++] = v; out[n++] = v >> 8; }
static void str(const char *s, int flag)
{
	int k = strlen(s);
	b1(k | flag);
	memcpy(out + n, s, k);
	n += k;
}

static void send1(void)
{
	write(net, out, n);
	n = 0;
}

static void status(int rc)
{
	b1(rc);
	b2(0xffff);			/* no detail */
	b1(0);				/* no message */
}

/* One node's reply; the executor's carries its state, identification and
 * links. */
static void node(u16 a, const char *name)
{
	int ex = a == di.addr;
	status(RC_OK);
	b2(a);
	str(name, ex ? 0x80 : 0);
	if (ex) {
		b2(0);			/* STATE */
		b1(0x81);		/* C-1 */
		b1(0);			/* on */
		b2(100);		/* IDENTIFICATION */
		b1(0x40);		/* AI */
		str("pdp11_os", 0);
		b2(600);		/* ACTIVE LINKS */
		b1(0x02);		/* DU-2 */
		b2(di.links);
	}
	send1();
}

/* The nodes this one knows, executor first: each one, or the one asked for
 * (by address, or by name when name is not 0).  How many were sent. */
static int nodes(int all, u16 want, const char *name)
{
	static const char *const files[] = { "/etc/decnet", "/etc/dnauto", "/etc/dnnodes" };
	char l[80], *s, *nm;
	struct dn_naddr *a;
	FILE *f;
	int i, pass, sent = 0;
	u16 v;
	for (pass = 0; pass < 2; pass++)	/* the executor, then the rest */
		for (i = 0; i < 3; i++) {
			if (!(f = fopen(files[i], "r")))
				continue;
			while (fgets(l, sizeof l, f)) {
				if (l[0] == '#' || !(s = strtok(l, " \t\n")) || !(nm = strtok(0, " \t\n")))
					continue;
				/* (not AUTO, which would be looked up as a name) */
				if (!isdigit((unsigned char)*s) || !(a = dnet_addr(s)))
					continue;
				v = a->a_addr[0] | a->a_addr[1] << 8;
				if ((v == di.addr) != !pass)
					continue;
				if (!all && (name ? strcasecmp(name, nm) : v != want))
					continue;
				for (s = nm; *s; s++)
					*s = toupper((unsigned char)*s);
				node(v, nm);
				sent++;
				if (!all) {
					fclose(f);
					return sent;
				}
			}
			fclose(f);
		}
	return sent;
}

static void request(const u8 *m, int len)
{
	char name[8];
	int code, k;
	if (len < 3 || m[0] != F_READ || (m[1] & 7) != E_NODE) {
		status(RC_FUNC);
		send1();
		return;
	}
	dnet_info(&di);
	code = (signed char)m[2];
	if (code < 0) {			/* known, active, adjacent ...: all */
		status(RC_MORE);
		send1();
		nodes(1, 0, 0);
		status(RC_DONE);
		send1();
		return;
	}
	if (code == 0) {		/* by address; 0 is the executor */
		u16 a = len >= 5 ? m[3] | m[4] << 8 : 0;
		k = nodes(0, a ? a : di.addr, 0);
	} else {
		if (code > 6 || 3 + code > len) {
			status(RC_COMPONENT);
			send1();
			return;
		}
		memcpy(name, m + 3, code);
		name[code] = 0;
		k = nodes(0, 0, name);
	}
	if (!k) {
		b1(RC_COMPONENT);
		b2(E_NODE);
		b1(0);
		send1();
	}
}

int main(int argc, char **argv)
{
	struct sockaddr_dn sa;
	static u8 m[300];
	struct pollfd p;
	int s, pid, len;

	if ((s = socket(AF_DECnet, SOCK_SEQPACKET, DNPROTO_NSP)) < 0) {
		perror("nmld: socket (is dnetd running?)");
		return 1;
	}
	memset(&sa, 0, sizeof sa);
	sa.sdn_family = AF_DECnet;
	sa.sdn_objnum = 19;
	if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 4) < 0) {
		perror("nmld: object 19");
		return 1;
	}
	if (argc < 2 || strcmp(argv[1], "-f")) {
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
	/* One asker at a time: each is a question or two, quickly answered, and
	 * one that says nothing for half a minute is dropped. */
	for (;;) {
		if ((net = accept(s, 0, 0)) < 0) {
			if (errno != EINTR)
				sleep(1);
			continue;
		}
		p.fd = net;
		p.events = POLLIN;
		while (poll(&p, 1, 30000) > 0 && (len = read(net, m, sizeof m)) > 0)
			request(m, len);
		close(net);
	}
}
