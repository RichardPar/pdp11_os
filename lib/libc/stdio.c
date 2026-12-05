/* Standard I/O. */
#include <libc.h>
#include <ctype.h>

#define RD 1
#define WR 2
#define ATEOF 4
#define ERR 010
#define OWNBUF 020	/* malloc'd: freed by fclose */
#define USED 040
#define OUT 0100	/* the buffer holds output; if not, what was read */

struct FILE {
	int fd;
	u8 flags, mode;	/* mode: _IOFBF, _IOLBF, _IONBF; 0377 not yet decided */
	char *b;
	int size, n, i;	/* reading: n bytes in b, next at i; writing: n bytes held */
	int ungot;
};

static char inbuf[256], outbuf[256];
static FILE iob[FOPEN_MAX] = {
	{ 0, RD | USED, 0377, inbuf, sizeof inbuf, 0, 0, -1 },
	{ 1, WR | USED, 0377, outbuf, sizeof outbuf, 0, 0, -1 },
	{ 2, WR | USED, _IONBF, 0, 0, 0, 0, -1 },
};
FILE *stdin = &iob[0], *stdout = &iob[1], *stderr = &iob[2];

static int wflush(FILE *f)
{
	int i, r;
	for (i = 0; i < f->n; i += r)
		if ((r = write(f->fd, f->b + i, f->n - i)) <= 0) {
			f->flags |= ERR;
			f->n = 0;
			return EOF;
		}
	f->n = 0;
	return 0;
}

/* give back what was read ahead; -1 if the file cannot seek */
static int unread(FILE *f)
{
	if (f->n > f->i && lseek(f->fd, -(long)(f->n - f->i), SEEK_CUR) < 0)
		return -1;
	f->n = f->i = 0;
	f->ungot = -1;
	return 0;
}

static void flushall(void) { fflush(0); }
int isatty(int fd) { return gtty(fd) >= 0; }

static void decide(FILE *f)
{
	__stdio_flush = flushall;
	if (f->mode == 0377)
		f->mode = isatty(f->fd) ? _IOLBF : _IOFBF;
}

int fflush(FILE *f)
{
	int r = 0;
	if (!f) {
		for (f = iob; f < iob + FOPEN_MAX; f++)
			if (f->flags & OUT && f->n && wflush(f))
				r = EOF;
		return r;
	}
	if (f->flags & OUT) {
		f->flags &= ~OUT;
		return wflush(f);
	}
	if (unread(f))		/* a pipe or terminal: the input is lost */
		f->n = f->i = 0, f->ungot = -1;
	return 0;
}
void flush(void) { fflush(stdout); }

int fputc(int c, FILE *f)
{
	if (!(f->flags & WR)) {
		f->flags |= ERR;
		return EOF;
	}
	decide(f);
	/* After reading, put the file where the reader was.  Where that cannot
	 * be done, keep the unread input and write past the buffer. */
	if (f->mode == _IONBF || !f->b || (!(f->flags & OUT) && unread(f))) {
		char ch = c;
		if (write(f->fd, &ch, 1) != 1) {
			f->flags |= ERR;
			return EOF;
		}
		return (unsigned char)c;
	}
	if (f->n == f->size && wflush(f))
		return EOF;
	f->flags |= OUT;
	f->b[f->n++] = c;
	if (f->mode == _IOLBF && c == '\n' && wflush(f))
		return EOF;
	return (unsigned char)c;
}
int putc(int c, FILE *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, stdout); }

int fputs(const char *s, FILE *f)
{
	for (; *s; s++)
		if (fputc(*s, f) == EOF)
			return EOF;
	return 0;
}
int puts(const char *s) { return fputs(s, stdout) == EOF ? EOF : fputc('\n', stdout); }

size_t fwrite(const void *p, size_t size, size_t n, FILE *f)
{
	const char *s = p;
	size_t i, t = size * n;
	for (i = 0; i < t; i++)
		if (fputc(s[i], f) == EOF)
			break;
	return size ? i / size : 0;
}

static int fill(FILE *f)
{
	__stdio_flush = flushall;
	if (f == stdin)
		fflush(stdout);
	if (!f->b) {
		if (!(f->b = malloc(BUFSIZ)))
			return EOF;
		f->size = BUFSIZ;
		f->flags |= OWNBUF;
	}
	f->i = 0;
	f->n = read(f->fd, f->b, f->size);
	if (f->n <= 0) {
		f->flags |= f->n ? ERR : ATEOF;
		f->n = 0;
		return EOF;
	}
	return 0;
}

int fgetc(FILE *f)
{
	int c;
	if (!(f->flags & RD))
		return EOF;
	if (f->flags & OUT && fflush(f))	/* write it before reading */
		return EOF;
	if (f->ungot >= 0) {
		c = f->ungot;
		f->ungot = -1;
		return c;
	}
	if (f->i == f->n && fill(f))
		return EOF;
	return (unsigned char)f->b[f->i++];
}
int getc(FILE *f) { return fgetc(f); }
int getchar(void) { return fgetc(stdin); }
int ungetc(int c, FILE *f)
{
	if (c == EOF || (f->flags & OUT && fflush(f)))
		return EOF;
	f->ungot = (unsigned char)c;
	f->flags &= ~ATEOF;
	return c;
}

char *fgets(char *s, int n, FILE *f)
{
	int i = 0, c = 0;
	while (i < n - 1 && (c = fgetc(f)) != EOF) {
		s[i++] = c;
		if (c == '\n')
			break;
	}
	if (!i)
		return 0;
	s[i] = 0;
	return s;
}

size_t fread(void *p, size_t size, size_t n, FILE *f)
{
	char *s = p;
	size_t i, t = size * n;
	int c;
	for (i = 0; i < t && (c = fgetc(f)) != EOF; i++)
		s[i] = c;
	return size ? i / size : 0;
}

ssize_t getdelim(char **lp, size_t *np, int d, FILE *f)
{
	size_t i = 0;
	int c;
	char *t;
	if (!*lp || !*np) {
		*np = 64;
		if (!(*lp = malloc(*np)))
			return -1;
	}
	while ((c = fgetc(f)) != EOF) {
		if (i + 2 > *np) {
			if (!(t = realloc(*lp, *np * 2)))
				return -1;
			*lp = t;
			*np *= 2;
		}
		(*lp)[i++] = c;
		if (c == d)
			break;
	}
	(*lp)[i] = 0;
	return i ? (ssize_t)i : -1;
}
ssize_t getline(char **lp, size_t *np, FILE *f) { return getdelim(lp, np, '\n', f); }

int feof(FILE *f) { return (f->flags & ATEOF) != 0; }
int ferror(FILE *f) { return (f->flags & ERR) != 0; }
void clearerr(FILE *f) { f->flags &= ~(ATEOF | ERR); }
int fileno(FILE *f) { return f->fd; }

int setvbuf(FILE *f, char *b, int mode, size_t size)
{
	fflush(f);
	f->mode = mode;
	if (b && size) {
		if (f->flags & OWNBUF)
			free(f->b);
		f->flags &= ~OWNBUF;
		f->b = b;
		f->size = size;
	}
	return 0;
}
/* GCC 14's pdp11 back end with -mlra uses r5 here without saving it; a frame
 * pointer of its own stops that */
__attribute__((optimize("no-omit-frame-pointer")))
void setbuf(FILE *f, char *b) { setvbuf(f, b, b ? _IOFBF : _IONBF, BUFSIZ); }

static int flagsof(const char *m)
{
	int o = m[0] == 'r' ? O_RDONLY : O_WRONLY | O_CREAT | (m[0] == 'a' ? O_APPEND : O_TRUNC);
	if (strchr(m, '+'))
		o = (o & ~3) | O_RDWR;
	return o;
}

FILE *fdopen(int fd, const char *m)
{
	FILE *f;
	for (f = iob; f < iob + FOPEN_MAX; f++)
		if (!(f->flags & USED)) {
			memset(f, 0, sizeof *f);
			f->fd = fd;
			f->flags = USED | (m[0] == 'r' || strchr(m, '+') ? RD : 0) |
				   (m[0] != 'r' || strchr(m, '+') ? WR : 0);
			f->mode = 0377;
			f->ungot = -1;
			if (f->flags & WR) {
				if (!(f->b = malloc(BUFSIZ)))
					f->mode = _IONBF;
				else {
					f->size = BUFSIZ;
					f->flags |= OWNBUF;
				}
			}
			return f;
		}
	errno = EMFILE;
	return 0;
}

FILE *fopen(const char *path, const char *m)
{
	int fd = open(path, flagsof(m), 0666);
	FILE *f;
	if (fd < 0)
		return 0;
	if (!(f = fdopen(fd, m)))
		close(fd);
	return f;
}

int fclose(FILE *f)
{
	int r = fflush(f);
	if (close(f->fd) < 0)
		r = EOF;
	if (f->flags & OWNBUF)
		free(f->b);
	if (f >= iob + 3)
		f->flags = 0;
	else {
		f->flags &= ~(RD | WR);
		f->b = 0;
	}
	return r;
}

FILE *freopen(const char *path, const char *m, FILE *f)
{
	int fd;
	fflush(f);
	close(f->fd);
	if ((fd = open(path, flagsof(m), 0666)) < 0)
		return 0;
	if (fd != f->fd) {
		dup2(fd, f->fd);
		close(fd);
	}
	f->flags = (f->flags & (USED | OWNBUF)) | (m[0] == 'r' || strchr(m, '+') ? RD : 0) |
		   (m[0] != 'r' || strchr(m, '+') ? WR : 0);
	f->n = f->i = 0;
	return f;
}

int fseek(FILE *f, long off, int whence)
{
	if (fflush(f))
		return -1;
	f->flags &= ~ATEOF;
	return lseek(f->fd, off, whence) < 0 ? -1 : 0;
}
long ftell(FILE *f)
{
	long p = lseek(f->fd, 0L, SEEK_CUR);
	if (p < 0)
		return p;
	return f->flags & OUT ? p + f->n : p - (f->n - f->i) - (f->ungot >= 0);
}
void rewind(FILE *f) { fseek(f, 0L, SEEK_SET); clearerr(f); }

int remove(const char *p) { return unlink(p) < 0 && rmdir(p) < 0 ? -1 : 0; }
int rename(const char *a, const char *b)
{
	unlink(b);
	if (link(a, b) < 0)
		return -1;
	return unlink(a);
}

/* ---- formatted output ---- */

struct sink {
	FILE *f;
	int fd;		/* f == 0 and fd >= 0: to a descriptor, through b */
	char *s;
	size_t room;
	int count, n;
	char b[64];
};

static void put(struct sink *o, int c)
{
	o->count++;
	if (o->f)
		fputc(c, o->f);
	else if (o->fd >= 0) {
		o->b[o->n++] = c;
		if (o->n == sizeof o->b) {
			write(o->fd, o->b, o->n);
			o->n = 0;
		}
	} else if (o->room > 1) {
		*o->s++ = c;
		o->room--;
	}
}

/* %[-+ #0][width|*][.prec|.*][hh|h|l|ll|z|j|t]{d,i,u,o,x,X,c,s,p,n,%}.
 * Floating point is not printed: e, f and g give "?". */
static void fmt(struct sink *o, const char *f, va_list ap)
{
	for (; *f; f++) {
		char b[24];
		const char *s = b, *pre = "";
		int left = 0, plus = 0, space = 0, alt = 0, zero = 0, w = 0, prec = -1, l = 0, i, n, z;
		unsigned long v;
		if (*f != '%') {
			put(o, *f);
			continue;
		}
		for (;; f++) {
			if (f[1] == '-') left = 1;
			else if (f[1] == '+') plus = 1;
			else if (f[1] == ' ') space = 1;
			else if (f[1] == '#') alt = 1;
			else if (f[1] == '0') zero = 1;
			else break;
		}
		f++;
		if (*f == '*') {
			if ((w = va_arg(ap, int)) < 0)
				left = 1, w = -w;
			f++;
		} else
			while (*f >= '0' && *f <= '9')
				w = w * 10 + *f++ - '0';
		if (*f == '.') {
			f++;
			if (*f == '*') {
				prec = va_arg(ap, int);
				f++;
			} else
				for (prec = 0; *f >= '0' && *f <= '9'; f++)
					prec = prec * 10 + *f - '0';
		}
		for (;; f++)
			if (*f == 'l')
				l++;
			else if (*f != 'h' && *f != 'z' && *f != 'j' && *f != 't' && *f != 'L')
				break;
		switch (*f) {
		case 0:
			return;
		case 's':
			if (!(s = va_arg(ap, char *)))
				s = "(null)";
			break;
		case 'c':
			b[0] = va_arg(ap, int);
			b[1] = 0;
			n = 1;
			goto out;
		case 'n':
			*va_arg(ap, int *) = o->count;
			continue;
		case 'e': case 'f': case 'g': case 'E': case 'G':
			(void)va_arg(ap, double);
			s = "?";
			break;
		case 'd': case 'i': case 'u': case 'o': case 'x': case 'X': case 'p': {
			int base = *f == 'o' ? 8 : *f == 'x' || *f == 'X' || *f == 'p' ? 16 : 10;
			const char *dig = *f == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
			if (*f == 'p') {
				v = (unsigned)va_arg(ap, void *);
				pre = "0x";
			} else if (*f == 'd' || *f == 'i') {
				long d = l > 1 ? (long)va_arg(ap, long long) : l ? va_arg(ap, long) : va_arg(ap, int);
				if (d < 0)
					pre = "-", v = -(unsigned long)d;
				else {
					v = d;
					pre = plus ? "+" : space ? " " : "";
				}
			} else
				v = l > 1 ? (unsigned long)va_arg(ap, unsigned long long) :
				    l ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
			if (alt && v && base == 16)
				pre = *f == 'X' ? "0X" : "0x";
			i = sizeof b;
			b[--i] = 0;
			if (v || prec)
				do
					b[--i] = dig[(int)(v % base)];
				while (v /= base);
			for (n = sizeof b - 1 - i; n < prec && i > 1; n++)
				b[--i] = '0';
			if (alt && base == 8 && b[i] != '0')
				b[--i] = '0';
			s = b + i;
			n = sizeof b - 1 - i;
			goto num;
		}
		default:		/* %% and the unknown */
			b[0] = *f;
			b[1] = 0;
			n = 1;
			goto out;
		}
		for (n = 0; (prec < 0 || n < prec) && s[n]; n++)
			;
		goto out;
num:
		z = strlen(pre);
		if (zero && !left && prec < 0) {
			for (i = 0; i < z; i++)
				put(o, pre[i]);
			for (i = n + z; i < w; i++)
				put(o, '0');
			for (i = 0; i < n; i++)
				put(o, s[i]);
			continue;
		}
		if (!left)
			for (i = n + z; i < w; i++)
				put(o, ' ');
		for (i = 0; i < z; i++)
			put(o, pre[i]);
		for (i = 0; i < n; i++)
			put(o, s[i]);
		if (left)
			for (i = n + z; i < w; i++)
				put(o, ' ');
		continue;
out:
		if (!left)
			for (i = n; i < w; i++)
				put(o, ' ');
		for (i = 0; i < n; i++)
			put(o, s[i]);
		if (left)
			for (i = n; i < w; i++)
				put(o, ' ');
	}
}

int vfprintf(FILE *f, const char *fm, va_list ap)
{
	struct sink o;
	decide(f);
	if (f->mode == _IONBF && f->flags & WR)	/* stderr: one write */
		return vdprintf(f->fd, fm, ap);
	o.f = f;
	o.count = 0;
	fmt(&o, fm, ap);
	return ferror(f) ? -1 : o.count;
}
int vprintf(const char *fm, va_list ap) { return vfprintf(stdout, fm, ap); }
int vdprintf(int fd, const char *fm, va_list ap)
{
	struct sink o;
	o.f = 0;
	o.fd = fd;
	o.count = o.n = 0;
	fmt(&o, fm, ap);
	if (o.n)
		write(fd, o.b, o.n);
	return o.count;
}
int vsnprintf(char *s, size_t n, const char *fm, va_list ap)
{
	struct sink o;
	o.f = 0;
	o.fd = -1;
	o.s = s;
	o.room = n;
	o.count = 0;
	fmt(&o, fm, ap);
	if (n)
		*o.s = 0;
	return o.count;
}
int vsprintf(char *s, const char *fm, va_list ap) { return vsnprintf(s, 32767, fm, ap); }

int printf(const char *fm, ...)
{
	va_list ap;
	int r;
	va_start(ap, fm);
	r = vfprintf(stdout, fm, ap);
	va_end(ap);
	return r;
}
int fprintf(FILE *f, const char *fm, ...)
{
	va_list ap;
	int r;
	va_start(ap, fm);
	r = vfprintf(f, fm, ap);
	va_end(ap);
	return r;
}
int dprintf(int fd, const char *fm, ...)
{
	va_list ap;
	int r;
	va_start(ap, fm);
	r = vdprintf(fd, fm, ap);
	va_end(ap);
	return r;
}
/* This system's: stdout is written first. */
int fdprintf(int fd, const char *fm, ...)
{
	va_list ap;
	int r;
	fflush(stdout);
	va_start(ap, fm);
	r = vdprintf(fd, fm, ap);
	va_end(ap);
	return r;
}
int sprintf(char *s, const char *fm, ...)
{
	va_list ap;
	int r;
	va_start(ap, fm);
	r = vsnprintf(s, 32767, fm, ap);
	va_end(ap);
	return r;
}
int snprintf(char *s, size_t n, const char *fm, ...)
{
	va_list ap;
	int r;
	va_start(ap, fm);
	r = vsnprintf(s, n, fm, ap);
	va_end(ap);
	return r;
}

void perror(const char *s)
{
	if (s && *s)
		fprintf(stderr, "%s: %s\n", s, strerror(errno));
	else
		fprintf(stderr, "%s\n", strerror(errno));
}

