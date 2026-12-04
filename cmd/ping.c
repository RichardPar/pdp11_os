/* ping [-c count] host: ICMP echo requests, one a second (default 4), through
 * a raw socket; netd answers other machines' pings itself.  Standard calls
 * only. */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int sent, got;
static char *name;

static unsigned sum(const unsigned char *p, int n)
{
	unsigned long s = 0;
	int i;
	for (i = 0; i + 1 < n; i += 2)
		s += (unsigned)p[i] << 8 | p[i + 1];
	if (n & 1)
		s += (unsigned)p[n - 1] << 8;
	while (s >> 16)
		s = (s & 0xffff) + (s >> 16);
	return ~s & 0xffff;
}

static long ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void done(int sig)
{
	(void)sig;
	printf("--- %s: %d sent, %d received\n", name, sent, got);
	exit(got ? 0 : 1);
}

int main(int argc, char **argv)
{
	struct addrinfo hints, *ai;
	struct sockaddr_in to, from;
	socklen_t fl;
	unsigned char m[64], r[128];
	struct pollfd pf;
	int s, i, n, hl, e, count = 4, id = getpid() & 0xffff;
	long t0, left;

	if (argc == 4 && !strcmp(argv[1], "-c"))
		count = atoi(argv[2]), argv += 2, argc -= 2;
	if (argc != 2 || count < 1) {
		fprintf(stderr, "usage: ping [-c count] host\n");
		return 1;
	}
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_RAW;
	if ((e = getaddrinfo(argv[1], 0, &hints, &ai))) {
		fprintf(stderr, "ping: %s: %s\n", argv[1], gai_strerror(e));
		return 1;
	}
	memcpy(&to, ai->ai_addr, sizeof to);
	name = argv[1];
	if ((s = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP)) < 0) {
		perror("ping");
		return 1;
	}
	signal(SIGINT, done);
	printf("PING %s (%s)\n", argv[1], inet_ntoa(to.sin_addr));
	for (i = 1; i <= count; i++) {
		for (n = 8; n < 64; n++)
			m[n] = n;
		m[0] = 8;			/* echo request */
		m[1] = m[2] = m[3] = 0;
		m[4] = id >> 8;
		m[5] = id;
		m[6] = i >> 8;
		m[7] = i;
		n = sum(m, 64);
		m[2] = n >> 8;
		m[3] = n;
		t0 = ms();
		if (sendto(s, m, 64, 0, (struct sockaddr *)&to, sizeof to) < 0) {
			perror("ping");
			return 1;
		}
		sent++;
		for (;;) {
			left = 1000 - (ms() - t0);
			pf.fd = s;
			pf.events = POLLIN;
			if (left <= 0 || poll(&pf, 1, (int)left) <= 0)
				break;
			fl = sizeof from;
			if ((n = recvfrom(s, r, sizeof r, 0, (struct sockaddr *)&from, &fl)) < 20)
				continue;
			hl = (r[0] & 15) * 4;
			if (n < hl + 8 || r[hl] != 0 || (r[hl + 4] << 8 | r[hl + 5]) != id ||
			    (r[hl + 6] << 8 | r[hl + 7]) != i || from.sin_addr.s_addr != to.sin_addr.s_addr)
				continue;
			got++;
			printf("%d bytes from %s: seq %d ttl %d time %ld ms\n", n - hl,
			       inet_ntoa(from.sin_addr), i, r[8], ms() - t0);
			if (i < count) {	/* the rest of the second */
				left = 1000 - (ms() - t0);
				if (left > 0)
					poll(0, 0, (int)left);
			}
			break;
		}
	}
	done(0);
	return 0;
}
