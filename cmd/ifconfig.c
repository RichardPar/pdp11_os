/* ifconfig: show or set the network interface, by way of netd.
 *	ifconfig [eth0]
 *	ifconfig eth0 up | down | dhcp
 *	ifconfig eth0 address [netmask m] [gw g] [dns d]	(also: up, down)
 * Settings last until netd stops; /etc/net holds the ones it starts with. */
#include <libc.h>
#include <sys/sockreq.h>
#include <arpa/inet.h>
#include <ctype.h>

static void addr(const char *what, const unsigned char *a)
{
	printf(" %s %u.%u.%u.%u", what, a[0], a[1], a[2], a[3]);
}

static void show(void)
{
	struct ifinfo f;
	const unsigned char *m;
	if (ifget(&f) < 0) {
		perror("ifconfig");
		exit(1);
	}
	m = f.mac;
	printf("eth0: %s%s%s\n", f.flags & IF_UP ? "up" : "down",
	       f.flags & IF_DHCP ? (f.flags & IF_BOUND ? ", dhcp" : ", dhcp (waiting)") : "",
	       f.flags & IF_LINK ? "" : ", no card");
	addr("  inet", f.addr);
	addr("netmask", f.mask);
	addr("gw", f.gw);
	addr("dns", f.dns);
	printf("\n   ether %02x:%02x:%02x:%02x:%02x:%02x  %lu received, %lu sent\n",
	       m[0], m[1], m[2], m[3], m[4], m[5], (unsigned long)f.rx, (unsigned long)f.tx);
}

static void ip(const char *s, unsigned char *to)
{
	struct in_addr a;
	if (!inet_aton(s, &a)) {
		fprintf(stderr, "ifconfig: %s: not an address\n", s);
		exit(1);
	}
	memcpy(to, &a, 4);
}

int main(int argc, char **argv)
{
	struct ifinfo f;
	int i;
	if (argc > 1 && strcmp(argv[1], "eth0") && strcmp(argv[1], "-a")) {
		fprintf(stderr, "ifconfig: %s: no such interface\n", argv[1]);
		return 1;
	}
	if (argc <= 2) {
		show();
		return 0;
	}
	if (ifget(&f) < 0) {
		perror("ifconfig");
		return 1;
	}
	f.flags |= IF_UP;
	for (i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "up"))
			f.flags |= IF_UP;
		else if (!strcmp(argv[i], "down"))
			f.flags &= ~IF_UP;
		else if (!strcmp(argv[i], "dhcp"))
			f.flags |= IF_DHCP;
		else if (i + 1 < argc && !strcmp(argv[i], "netmask"))
			ip(argv[++i], f.mask);
		else if (i + 1 < argc && (!strcmp(argv[i], "gw") || !strcmp(argv[i], "gateway")))
			ip(argv[++i], f.gw);
		else if (i + 1 < argc && !strcmp(argv[i], "dns"))
			ip(argv[++i], f.dns);
		else if (isdigit((unsigned char)argv[i][0])) {
			ip(argv[i], f.addr);
			f.flags &= ~IF_DHCP;
		} else {
			fprintf(stderr, "usage: ifconfig [eth0 [address] [netmask m] [gw g] [dns d] [up|down|dhcp]]\n");
			return 1;
		}
	}
	if (ifset(&f) < 0) {
		perror("ifconfig");
		return 1;
	}
	return 0;
}
