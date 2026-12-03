#include <libc.h>

int errno;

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
unsigned strlen(const char *s) { const char *p = s; while (*p) p++; return p - s; }
int strcmp(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return (*a & 0377) - (*b & 0377);
}
int strncmp(const char *a, const char *b, unsigned n)
{
	for (; n; n--, a++, b++)
		if (*a != *b || !*a)
			return (*a & 0377) - (*b & 0377);
	return 0;
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
char *strncpy(char *d, const char *s, unsigned n)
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

/* ---- output ---- */
static struct out { int fd, n; char b[256]; } so = { 1, 0, {0} };

static void oflush(struct out *o)
{
	int i, r;
	for (i = 0; i < o->n; i += r)
		if ((r = write(o->fd, o->b + i, o->n - i)) <= 0)
			break;
	o->n = 0;
}
static void oput(struct out *o, int c)
{
	if (o->n == sizeof o->b)
		oflush(o);
	o->b[o->n++] = c;
}
void putchar(int c) { oput(&so, c); }
void flush(void) { oflush(&so); }
void exit(int c) { flush(); _exit(c); }

/* %[-][0][width][l]{d,u,o,x,s,c,%} and %.Ns */
static void fmt(struct out *o, const char *f, va_list ap)
{
	for (; *f; f++) {
		char b[14];
		const char *s = b;
		int left = 0, pad = ' ', w = 0, prec = 32767, l = 0, i, n;
		unsigned long v;
		if (*f != '%') {
			oput(o, *f);
			continue;
		}
		f++;
		if (*f == '-')
			left = 1, f++;
		if (*f == '0')
			pad = '0', f++;
		while (*f >= '0' && *f <= '9')
			w = w * 10 + *f++ - '0';
		if (*f == '.')
			for (prec = 0, f++; *f >= '0' && *f <= '9'; f++)
				prec = prec * 10 + *f - '0';
		if (*f == 'l')
			l = 1, f++;
		if (*f == 's')
			s = va_arg(ap, char *);
		else if (*f == 'c' || *f == '%') {
			b[0] = *f == 'c' ? va_arg(ap, int) : '%';
			b[1] = 0;
		} else {
			int neg = 0, base = *f == 'o' ? 8 : *f == 'x' ? 16 : 10;
			if (*f == 'd') {
				long d = l ? va_arg(ap, long) : va_arg(ap, int);
				if (d < 0)
					neg = 1, d = -d;
				v = d;
			} else
				v = l ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
			i = sizeof b;
			b[--i] = 0;
			do
				b[--i] = "0123456789abcdef"[(int)(v % base)];
			while (v /= base);
			if (neg)
				b[--i] = '-';
			s = b + i;
		}
		for (n = 0; n < prec && s[n]; n++)
			;
		if (!left)
			for (i = n; i < w; i++)
				oput(o, pad);
		for (i = 0; i < n; i++)
			oput(o, s[i]);
		if (left)
			for (i = n; i < w; i++)
				oput(o, ' ');
	}
}
int printf(const char *f, ...)
{
	va_list ap;
	va_start(ap, f);
	fmt(&so, f, ap);
	va_end(ap);
	return 0;
}
int fprintf(int fd, const char *f, ...)
{
	struct out o;
	va_list ap;
	flush();
	o.fd = fd;
	o.n = 0;
	va_start(ap, f);
	fmt(&o, f, ap);
	va_end(ap);
	oflush(&o);
	return 0;
}

const char *strerror(int e)
{
	static const struct { int e; const char *s; } t[] = {
		{ EPERM, "not permitted" }, { ENOENT, "no such file or directory" },
		{ ESRCH, "no such process" }, { EINTR, "interrupted" },
		{ EIO, "I/O error" }, { E2BIG, "argument list too long" },
		{ ENOEXEC, "not executable format" }, { EBADF, "bad file descriptor" },
		{ ECHILD, "no children" }, { EAGAIN, "too many processes" },
		{ ENOMEM, "not enough memory" }, { EACCES, "permission denied" },
		{ EFAULT, "bad address" }, { EBUSY, "busy" }, { EEXIST, "file exists" },
		{ ENODEV, "no such device" }, { ENOTDIR, "not a directory" },
		{ EISDIR, "is a directory" }, { EINVAL, "invalid argument" },
		{ ENFILE, "system file table full" }, { EMFILE, "too many open files" },
		{ ENOTTY, "not a terminal" }, { ETXTBSY, "program is running" },
		{ EFBIG, "file too large" }, { ENOSPC, "disk full" },
		{ ENXIO, "drive not ready" }, { EXDEV, "different disk" },
		{ EROFS, "write protected" }, { EPIPE, "broken pipe" }, { EUCLEAN, "not unmounted cleanly; run fsck -y on it" }, { ENOTEMPTY, "directory not empty" },
	};
	unsigned i;
	for (i = 0; i < sizeof t / sizeof t[0]; i++)
		if (t[i].e == e)
			return t[i].s;
	return "unknown error";
}
void perror(const char *s) { fprintf(2, "%s: %s\n", s, strerror(errno)); }

/* ---- input ---- */
int getline(int fd, char *b, int max)
{
	int n = 0, r;
	char c;
	flush();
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
	char b[512];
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
char *ctime(long t)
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
