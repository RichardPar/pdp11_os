/* nc: netcat.  Standard calls only.
 *	nc [-u] host port	connect; standard input goes out, what comes in
 *				goes to standard output
 *	nc -l [-u] port		wait for one connection (or the first datagram)
 * Ends when both directions are done (-u: at end of input or on ^C). */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(void)
{
	fprintf(stderr, "usage: nc [-u] host port | nc -l [-u] port\n");
	exit(1);
}

static void die(const char *s)
{
	perror(s);
	exit(1);
}

int main(int argc, char **argv)
{
	struct sockaddr_in sin;
	socklen_t len = sizeof sin;
	struct addrinfo hints, *ai;
	struct pollfd p[2];
	char b[512];
	int s, c, n, i, e, listen_ = 0, udp = 0, ineof = 0, peer = 0;

	while (argc > 1 && argv[1][0] == '-' && argv[1][1]) {
		for (i = 1; argv[1][i]; i++)
			if (argv[1][i] == 'l')
				listen_ = 1;
			else if (argv[1][i] == 'u')
				udp = 1;
			else
				usage();
		argc--, argv++;
	}
	if (argc != (listen_ ? 2 : 3))
		usage();
	if ((s = socket(AF_INET, udp ? SOCK_DGRAM : SOCK_STREAM, 0)) < 0)
		die("nc: socket");
	if (listen_) {
		memset(&sin, 0, sizeof sin);
		sin.sin_family = AF_INET;
		sin.sin_port = htons(atoi(argv[1]));
		sin.sin_addr.s_addr = htonl(INADDR_ANY);
		i = 1;
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &i, sizeof i);
		if (bind(s, (struct sockaddr *)&sin, sizeof sin) < 0)
			die("nc: bind");
		if (udp)
			c = s;
		else {
			if (listen(s, 1) < 0)
				die("nc: listen");
			if ((c = accept(s, (struct sockaddr *)&sin, &len)) < 0)
				die("nc: accept");
			close(s);
			peer = 1;
		}
	} else {
		memset(&hints, 0, sizeof hints);
		hints.ai_family = AF_INET;
		hints.ai_socktype = udp ? SOCK_DGRAM : SOCK_STREAM;
		if ((e = getaddrinfo(argv[1], argv[2], &hints, &ai))) {
			fprintf(stderr, "nc: %s: %s\n", argv[1], gai_strerror(e));
			return 1;
		}
		if (connect(s, ai->ai_addr, ai->ai_addrlen) < 0)
			die("nc: connect");
		c = s;
		peer = 1;
	}
	for (;;) {
		p[0].fd = ineof || !peer ? -1 : 0;
		p[0].events = POLLIN;
		p[1].fd = c;
		p[1].events = POLLIN;
		if (poll(p, 2, -1) < 0) {
			if (errno == EINTR)
				continue;
			die("nc: poll");
		}
		if (p[1].revents & (POLLIN | POLLHUP | POLLERR)) {
			if (udp && !peer) {	/* the first datagram names the peer */
				n = recvfrom(c, b, sizeof b, 0, (struct sockaddr *)&sin, &len);
				if (n >= 0 && connect(c, (struct sockaddr *)&sin, len) == 0)
					peer = 1;
			} else
				n = recv(c, b, sizeof b, 0);
			if (n < 0)
				die("nc: recv");
			if (n == 0 && !udp)
				break;
			write(1, b, n);
		}
		if (p[0].revents & (POLLIN | POLLHUP)) {
			if ((n = read(0, b, sizeof b)) <= 0) {
				ineof = 1;
				if (udp)
					break;
				shutdown(c, SHUT_WR);
				continue;
			}
			for (i = 0; i < n; i += e)
				if ((e = send(c, b + i, n - i, 0)) < 0)
					die("nc: send");
		}
	}
	close(c);
	return 0;
}
