/* head, tail [-n N | -N] [file...].  tail keeps the last 30000 bytes. */
#include <libc.h>
#define CAP 30000u

static char *b;			/* above the program: exec limits the data size */
extern char end[];

static void put(const char *p, unsigned n)
{
	int k;
	while (n && (k = write(1, p, n > 512 ? 512 : n)) > 0)
		p += k, n -= k;
}
static void head(int fd, long n)
{
	int k, i;
	while (n > 0 && (k = read(fd, b, 512)) > 0) {
		for (i = 0; i < k && n > 0; i++)
			n -= b[i] == '\n';
		put(b, i);
	}
}
static void tail(int fd, long n)
{
	unsigned at = 0, len = 0, i;
	long sz;
	int k;
	/* a ring; start near the end when the input can seek */
	if ((sz = lseek(fd, 0L, 2)) >= 0)
		lseek(fd, sz > (long)CAP ? sz - (long)CAP : 0L, 0);
	while ((k = read(fd, b + at, CAP - at < 512 ? CAP - at : 512)) > 0) {
		at += k;
		len = len + k > CAP ? CAP : len + k;
		if (at == CAP)
			at = 0;
	}
	if (!len || n <= 0)
		return;
	at = at >= len ? at - len : at + (CAP - len);	/* oldest byte */
	for (i = len - 1; i > 0; i--)		/* not the final newline */
		if (b[at + (i - 1) >= CAP ? at + (i - 1) - CAP : at + (i - 1)] == '\n' && !--n)
			break;
	at = at + i >= CAP ? at + i - CAP : at + i;
	len -= i;
	if (at + len > CAP) {
		put(b + at, CAP - at);
		len -= CAP - at;
		at = 0;
	}
	put(b + at, len);
}

int main(int argc, char **argv)
{
	int t = !strcmp(basename(argv[0]), "tail"), i = 1, fd, rc = 0, many;
	long n = 10;

	b = end;
	if (brk(end + (t ? CAP : 512)) < 0) {
		perror(argv[0]);
		return 1;
	}

	if (i < argc && argv[i][0] == '-' && argv[i][1]) {
		char *p = argv[i++] + 1;
		if (*p == 'n' && !*++p)
			p = i < argc ? argv[i++] : "";
		n = atol(p);
		if (*p < '0' || *p > '9') {
			fdprintf(2, "usage: %s [-n lines] [file...]\n", basename(argv[0]));
			return 1;
		}
	}
	many = argc - i > 1;
	do {
		fd = 0;
		if (i < argc && (fd = open(argv[i], O_RDONLY)) < 0) {
			perror(argv[i]);
			rc = 1;
			continue;
		}
		if (many) {
			printf("==> %s <==\n", argv[i]);
			flush();
		}
		if (t)
			tail(fd, n);
		else
			head(fd, n);
		if (fd)
			close(fd);
	} while (++i < argc);
	return rc;
}
