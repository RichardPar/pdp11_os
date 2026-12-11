/* ncp: DECnet network control, a little of RSX's and VMS's.
 *	ncp show executor
 *	ncp show known nodes | node NAME
 *	ncp show known links
 *	ncp show known circuits
 *	ncp define node AREA.NODE name NAME	(root; into /etc/dnnodes)
 *	ncp purge node NAME
 *	ncp loop node NAME [count N] [length N]
 * Words may be shortened, as in "ncp sho kno nod". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/dnreq.h>
#include <netdnet/dn.h>
#include <poll.h>

static int is(const char *w, const char *full, int min)
{
	size_t n = w ? strlen(w) : 0;
	return n >= (size_t)min && n <= strlen(full) && !strncasecmp(w, full, n);
}

static char *addr(u16 a)
{
	static char b[2][12];
	static int i;
	i ^= 1;
	sprintf(b[i], "%u.%u", a >> 10, a & 01777);
	return b[i];
}

/* Names learned from network management, and the nodes the router told of. */
#define NNAMES 64
static struct { u16 node; u8 via; char name[7]; } known[NNAMES];
static int nknown;

static int slot(u16 a)
{
	int i;
	for (i = 0; i < nknown; i++)
		if (known[i].node == a)
			return i;
	if (nknown == NNAMES)
		return -1;
	memset(&known[i], 0, sizeof known[i]);
	known[i].node = a;
	return nknown++;
}

/* Ask a node's network management listener (object 19) a NICE read node,
 * summary: of the executor (code 0) or the active nodes (-2).  The connect
 * data is the NICE version, without which cppdecnet refuses.  Notes what is
 * told in known[]. */
static void nice_read(u16 a, int code)
{
	u8 req[5] = { 20, 0, code, 0, 0 };
	struct optdata_dn od;
	struct sockaddr_dn sa;
	struct pollfd p;
	u8 r[256];
	int s, n, i, k, j;
	u16 v;

	if ((s = socket(AF_DECnet, SOCK_SEQPACKET, DNPROTO_NSP)) < 0)
		return;
	memset(&od, 0, sizeof od);
	od.opt_optl = 3;
	od.opt_data[0] = 4;
	setsockopt(s, SOL_DECNET, DSO_CONDATA, &od, sizeof od);
	memset(&sa, 0, sizeof sa);
	sa.sdn_family = AF_DECnet;
	sa.sdn_objnum = 19;
	sa.sdn_add.a_len = 2;
	sa.sdn_add.a_addr[0] = a;
	sa.sdn_add.a_addr[1] = a >> 8;
	p.fd = s;
	p.events = POLLIN;
	n = code ? 3 : 5;
	if (!connect(s, (struct sockaddr *)&sa, sizeof sa) && write(s, req, n) == n)
		while (poll(&p, 1, 5000) > 0 && (n = read(s, r, sizeof r)) >= 4) {
			if (r[0] == 2)		/* more to come */
				continue;
			i = 4 + r[3];		/* past the status and its message */
			if (r[0] != 1 || i + 3 > n)
				break;		/* done, or refused */
			v = r[i] | r[i + 1] << 8;
			if (!(v >> 10))		/* VMS leaves out its own area */
				v |= a & 0176000;
			k = r[i + 2] & 0x7f;
			if (k > 6 || i + 3 + k > n)
				break;
			if (v >> 10 == a >> 10 && (j = slot(v)) >= 0) {
				if (k) {
					memcpy(known[j].name, r + i + 3, k);
					known[j].name[k] = 0;
				}
				if (code)
					known[j].via = 1;
			}
			if (!code)
				break;
		}
	close(s);
}

/* From /etc/dnnodes if it is there, then what has been learned, or else by
 * asking the node. */
static char *nodename(u16 a)
{
	struct nodeent *n = getnodebyaddr((char *)(u8[2]){ a, a >> 8 }, 2, AF_DECnet);
	int i;
	if (n && !strchr(n->n_name, '.'))	/* not just its number */
		return n->n_name;
	for (i = 0; i < nknown; i++)
		if (known[i].node == a && known[i].name[0])
			return known[i].name;
	nice_read(a, 0);
	return (i = slot(a)) >= 0 ? known[i].name : "";
}

static void mac(const u8 *m)
{
	printf("%02X-%02X-%02X-%02X-%02X-%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

static int info(struct dninfo *d)
{
	if (dnet_info(d) < 0) {
		fprintf(stderr, "ncp: DECnet is not running (start dnetd): %s\n", strerror(errno));
		return -1;
	}
	return 0;
}

static int executor(void)
{
	struct dninfo d;
	if (info(&d) < 0)
		return 1;
	printf("Executor node = %s (%s)\n\n", addr(d.addr), d.name);
	printf("  State = on, type = nonrouting IV, hello timer = %u\n", d.hello);
	printf("  Ethernet address = ");
	mac(d.mac);
	printf("\n  Designated router = ");
	if (d.router) {
		printf("%s (%s), level %u, priority %u, hello timer %u\n", addr(d.router), nodename(d.router),
		       d.rlevel, d.rprio, d.rtimer);
	} else
		printf("none\n");
	printf("  Active links = %u of %u, nodes heard directly = %u\n", d.links, d.maxlinks, d.ondirect);
	printf("  Frames received = %lu, sent = %lu\n", (unsigned long)d.rx, (unsigned long)d.tx);
	printf("  Data segments received = %lu, sent = %lu, resent %u times, dropped %u\n",
	       (unsigned long)d.rxdata, (unsigned long)d.txdata, d.rexmit, d.dropped);
	return 0;
}

/* The nodes: this one and those on its Ethernet, which
 * dnetd learns from the Ethernet, and then those named in /etc/dnnodes that
 * have not been heard (a local alias file, not needed). */
#define NSEEN (DN_MAXNODES + NNAMES)

static int nodes(const char *only)
{
	char l[80], *n;
	FILE *f;
	struct dninfo d;
	struct dnnode h[DN_MAXNODES];
	u16 seen[NSEEN];
	int shown = 0, i, k, nh = 0, ns = 0;
	struct dn_naddr *a;

	if (dnet_info(&d) < 0)
		d.addr = d.router = 0;
	else if ((nh = dnet_nodes(h, DN_MAXNODES)) < 0)
		nh = 0;
	if (d.router)			/* who it can reach, and their names */
		nice_read(d.router, -2);
	printf("%-9s %-8s %s\n", "Node", "Name", "");
	if (d.addr) {
		seen[ns++] = d.addr;
		if (!only || !strcasecmp(only, d.name) || !strcmp(only, addr(d.addr))) {
			printf("%-9s %-8s %s\n", addr(d.addr), d.name, "executor");
			shown++;
		}
	}
	for (i = 0; i < nh; i++) {
		seen[ns++] = h[i].node;
		if (only && strcasecmp(only, nodename(h[i].node)) && strcmp(only, addr(h[i].node)))
			continue;
		printf("%-9s %-8s %s, heard %us ago\n", addr(h[i].node), nodename(h[i].node),
		       h[i].router == 1 ? "designated router" : h[i].router ? "router" : "adjacent", h[i].age);
		shown++;
	}
	/* those the router reaches that are not on this Ethernet */
	for (i = 0; i < nknown; i++) {
		u16 v = known[i].node;
		char *nm;
		if (!known[i].via)
			continue;
		for (k = 0; k < ns && seen[k] != v; k++)
			;
		if (k < ns)
			continue;
		if (ns < NSEEN)
			seen[ns++] = v;
		nm = nodename(v);
		if (only && strcasecmp(only, nm) && strcmp(only, addr(v)))
			continue;
		printf("%-9s %-8s %s\n", addr(v), nm, "reachable through the router");
		shown++;
	}
	if ((f = fopen("/etc/dnnodes", "r"))) {
		while (fgets(l, sizeof l, f)) {
			char *nm;
			u16 v;
			if (l[0] == '#' || !(n = strtok(l, " \t\n")) || !(a = dnet_addr(n)))
				continue;
			v = a->a_addr[0] | a->a_addr[1] << 8;
			nm = strtok(0, " \t\n");
			if (!nm || (only && strcasecmp(only, nm) && strcmp(only, addr(v))))
				continue;
			for (k = 0; k < ns && seen[k] != v; k++)
				;
			if (k < ns)
				continue;
			printf("%-9s %-8s %s\n", addr(v), nm, "defined, not heard");
			shown++;
		}
		fclose(f);
	}
	if (only && !shown) {
		fprintf(stderr, "ncp: %s: no such node\n", only);
		return 1;
	}
	return 0;
}

static int links(void)
{
	struct dnlink l[16];
	static const char *const st[] = { "closed", "connecting", "unconfirmed", "running", "disconnecting" };
	int n, i;
	if ((n = dnet_links(l, 16)) < 0) {
		fprintf(stderr, "ncp: DECnet is not running: %s\n", strerror(errno));
		return 1;
	}
	printf("%-6s %-6s %-9s %-8s %-16s %-6s %s\n", "Link", "Remote", "Node", "Name", "Object", "User", "State");
	for (i = 0; i < n; i++)
		printf("%-6u %-6u %-9s %-8s %-16.16s %-6u %s\n", l[i].laddr, l[i].raddr, addr(l[i].node),
		       nodename(l[i].node), l[i].obj, l[i].uid, l[i].state < 5 ? st[l[i].state] : "?");
	return 0;
}

static int circuits(void)
{
	struct dninfo d;
	if (info(&d) < 0)
		return 1;
	printf("%-8s %-6s %s\n", "Circuit", "State", "Adjacent router");
	printf("%-8s %-6s ", "ETH-0", "on");
	if (d.router)
		printf("%s (%s)\n", addr(d.router), nodename(d.router));
	else
		printf("none\n");
	return 0;
}

/* Rewrite /etc/dnnodes without NAME (and ADDR), and with "ADDR NAME" if add. */
static int edit(const char *name, const char *ad, int add)
{
	FILE *f, *t;
	char l[80], c[80], *a, *n;
	int found = 0;
	if (getuid()) {
		fprintf(stderr, "ncp: only root may change the node database\n");
		return 1;
	}
	if (!(t = fopen("/etc/dnnodes.new", "w"))) {
		perror("/etc/dnnodes.new");
		return 1;
	}
	if ((f = fopen("/etc/dnnodes", "r"))) {
		while (fgets(l, sizeof l, f)) {
			strcpy(c, l);
			a = strtok(c, " \t\n");
			n = a ? strtok(0, " \t\n") : 0;
			if (a && n && a[0] != '#' && (!strcasecmp(n, name) || (ad && !strcmp(a, ad)))) {
				found++;
				continue;
			}
			fputs(l, t);
		}
		fclose(f);
	}
	if (add) {
		for (n = (char *)name; *n; n++)
			*n = toupper((unsigned char)*n);
		fprintf(t, "%s %s\n", ad, name);
	}
	fclose(t);
	if (!add && !found) {
		unlink("/etc/dnnodes.new");
		fprintf(stderr, "ncp: %s: no such node\n", name);
		return 1;
	}
	if (rename("/etc/dnnodes.new", "/etc/dnnodes") < 0) {
		perror("/etc/dnnodes");
		return 1;
	}
	return 0;
}

/* The loopback test: MIRROR (object 25) sends back what it is sent. */
int loop(const char *node, int count, int length)
{
	u8 b[1024], cc[16];
	int fd, i, n, ccl = 0, ok = 0;
	unsigned max;
	struct timespec t0, t1;
	long ms = 0;

	if (length < 1 || length > (int)sizeof b - 1) {
		fprintf(stderr, "loop: length 1 to %d\n", (int)sizeof b - 1);
		return 1;
	}
	if ((fd = dnet_conn((char *)node, "25", SOCK_SEQPACKET, 0, 0, cc, &ccl)) < 0) {
		fprintf(stderr, "loop: %s: %s\n", node,
			dnet_lastreason() ? dnet_reason(dnet_lastreason()) : strerror(errno));
		return 1;
	}
	max = ccl >= 2 ? cc[0] | cc[1] << 8 : 0;
	if (max && (unsigned)length + 1 > max) {
		fprintf(stderr, "loop: %s takes at most %u bytes\n", node, max - 1);
		length = max - 1;
	}
	for (i = 0; i < count; i++) {
		b[0] = 0;
		for (n = 1; n <= length; n++)
			b[n] = 'A' + (n + i) % 26;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		if (write(fd, b, length + 1) < 0)
			break;
		n = read(fd, b, sizeof b);
		clock_gettime(CLOCK_MONOTONIC, &t1);
		if (n != length + 1 || b[0] != 1) {
			fprintf(stderr, "loop: message %d came back %s\n", i + 1, n < 0 ? strerror(errno) :
				n == 0 ? "not at all" : "wrong");
			break;
		}
		for (n = 1; n <= length && b[n] == 'A' + (n + i) % 26; n++)
			;
		if (n <= length) {
			fprintf(stderr, "loop: message %d came back changed\n", i + 1);
			break;
		}
		ok++;
		ms += (t1.tv_sec - t0.tv_sec) * 1000L + (t1.tv_nsec - t0.tv_nsec) / 1000000L;
	}
	close(fd);
	if (ok == count) {
		printf("Loop test to %s: %d message%s of %d bytes, average %ld ms\n", node, ok, ok == 1 ? "" : "s",
		       length, ms / ok);
		return 0;
	}
	printf("Loop test to %s failed: %d of %d came back\n", node, ok, count);
	return 1;
}

static int looparg(int argc, char **argv)
{
	int count = 1, length = 40, i;
	const char *node = 0;
	for (i = 0; i < argc; i++) {
		if (is(argv[i], "node", 3) && i + 1 < argc)
			node = argv[++i];
		else if (is(argv[i], "count", 3) && i + 1 < argc)
			count = atoi(argv[++i]);
		else if (is(argv[i], "length", 3) && i + 1 < argc)
			length = atoi(argv[++i]);
		else if (!node)
			node = argv[i];
		else
			node = 0, i = argc;
	}
	if (!node || count < 1) {
		fprintf(stderr, "usage: loop [node] NAME [count N] [length N]\n");
		return 2;
	}
	return loop(node, count, length);
}

static int usage(void)
{
	fprintf(stderr, "usage: ncp show executor | known nodes | node NAME | known links | known circuits\n"
		"       ncp define node AREA.NODE name NAME\n"
		"       ncp purge node NAME\n"
		"       ncp loop node NAME [count N] [length N]\n");
	return 2;
}

int main(int argc, char **argv)
{
	char *p = strrchr(argv[0], '/');
	struct dn_naddr *a;
	if (!strcmp(p ? p + 1 : argv[0], "loop"))
		return looparg(argc - 1, argv + 1);
	if (argc < 2)
		return usage();
	if (is(argv[1], "show", 3) || is(argv[1], "list", 3)) {
		if (is(argv[2], "executor", 3))
			return executor();
		if (is(argv[2], "known", 3) && argc > 3) {
			if (is(argv[3], "nodes", 3))
				return nodes(0);
			if (is(argv[3], "links", 3))
				return links();
			if (is(argv[3], "circuits", 3))
				return circuits();
		}
		if (is(argv[2], "node", 3) && argc > 3)
			return nodes(argv[3]);
		if (is(argv[2], "circuit", 3))
			return circuits();
		return usage();
	}
	if ((is(argv[1], "define", 3) || is(argv[1], "set", 3)) && is(argv[2], "node", 3) && argc == 6 &&
	    is(argv[4], "name", 3)) {
		if (!(a = dnet_addr(argv[3])) || !strchr(argv[3], '.')) {
			fprintf(stderr, "ncp: %s: give the address as area.node\n", argv[3]);
			return 1;
		}
		if (strlen(argv[5]) > 6 || !isalpha((unsigned char)argv[5][0])) {
			fprintf(stderr, "ncp: %s: a name is 1 to 6 letters and digits\n", argv[5]);
			return 1;
		}
		return edit(argv[5], argv[3], 1);
	}
	if ((is(argv[1], "purge", 3) || is(argv[1], "clear", 3)) && is(argv[2], "node", 3) && argc == 4)
		return edit(argv[3], 0, 0);
	if (is(argv[1], "loop", 3))
		return looparg(argc - 2, argv + 2);
	return usage();
}
