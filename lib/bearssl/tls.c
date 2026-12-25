/* tls.c: tls.h.  Starts /bin/tlsd (tlsd.c) and talks to it through two pipes. */
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include "tls.h"

#define TLSD "/bin/tlsd"

struct tls {
	int in, out;	/* plain text to tlsd, and from it */
	int pid;
};

static char errbuf[96];

const char *tls_error(void)
{
	return errbuf;
}

static void say(const char *s)
{
	strncpy(errbuf, s, sizeof errbuf - 1);
	errbuf[sizeof errbuf - 1] = 0;
}

TLS *tls_open(int fd, const char *host, const char *ca)
{
	int a[2], b[2], c[2], i, n, pid;
	char *args[6];
	TLS *t;

	if (pipe(a) < 0 || pipe(b) < 0 || pipe(c) < 0) {
		say("no pipes");
		return 0;
	}
	if ((pid = fork()) < 0) {
		say("cannot fork");
		return 0;
	}
	if (pid == 0) {
		/* 0 plain in, 1 plain out, 3 the socket, 4 the news */
		dup2(a[0], 0);
		dup2(b[1], 1);
		dup2(fd, 3);
		dup2(c[1], 4);
		for (i = 5; i < 20; i++)
			close(i);
		close(a[1]);
		close(b[0]);
		close(c[0]);
		n = 0;
		args[n++] = "tlsd";
		if (ca == TLS_INSECURE)
			args[n++] = "-k";
		else if (ca) {
			args[n++] = "-c";
			args[n++] = (char *)ca;
		}
		args[n++] = (char *)host;
		args[n] = 0;
		execv(TLSD, args);
		write(4, "no " TLSD, 3 + sizeof TLSD - 1);
		_exit(127);
	}
	close(a[0]);
	close(b[1]);
	close(c[1]);
	n = read(c[0], errbuf, sizeof errbuf - 1);
	if (n == 1 && errbuf[0] == 'K') {
		close(c[0]);
		if (!(t = malloc(sizeof *t))) {
			say("no memory");
			close(a[1]);
			close(b[0]);
			waitpid(pid, 0, 0);
			return 0;
		}
		t->in = a[1];
		t->out = b[0];
		t->pid = pid;
		return t;
	}
	/* the reason, in what tlsd wrote (more may follow in pieces) */
	if (n < 0)
		n = 0;
	errbuf[n] = 0;
	while (n < (int)sizeof errbuf - 1 && (i = read(c[0], errbuf + n, sizeof errbuf - 1 - n)) > 0)
		n += i;
	errbuf[n] = 0;
	if (!n)
		say("tlsd failed");
	close(c[0]);
	close(a[1]);
	close(b[0]);
	waitpid(pid, 0, 0);
	return 0;
}

int tls_read(TLS *t, void *buf, int n)
{
	return read(t->out, buf, n);
}

int tls_write(TLS *t, const void *buf, int n)
{
	const char *p = buf;
	int w, left = n;

	while (left > 0) {
		if ((w = write(t->in, p, left)) <= 0)
			return -1;
		p += w;
		left -= w;
	}
	return n;
}

int tls_fd(TLS *t)
{
	return t->out;
}

void tls_shutdown(TLS *t)
{
	if (t->in >= 0) {
		close(t->in);
		t->in = -1;
	}
}

void tls_close(TLS *t)
{
	tls_shutdown(t);
	close(t->out);
	waitpid(t->pid, 0, 0);
	free(t);
}
