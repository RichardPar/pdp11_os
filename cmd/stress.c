/* Kernel exerciser used by the tests: fork, pipes, files, memory, faults. */
#include <libc.h>

static volatile int got;
static void on(int s) { got = s; }
static void die(const char *s) { fdprintf(2, "FAIL %s (%s)\n", s, strerror(errno)); exit(1); }

static int childsig(int what)
{
	int st, p = fork();
	if (p == 0) {
		if (what == 0)
			*(volatile int *)0157776 = 1;	/* unmapped data */
		else
			__asm__ volatile ("halt");	/* privileged */
		_exit(0);
	}
	while (wait(&st) != p)
		;
	return st & 0177;
}

/* a stream open both ways: the buffer holds input or output, never both */
static void update(const char *name)
{
	char b[8];
	int i;
	FILE *f = fopen(name, "w+");

	if (!f)
		die("fopen w+");
	for (i = 0; i < 2000; i++)
		fputc('a' + i % 26, f);
	if (fseek(f, 0L, SEEK_SET) || fread(b, 1, 4, f) != 4 || memcmp(b, "abcd", 4))
		die("read after write");
	if (fseek(f, 1000L, SEEK_SET) || ftell(f) != 1000 || fgetc(f) != 'a' + 1000 % 26)
		die("seek after read");
	fputs("XY", f);			/* with no seek between */
	if (ftell(f) != 1003)
		die("ftell after write");
	if (fgetc(f) != 'a' + 1003 % 26)
		die("read after write, no seek");
	if (fseek(f, -4L, SEEK_CUR) || fread(b, 1, 4, f) != 4 || memcmp(b + 1, "XY", 2) ||
	    b[0] != 'a' + 1000 % 26 || b[3] != 'a' + 1003 % 26)
		die("seek back");
	if (fclose(f) || !(f = fopen(name, "r+")))
		die("reopen");
	for (i = 0; i < 2000; i++)
		if (fgetc(f) != (i == 1001 ? 'X' : i == 1002 ? 'Y' : 'a' + i % 26))
			die("file changed");
	if (fgetc(f) != EOF)
		die("file grew");
	fclose(f);
	unlink(name);
}

int main(void)
{
	static char buf[512];
	char name[16];
	int p[2], i, j, st, fd, n, sum = 0;
	unsigned total = 0;
	long sz;

	for (i = 0; i < 100; i++) {		/* process turnover */
		if ((n = fork()) < 0)
			die("fork");
		if (n == 0)
			_exit(i & 127);
		if (wait(&st) != n || st != (i & 127) << 8)
			die("wait");
	}
	if (pipe(p) < 0 || (n = fork()) < 0)	/* 60000 bytes through a pipe */
		die("pipe");
	if (n == 0) {
		close(p[0]);
		for (i = 0; i < 512; i++)
			buf[i] = i;
		for (i = 0; i < 120; i++)
			if (write(p[1], buf, 500) != 500)
				_exit(1);
		_exit(0);
	}
	close(p[1]);
	while ((n = read(p[0], buf, 512)) > 0)
		for (i = 0; i < n; i++, total++)
			if ((buf[i] & 0377) != (total % 500 & 0377))
				die("pipe data");
	wait(&st);
	if (total != 60000u || st)
		die("pipe count");
	close(p[0]);
	for (i = 0; i < 12; i++) {		/* private growing memory */
		if ((n = fork()) < 0)
			die("fork2");
		if (n == 0) {
			static char end[2];
			unsigned top = (unsigned)end + 8192;
			char *m = (char *)top;
			if (brk(m + 20000) < 0)
				_exit(2);
			for (j = 0; j < 20000; j++)
				m[j] = j + i;
			sleep(1);
			for (j = 0; j < 20000; j++)
				if (m[j] != (char)(j + i))
					_exit(3);
			_exit(0);
		}
	}
	for (i = 0; i < 12; i++) {
		if (wait(&st) < 0)
			die("wait2");
		sum |= st;
	}
	if (sum)
		die("memory");
	strcpy(name, "/tmp/sXXXXX");		/* 150 KB: double indirect */
	for (i = 0, n = getpid(); i < 5; i++, n /= 10)
		name[6 + i] = '0' + n % 10;
	if ((fd = open(name, O_RDWR | O_CREAT | O_EXCL, 0600)) < 0)
		die("create");
	for (i = 0; i < 300; i++) {
		memset(buf, i, 512);
		if (write(fd, buf, 512) != 512)
			die("write");
	}
	if ((sz = lseek(fd, 0L, 2)) != 153600L)
		die("size");
	for (i = 299; i >= 0; i--) {
		lseek(fd, i * 512L, 0);
		if (read(fd, buf, 512) != 512 || buf[0] != (char)i || buf[511] != (char)i)
			die("read back");
	}
	close(fd);
	if (unlink(name) < 0)
		die("unlink");
	update(name);
	if (childsig(0) != SIGSEGV)
		die("segv");
	if (childsig(1) != SIGBUS && childsig(1) != SIGILL)
		die("halt");
	signal(SIGALRM, on);
	alarm(1);
	if (pause() != -1 || errno != EINTR || got != SIGALRM)
		die("signal");
	errno = 0;
	if (read(0, (void *)0157000, 10) != -1 || errno != EFAULT)
		die("efault");
	printf("stress: all passed\n");
	return 0;
}
