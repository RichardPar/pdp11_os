/* tget: fetch an https:// URL to standard output.  An example of tls.h.
 *
 *	tget [-k] [-c cafile] [-s name] [-i] https://host[:port]/path
 *
 * -c cafile	PEM certificates to trust (default /etc/ssl/ca.pem; tlsd reads them)
 * -s name	the name to ask for (SNI) and check the certificate against, if not the host's
 * -k		do not check the server's certificate (no protection at all)
 * -i		keep the status line and headers in the output */
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "tls.h"

static void err(const char *a)
{
	write(2, a, strlen(a));
}

static void die(const char *a, const char *b)
{
	err("tget: ");
	err(a);
	if (b) {
		err(": ");
		err(b);
	}
	err("\n");
	_exit(1);
}

int main(int argc, char **argv)
{
	const char *ca = "/etc/ssl/ca.pem", *url, *sni = 0;
	char host[128], port[8] = "443", *path, *p, req[400], buf[512];
	struct addrinfo hints, *ai;
	int s, n, k = 0, keep = 0, e, hdr = 1;
	TLS *t;
	char *body;

	while (argc > 1 && argv[1][0] == '-') {
		if (!strcmp(argv[1], "-k"))
			k = 1;
		else if (!strcmp(argv[1], "-i"))
			keep = 1;
		else if (!strcmp(argv[1], "-c") && argc > 2)
			ca = argv[2], argc--, argv++;
		else if (!strcmp(argv[1], "-s") && argc > 2)
			sni = argv[2], argc--, argv++;
		else
			break;
		argc--, argv++;
	}
	if (argc != 2 || strncmp(argv[1], "https://", 8)) {
		err("usage: tget [-k] [-c cafile] [-s name] [-i] https://host[:port]/path\n");
		return 2;
	}
	url = argv[1] + 8;
	path = strchr(url, '/');
	n = path ? path - url : strlen(url);
	if (n <= 0 || n >= (int)sizeof host)
		die("bad URL", 0);
	memcpy(host, url, n);
	host[n] = 0;
	if (!path)
		path = "/";
	if ((p = strchr(host, ':'))) {
		*p++ = 0;
		if (strlen(p) >= sizeof port)
			die("bad port", 0);
		strcpy(port, p);
	}

	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if ((e = getaddrinfo(host, port, &hints, &ai)))
		die(host, gai_strerror(e));
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0 || connect(s, ai->ai_addr, ai->ai_addrlen) < 0)
		die("connect", host);
	if (!(t = tls_open(s, sni ? sni : host, k ? TLS_INSECURE : ca)))
		die("TLS", tls_error());
	if (strlen(path) + strlen(host) > 300)
		die("URL too long", 0);
	strcpy(req, "GET ");
	strcat(req, path);
	strcat(req, " HTTP/1.0\r\nHost: ");
	strcat(req, host);
	strcat(req, "\r\nUser-Agent: tget\r\nConnection: close\r\n\r\n");
	if (tls_write(t, req, strlen(req)) < 0)
		die("write", 0);
	while ((n = tls_read(t, buf, sizeof buf)) > 0) {
		if (hdr && !keep) {
			/* drop the headers: they end at a blank line (found within one read) */
			body = 0;
			for (p = buf; p + 3 < buf + n; p++)
				if (!memcmp(p, "\r\n\r\n", 4)) {
					body = p + 4;
					break;
				}
			if (!body)
				continue;
			hdr = 0;
			write(1, body, buf + n - body);
			continue;
		}
		write(1, buf, n);
	}
	tls_close(t);
	close(s);
	return n < 0;
}
