/* ntpdate [-q] server[:port]: set the clock from an NTP (SNTP) server.
 * -q only shows the difference.  Standard calls only. */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <unistd.h>

#define EPOCH 2208988800UL	/* 1900 to 1970, in seconds */

int main(int argc, char **argv)
{
	struct addrinfo hints, *ai;
	unsigned char p[48];
	struct pollfd pf;
	struct timeval tv;
	char *host, *port = "123", *c;
	unsigned long t;
	long diff;
	int s, q = 0, try, e;

	if (argc > 1 && !strcmp(argv[1], "-q"))
		q = 1, argc--, argv++;
	if (argc != 2) {
		fprintf(stderr, "usage: ntpdate [-q] server[:port]\n");
		return 1;
	}
	host = argv[1];
	if ((c = strchr(host, ':')))
		*c = 0, port = c + 1;
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	if ((e = getaddrinfo(host, port, &hints, &ai))) {
		fprintf(stderr, "ntpdate: %s: %s\n", host, gai_strerror(e));
		return 1;
	}
	if ((s = socket(AF_INET, SOCK_DGRAM, 0)) < 0 || connect(s, ai->ai_addr, ai->ai_addrlen) < 0) {
		perror("ntpdate");
		return 1;
	}
	for (try = 0; try < 4; try++) {
		memset(p, 0, sizeof p);
		p[0] = 0x23;			/* version 4, client */
		send(s, p, sizeof p, 0);
		pf.fd = s;
		pf.events = POLLIN;
		if (poll(&pf, 1, 2000) > 0 && recv(s, p, sizeof p, 0) == sizeof p &&
		    (p[0] & 7) == 4 && p[1] != 0)	/* a server, synchronised */
			break;
	}
	if (try == 4) {
		fprintf(stderr, "ntpdate: no answer from %s\n", argv[1]);
		return 1;
	}
	t = ((unsigned long)p[40] << 24 | (unsigned long)p[41] << 16 | (unsigned)p[42] << 8 | p[43]) - EPOCH;
	if (p[44] & 0x80)		/* round the fraction */
		t++;
	gettimeofday(&tv, 0);
	diff = (long)(t - (unsigned long)tv.tv_sec);
	if (!q) {
		tv.tv_sec = t;
		tv.tv_usec = 0;
		if (settimeofday(&tv, 0) < 0) {
			perror("ntpdate");
			return 1;
		}
	}
	printf("%s offset %ld s%s\n", inet_ntoa(((struct sockaddr_in *)ai->ai_addr)->sin_addr), diff, q ? "" : ", clock set");
	return 0;
}
