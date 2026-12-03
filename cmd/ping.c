/* ping address [count]   echo requests, one a second (default 4)
 * ping -l                answer, until interrupted; netd does this too */
#include <ip.h>

int main(int argc, char **argv)
{
	unsigned char to[4], m[64], *p = ipbuf + 14;
	int i, n, hl, count = 4, got = 0, id = getpid();
	unsigned s;
	long end;

	if (argc == 2 && !strcmp(argv[1], "-l")) {
		if (ipopen() < 0)
			return 1;
		ipanswer = 1;
		while (iprecv(0) >= 0)
			;
		perror("ping");
		return 1;
	}
	if (argc < 2 || argc > 3 || ipparse(argv[1], to) < 0 ||
	    (argc == 3 && (count = atoi(argv[2])) < 1)) {
		fprintf(2, "usage: ping address [count] | ping -l\n");
		return 1;
	}
	if (ipopen() < 0)
		return 1;
	for (i = 1; i <= count; i++) {
		for (n = 8; n < 64; n++)
			m[n] = n;
		m[0] = 8;
		m[1] = m[2] = m[3] = 0;
		m[4] = id >> 8;
		m[5] = id;
		m[6] = i >> 8;
		m[7] = i;
		s = ipsum(m, 64, 0L);
		m[2] = s >> 8;
		m[3] = s;
		if (ipsend(to, 1, m, 64) < 0) {
			printf("%s: %s\n", argv[1], errno == EIO ? "no answer to ARP" : strerror(errno));
			flush();
			continue;
		}
		for (end = time() + 2; (n = iprecv(1)) >= 0 && time() < end; ) {
			hl = (p[0] & 15) * 4;
			if (n < hl + 64 || p[9] != 1 || p[hl] || p[hl + 4] != m[4] || p[hl + 5] != m[5] ||
			    p[hl + 6] != m[6] || p[hl + 7] != m[7] || ipsum(p + hl, n - hl, 0L))
				continue;
			got++;
			printf("%d bytes from %d.%d.%d.%d: seq %d ttl %d\n", n - hl, p[12], p[13], p[14], p[15], i, p[8]);
			break;
		}
		if (n < 0) {
			perror("ping");
			return 1;
		}
		flush();
		if (i < count)
			sleep(1);
	}
	printf("%d sent, %d received\n", count, got);
	return !got;
}
