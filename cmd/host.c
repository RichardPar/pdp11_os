/* host name...: look up addresses, by way of netd's DNS resolver. */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
	struct addrinfo hints, *ai, *a;
	int i, e, bad = 0;
	if (argc < 2) {
		fprintf(stderr, "usage: host name...\n");
		return 1;
	}
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	for (i = 1; i < argc; i++) {
		if ((e = getaddrinfo(argv[i], 0, &hints, &ai))) {
			printf("%s: %s\n", argv[i], gai_strerror(e));
			bad = 1;
			continue;
		}
		for (a = ai; a; a = a->ai_next)
			printf("%s has address %s\n", argv[i], inet_ntoa(((struct sockaddr_in *)a->ai_addr)->sin_addr));
		freeaddrinfo(ai);
	}
	return bad;
}
