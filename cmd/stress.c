/* Kernel exerciser used by the tests: fork, pipes, files, memory, faults. */
#include <libc.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/dnreq.h>
#include <netdnet/dn.h>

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

/* "stress dnet": a burst over a DECnet link from this node to itself, more than
 * dnetd queues, to a reader that starts late.  All of it must come with nothing
 * else happening on the link; and if the sender closes at once, so must the end. */
#define BURST 8000
static void burst(int type, int hold)
{
	static char m[500], r[1500];
	struct sockaddr_dn sa;
	struct dninfo d;
	struct pollfd p;
	int l, s, n, i, got = 0, kid, st;

	memset(&sa, 0, sizeof sa);
	sa.sdn_family = AF_DECnet;
	sa.sdn_objnum = 200;
	if ((l = socket(AF_DECnet, type, DNPROTO_NSP)) < 0 ||
	    bind(l, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(l, 1) < 0)
		die("listen (is dnetd running?)");
	if ((kid = fork()) < 0)
		die("fork");
	if (kid == 0) {
		if ((s = accept(l, 0, 0)) < 0)
			_exit(1);
		close(l);
		for (i = 0; i < BURST; i += sizeof m) {
			for (n = 0; n < (int)sizeof m; n++)
				m[n] = (i + n) % 251;
			if (write(s, m, sizeof m) != sizeof m)
				die("the burst's write");
		}
		if (hold)
			sleep(60);
		_exit(0);
	}
	close(l);
	if (dnet_info(&d) < 0 || (s = socket(AF_DECnet, type, DNPROTO_NSP)) < 0)
		die("dnet");
	sa.sdn_add.a_len = 2;
	sa.sdn_add.a_addr[0] = d.addr;
	sa.sdn_add.a_addr[1] = d.addr >> 8;
	if (connect(s, (struct sockaddr *)&sa, sizeof sa) < 0)
		die("connect");
	sleep(2);
	p.fd = s;
	p.events = POLLIN;
	for (;;) {
		if (hold && got == BURST)
			break;
		if (poll(&p, 1, 20000) <= 0) {
			printf("%s, %s: %d of %d bytes\n", type == SOCK_STREAM ? "stream" : "messages",
			       hold ? "left open" : "closed", got, BURST);
			kill(kid, SIGKILL);
			die(got == BURST ? "the link never closed" : "the burst stuck");
		}
		if ((n = read(s, r, sizeof r)) <= 0)
			break;
		for (i = 0; i < n; i++, got++)
			if ((r[i] & 0377) != got % 251)
				die("the burst's data");
	}
	if (got != BURST) {
		i = n < 0 ? errno : 0;
		st = 0;
		waitnb(&st);
		printf("%s, %s: %d of %d bytes, then %d (%s); the sender's status %o\n",
		       type == SOCK_STREAM ? "stream" : "messages", hold ? "left open" : "closed",
		       got, BURST, n, strerror(i), st);
		die("the burst was cut short");
	}
	close(s);
	kill(kid, SIGKILL);
	while (wait(&st) != kid)
		;
}

/* "stress big dir": a file with a block at each edge of the direct, indirect,
 * double and triple indirect blocks, and the last there can be. */
static int big(const char *dir)
{
	static const long at[] = { 0, 8, 9, 136, 137, 264, 265, 16520, 16521, 16522, 16648, 16649,
		32904, 32905, 100000, 2113672 };
	char name[64], b[16], w[16];
	struct dfree d0, d1;
	struct stat st;
	int fd, i, n = sizeof at / sizeof at[0];

	sprintf(name, "%.40s/big%05d", dir, getpid());
	if (stat(dir, &st) < 0 || getdf(st.st_dev, &d0) < 0)
		die("getdf");
	if ((fd = open(name, O_RDWR | O_CREAT | O_EXCL, 0600)) < 0)
		die("create big");
	for (i = 0; i < n; i++) {
		memset(w, 0, sizeof w);
		sprintf(w, "block %ld", at[i]);
		if (lseek(fd, at[i] * 512 + 496, SEEK_SET) < 0 || write(fd, w, 16) != 16)
			die("write big");
	}
	if (fstat(fd, &st) < 0 || st.st_size != 1082200576L)
		die("size of big");
	if (write(fd, w, 16) != -1 || errno != EFBIG)
		die("past the biggest");
	for (i = 0; i < n; i++) {
		memset(w, 0, sizeof w);
		sprintf(w, "block %ld", at[i]);
		if (lseek(fd, at[i] * 512 + 496, SEEK_SET) < 0 || read(fd, b, 16) != 16 || memcmp(b, w, 16))
			die("read big");
	}
	for (i = 0; i < 16; i++)
		w[i] = 0;
	if (lseek(fd, 50000L * 512, SEEK_SET) < 0 || read(fd, b, 16) != 16 || memcmp(b, w, 16))
		die("a hole");
	close(fd);
	if ((fd = open(name, O_RDWR | O_TRUNC)) < 0 || fstat(fd, &st) < 0 || st.st_size || read(fd, b, 1) != 0)
		die("truncate big");
	close(fd);
	if (unlink(name) < 0 || stat(dir, &st) < 0 || getdf(st.st_dev, &d1) < 0 || d0.nfree != d1.nfree)
		die("space of big");
	printf("stress: big file passed\n");
	return 0;
}

#define NFD 32		/* the kernel's NOFILE */

/* Process k's file i, for writing (its name is also its contents). */
static void fname(char *s, int k, int i)
{
	sprintf(s, "/tmp/o%05d%c%02d", getpid(), 'a' + k, i);
}

/* Open every descriptor left on a different file, each long enough to need
 * an indirect block if big; check them through a child's copies; remove them.
 * Returns how many there were. */
static int files(int k, int big)
{
	char name[24], b[24];
	int fd[NFD], n, i, st, p;

	for (n = 0;; n++) {
		fname(name, k, n);
		if ((i = open(name, O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0)
			break;
		if (n == NFD)
			die("too many descriptors");
		fd[n] = i;
		if (write(i, name, sizeof name) != sizeof name ||
		    (big && (lseek(i, 5000L, SEEK_SET) != 5000 || write(i, name, sizeof name) != sizeof name)))
			die("write one of many");
	}
	if (errno != EMFILE)
		die("open many");
	unlink(name);		/* O_CREAT made it before there was no descriptor */
	if ((p = fork()) < 0)
		die("fork with files");
	if (p == 0) {
		for (i = 0; i < n; i++) {
			fname(name, k, i);
			sprintf(name + 6, "%05d%c%02d", getppid(), 'a' + k, i);
			if (lseek(fd[i], big ? 5000L : 0L, SEEK_SET) < 0 ||
			    read(fd[i], b, sizeof b) != sizeof b || strcmp(b, name))
				_exit(1);
			close(fd[i]);
		}
		_exit(0);
	}
	while (wait(&st) != p)
		;
	if (st)
		die("many files, in a child");
	if (big)
		sleep(5);		/* while the others have theirs */
	for (i = 0; i < n; i++) {
		if (lseek(fd[i], 0L, SEEK_SET) || read(fd[i], b, sizeof b) != sizeof b)
			die("many files");
		fname(name, k, i);
		if (strcmp(b, name) || close(fd[i]) || unlink(name))
			die("many files, at the end");
	}
	return n;
}

/* "stress inodes": children fill the kernel's inode table; what is said then. */
static int fill(void)
{
	char name[24];
	int i, j, e = 0, st, p[2];

	if (pipe(p) < 0)
		die("pipe");
	for (i = 0; i < 8; i++)
		if (fork() == 0) {
			for (j = 0; j < NFD; j++) {
				fname(name, i, j);
				if (open(name, O_RDWR | O_CREAT | O_EXCL, 0600) < 0)
					break;
			}
			e = errno;
			if (e != EMFILE)
				write(p[1], &e, sizeof e);
			sleep(5);
			while (j-- > 0) {
				close(j + 5);	/* 0-2 and the pipe come first */
				fname(name, i, j);
				unlink(name);
			}
			_exit(0);
		}
	close(p[1]);
	for (j = 0; read(p[0], &i, sizeof i) == sizeof i; j++)
		if (i != ENFILE)
			e = i;
	while (wait(&st) > 0)
		;
	errno = e;
	if (e || !j)
		die("full inode table");
	printf("stress: inode table full, %s\n", strerror(ENFILE));
	return 0;
}

/* "stress files": more files at once than one process can have. */
static int many(void)
{
	struct minfo m;
	int i, st, bad = 0;

	for (i = 0; i < 5; i++)
		if (fork() == 0)
			_exit(files(i, 1) < NFD - 4);
	sleep(3);
	getmem(&m);
	for (i = 0; i < 5; i++) {
		if (wait(&st) < 0)
			die("wait many");
		bad |= st;
	}
	printf("stress: %u files and %u inodes in use\n", m.files, m.inodes);
	if (bad)
		die("many files in many processes");
	return 0;
}

int main(int argc, char **argv)
{
	static char buf[512];
	char name[16];
	int p[2], i, j, st, fd, n, sum = 0;
	unsigned total = 0;
	long sz;

	if (argc > 1 && !strcmp(argv[1], "files"))
		return many();
	if (argc > 1 && !strcmp(argv[1], "dnet")) {
		for (i = 0; i < 4; i++)
			if (argc < 3 || atoi(argv[2]) == i)
				burst(i & 2 ? SOCK_SEQPACKET : SOCK_STREAM, !(i & 1));
		printf("stress: dnet passed\n");
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "big"))
		return big(argc > 2 ? argv[2] : "/tmp");
	if (argc > 1 && !strcmp(argv[1], "inodes"))
		return fill();
	if (files(0, 0) < NFD - 4)
		die("few descriptors");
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
