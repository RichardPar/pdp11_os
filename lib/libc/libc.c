#include <libc.h>

int errno;
void (*__stdio_flush)(void);	/* set by stdio once used: flushes its output */

/* ---- environment ---- */
char **environ;				/* set by crt0 */
int execv(const char *path, char *const *argv) { return execve(path, argv, environ); }
char *getenv(const char *name)
{
	char **e;
	unsigned n = strlen(name);
	for (e = environ; *e; e++)
		if (!strncmp(*e, name, n) && (*e)[n] == '=')
			return *e + n + 1;
	return NULL;
}

/* ---- strings ---- */
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return p - s; }
int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return (*a & 0377) - (*b & 0377);
}
int strncmp(const char *a, const char *b, size_t n)
{
	for (; n; n--, a++, b++)
		if (*a != *b || !*a)
			return (*a & 0377) - (*b & 0377);
	return 0;
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
char *strncpy(char *d, const char *s, size_t n)
{
	char *r = d;
	for (; n && *s; n--)
		*d++ = *s++;
	while (n--)
		*d++ = 0;
	return r;
}
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strchr(const char *s, int c)
{
	for (; *s != (char)c; s++)
		if (!*s)
			return NULL;
	return (char *)s;
}
int memcmp(const void *a, const void *b, size_t n)
{
	const unsigned char *p = a, *q = b;
	for (; n; n--, p++, q++)
		if (*p != *q)
			return *p - *q;
	return 0;
}
void *memmove(void *d, const void *s, size_t n)
{
	char *p = d;
	const char *q = s;
	if (p <= q || p >= q + n)
		return memcpy(d, s, n);
	while (n--)
		p[n] = q[n];
	return d;
}
char *strrchr(const char *s, int c)
{
	const char *r = 0;
	do
		if (*s == (char)c)
			r = s;
	while (*s++);
	return (char *)r;
}
char *strstr(const char *s, const char *w)
{
	size_t n = strlen(w);
	for (; *s; s++)
		if (!strncmp(s, w, n))
			return (char *)s;
	return *w ? 0 : (char *)s;
}
static unsigned long seed = 1;
void srand(unsigned s) { seed = s; }
int rand(void)
{
	seed = seed * 1103515245UL + 12345;
	return (int)(seed >> 16) & 0x7fff;
}

long atol(const char *s)
{
	long n = 0;
	int neg = *s == '-';
	if (neg)
		s++;
	while (*s >= '0' && *s <= '9')
		n = n * 10 + (*s++ - '0');
	return neg ? -n : n;
}
int atoi(const char *s) { return (int)atol(s); }
/* Octal number, or -1. */
int octal(const char *s)
{
	int n = 0;
	if (!*s)
		return -1;
	for (; *s; s++) {
		if (*s < '0' || *s > '7' || n > 0777)
			return -1;
		n = n * 8 + (*s - '0');
	}
	return n;
}
char *basename(char *s)
{
	char *p, *b = s;
	for (p = s; *p; p++)
		if (*p == '/' && p[1])
			b = p + 1;
	return b;
}

char *strerror(int e)
{
	static const struct { int e; const char *s; } t[] = {
		{ EPERM, "not permitted" }, { ENOENT, "no such file or directory" },
		{ ESRCH, "no such process" }, { EINTR, "interrupted" },
		{ EIO, "I/O error" }, { E2BIG, "argument list too long" },
		{ ENOEXEC, "not executable format" }, { EBADF, "bad file descriptor" },
		{ ECHILD, "no children" }, { EAGAIN, "try again" },
		{ ENOMEM, "not enough memory" }, { EACCES, "permission denied" },
		{ EFAULT, "bad address" }, { EBUSY, "busy" }, { EEXIST, "file exists" },
		{ ENODEV, "no such device" }, { ENOTDIR, "not a directory" },
		{ EISDIR, "is a directory" }, { EINVAL, "invalid argument" },
		{ ENFILE, "system file table full" }, { EMFILE, "too many open files" },
		{ ENOTTY, "not a terminal" }, { ETXTBSY, "program is running" },
		{ EFBIG, "file too large" }, { ENOSPC, "disk full" },
		{ ENXIO, "drive not ready" }, { EXDEV, "different disk" },
		{ EROFS, "write protected" }, { EPIPE, "broken pipe" }, { ERANGE, "result too large" },
		{ ENOTSOCK, "not a socket" }, { EDESTADDRREQ, "destination address required" },
		{ EMSGSIZE, "message too long" }, { EPROTOTYPE, "wrong protocol type for socket" },
		{ ENOPROTOOPT, "protocol not available" }, { EPROTONOSUPPORT, "protocol not supported" },
		{ EOPNOTSUPP, "operation not supported" }, { EAFNOSUPPORT, "address family not supported" },
		{ EADDRINUSE, "address in use" }, { EADDRNOTAVAIL, "address not available" },
		{ ENETDOWN, "network is down" }, { ENETUNREACH, "network unreachable" },
		{ ECONNABORTED, "connection aborted" }, { ECONNRESET, "connection reset by peer" },
		{ ENOBUFS, "no buffer space" }, { EISCONN, "already connected" },
		{ ENOTCONN, "not connected" }, { ETIMEDOUT, "timed out" },
		{ ECONNREFUSED, "connection refused" }, { EHOSTUNREACH, "host unreachable" },
		{ EALREADY, "already in progress" }, { EINPROGRESS, "in progress" }, { EUCLEAN, "not unmounted cleanly; run fsck -y on it" }, { ENOTEMPTY, "directory not empty" },
	};
	static char b[16] = "error ";
	char *p = b + sizeof b - 1;
	unsigned i, v = e < 0 ? -e : e;
	for (i = 0; i < sizeof t / sizeof t[0]; i++)
		if (t[i].e == e)
			return (char *)t[i].s;
	*p = 0;
	do
		*--p = '0' + v % 10;
	while (v /= 10);
	if (e < 0)
		*--p = '-';
	strcpy(b + 6, p);
	return b;
}

/* ---- input ---- */
int fdgetline(int fd, char *b, int max)
{
	int n = 0, r;
	char c;
	if (__stdio_flush)
		__stdio_flush();
	while ((r = read(fd, &c, 1)) == 1 && c != '\n')
		if (n < max - 1)
			b[n++] = c;
	b[n] = 0;
	return r <= 0 && n == 0 ? -1 : n;
}
int putline(int fd, const char *s)
{
	char b[200];
	int n = strlen(s);
	if (n > (int)sizeof b - 1)
		return -1;
	memcpy(b, s, n);
	b[n++] = '\n';
	return write(fd, b, n) == n ? 0 : -1;
}
int copyfd(int from, int to)
{
	char b[2048];		/* a call is dearer than a block */
	int n, i, r;
	while ((n = read(from, b, sizeof b)) > 0)
		for (i = 0; i < n; i += r)
			if ((r = write(to, b + i, n - i)) <= 0)
				return -1;
	return n;
}

/* ---- signals ---- */
sig_t sighand[NSIG];
void sigtramp(void);
int ssig(int, unsigned);
sig_t signal(int sig, sig_t f)
{
	sig_t old;
	int k;
	if (sig < 1 || sig >= NSIG)
		return (sig_t)-1;
	old = sighand[sig];
	if (f != SIG_DFL && f != SIG_IGN)
		sighand[sig] = f;
	k = ssig(sig, f == SIG_DFL ? 0 : f == SIG_IGN ? 1 : (unsigned)sigtramp);
	return k == 0 ? SIG_DFL : k == 1 ? SIG_IGN : old;
}

/* ---- time ---- */
char *timestr(long t)
{
	static char b[32];
	static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	static const char dow[] = "ThuFriSatSunMonTueWed";
	static const char mlen[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	long d = t / 86400, s = t % 86400;
	int y = 1970, m = 0, len, w = (int)(d % 7), h = (int)(s / 3600), i, v;
	char *p = b;
	while (d >= (len = y % 4 ? 365 : 366))	/* valid 1970-2099 */
		d -= len, y++;
	while (d >= (len = mlen[m] + (m == 1 && y % 4 == 0)))
		d -= len, m++;
	s %= 3600;
	for (i = 0; i < 3; i++) *p++ = dow[w * 3 + i];
	*p++ = ' ';
	for (i = 0; i < 3; i++) *p++ = mon[m * 3 + i];
	*p++ = ' ';
	v = (int)d + 1; *p++ = v < 10 ? ' ' : '0' + v / 10; *p++ = '0' + v % 10;
	*p++ = ' ';
	*p++ = '0' + h / 10; *p++ = '0' + h % 10; *p++ = ':';
	v = (int)(s / 60); *p++ = '0' + v / 10; *p++ = '0' + v % 10; *p++ = ':';
	v = (int)(s % 60); *p++ = '0' + v / 10; *p++ = '0' + v % 10;
	*p++ = ' ';
	*p++ = '0' + y / 1000; *p++ = '0' + y / 100 % 10;
	*p++ = '0' + y / 10 % 10; *p++ = '0' + y % 10;
	*p = 0;
	return b;
}
