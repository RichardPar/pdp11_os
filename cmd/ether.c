/* ether: try out the network driver.
 * ether                  station address and counters
 * ether listen [count]   show frames as they arrive
 * ether send addr text   send one frame, type 88b5 (local experiments) */
#include <libc.h>
static unsigned char b[1600];

static void hex(int v) { putchar("0123456789abcdef"[v >> 4 & 15]); putchar("0123456789abcdef"[v & 15]); }
static void addr(const unsigned char *a)
{
	int i;
	for (i = 0; i < 6; i++) {
		if (i)
			putchar(':');
		hex(a[i]);
	}
}
static int digit(int c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
	       c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}
static int parse(const char *s, unsigned char *a)
{
	int i;
	for (i = 0; i < 6; i++, s += 3) {
		if (digit(s[0]) < 0 || digit(s[1]) < 0 || s[2] != (i < 5 ? ':' : 0))
			return -1;
		a[i] = digit(s[0]) << 4 | digit(s[1]);
	}
	return 0;
}
int main(int argc, char **argv)
{
	struct modinfo m;
	int fd, n, i, left;

	if (argc == 1) {
		if (getmod(&m) < 0) {
			fdprintf(2, "ether: no driver loaded; see modload\n");
			return 1;
		}
		printf("%s: ", m.name);
		addr(m.mac);
		printf(", %lu received, %lu sent, %lu errors\n", m.rx, m.tx, m.err);
		return 0;
	}
	if (!(!strcmp(argv[1], "listen") && argc <= 3) && !(!strcmp(argv[1], "send") && argc == 4)) {
		fdprintf(2, "usage: ether [listen [count] | send address text]\n");
		return 1;
	}
	if ((fd = open("/dev/eth0", O_RDWR)) < 0) {
		perror("/dev/eth0");
		return 1;
	}
	if (argv[1][0] == 's') {
		if (parse(argv[2], b) < 0) {
			fdprintf(2, "ether: bad address\n");
			return 1;
		}
		b[12] = 0x88;
		b[13] = 0xb5;
		strncpy((char *)b + 14, argv[3], 1500);
		n = strlen(argv[3]);
		if (write(fd, b, 14 + (n > 1500 ? 1500 : n)) < 0) {
			perror("ether");
			return 1;
		}
		return 0;
	}
	for (left = argc == 3 ? atoi(argv[2]) : 0; (n = read(fd, b, sizeof b)) > 0; ) {
		addr(b + 6);
		printf(" > ");
		addr(b);
		printf(" type ");
		hex(b[12]);
		hex(b[13]);
		printf(" len %d: ", n);
		for (i = 14; i < n && i < 54 && b[i] >= ' ' && b[i] < 127; i++)
			putchar(b[i]);
		printf("\n");
		flush();
		if (left && !--left)
			return 0;
	}
	perror("ether");
	return 1;
}
