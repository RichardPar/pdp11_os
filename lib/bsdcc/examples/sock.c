/* TCP sockets from the native compiler.
 *	cc -o sock /usr/examples/sock.c
 *	sock host port		connect, send a line, print the reply
 *	sock -l port		wait for one connection, echo what comes in
 * The network must be up: modload /lib/xu.mod && netd */
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

struct sockaddr_in sin;
char buf[256];

main(argc, argv)
char **argv;
{
	int s, c, n, one;
	struct hostent *h;

	if (argc == 3 && strcmp(argv[1], "-l") == 0) {
		s = socket(AF_INET, SOCK_STREAM, 0);
		if (s < 0) { perror("socket"); return(1); }
		one = 1;
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		sin.sin_family = AF_INET;
		sin.sin_port = htons(atoi(argv[2]));
		sin.sin_addr.s_addr = htonl(INADDR_ANY);
		if (bind(s, &sin, sizeof sin) < 0 || listen(s, 1) < 0) {
			perror("bind"); return(1);
		}
		c = accept(s, 0, 0);
		if (c < 0) { perror("accept"); return(1); }
		while ((n = recv(c, buf, sizeof buf, 0)) > 0)
			send(c, buf, n, 0);
		close(c);
		printf("done\n");
		return(0);
	}
	if (argc != 3) {
		fprintf(stderr, "usage: sock host port | sock -l port\n");
		return(1);
	}
	sin.sin_family = AF_INET;
	sin.sin_port = htons(atoi(argv[2]));
	if (inet_aton(argv[1], &sin.sin_addr) == 0) {
		h = gethostbyname(argv[1]);
		if (h == 0) { fprintf(stderr, "%s: unknown host\n", argv[1]); return(1); }
		memcpy(&sin.sin_addr, h->h_addr, 4);
	}
	s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0) { perror("socket"); return(1); }
	if (connect(s, &sin, sizeof sin) < 0) { perror("connect"); return(1); }
	printf("connected to %s\n", inet_ntoa(sin.sin_addr));
	send(s, "hello from cc\n", 14, 0);
	n = recv(s, buf, sizeof buf - 1, 0);
	if (n > 0) {
		buf[n] = 0;
		printf("got: %s", buf);
	}
	close(s);
	return(0);
}
