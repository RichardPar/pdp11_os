/* <unistd.h>, <time.h> and the like, over this system's calls. */
#include <libc.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <sys/utsname.h>

int execvp(const char *file, char *const *argv)
{
	char b[128];
	const char *p, *e;
	size_t n;
	if (strchr(file, '/'))
		return execve(file, argv, environ);
	if (!(p = getenv("PATH")))
		p = "/bin:/etc";
	for (;; p = e + 1) {
		e = strchr(p, ':');
		n = e ? (size_t)(e - p) : strlen(p);
		if (n + strlen(file) + 2 <= sizeof b) {
			memcpy(b, p, n);
			b[n] = 0;
			if (n)
				strcat(b, "/");
			strcat(b, file);
			execve(b, argv, environ);
			if (errno != ENOENT && errno != ENOTDIR && errno != EACCES)
				return -1;
		}
		if (!e)
			return -1;
	}
}
int execl(const char *path, const char *a, ...) { return execve(path, (char *const *)&a, environ); }
int execlp(const char *file, const char *a, ...) { return execvp(file, (char *const *)&a); }

/* The name in /dev of terminal minor m: console, tty0-tty7 (the DZ11),
 * ttyS1-ttyS3 (more KL11s), ttyp0 and up (pseudo-terminals). */
char *ttyline(unsigned m, char *b)
{
	const char *p = m == 0 ? "console" : m < 9 ? "tty" : m < 12 ? "ttyS" : "ttyp";
	unsigned n = m < 9 ? m - 1 : m < 12 ? m - 8 : m - 12;
	char d[6], *q = d + sizeof d;
	strcpy(b, p);
	if (m) {
		*--q = 0;
		do
			*--q = '0' + n % 10;
		while (n /= 10);
		strcat(b, q);
	}
	return b;
}

/* The disk block of a disk's file system block 0: 256, but a cartridge's own first. */
int fsbase(int fd)
{
	struct stat s;
	return fstat(fd, &s) == 0 && S_ISCHR(s.st_mode) && s.st_rdev >> 8 == 3 &&
	       ((s.st_rdev & 0377) == 19 || (s.st_rdev & 0377) == 20) ? 0 : 256;
}

/* Partition n (1-4) of a disk's MBR table, in blocks; 0, or -1 if the disk
 * has no table or no such partition. */
int readpart(int fd, int n, long *start, long *len)
{
	static unsigned char b[512];
	unsigned char *e;
	long at = lseek(fd, 0L, 1);
	int k;
	if (n < 1 || n > 4 || lseek(fd, 0L, 0) < 0)
		return -1;
	e = b + 446 + 16 * (n - 1);
	k = read(fd, b, 512);
	lseek(fd, at, 0);
	if (k != 512 || b[510] != 0x55 || b[511] != 0xaa || !e[4])
		return -1;
	*start = (long)e[8] | (long)e[9] << 8 | (long)e[10] << 16 | (long)e[11] << 24;
	*len = (long)e[12] | (long)e[13] << 8 | (long)e[14] << 16 | (long)e[15] << 24;
	return 0;
}

/* The block after the last the native filesystem may use: the end of
 * partition 1 if there is a table, else of the disk; -1 if not known. */
long fsend(int fd)
{
	long s, n, end = lseek(fd, 0L, 2);
	if (end < 0)
		return -1;
	end /= 512;
	if (!readpart(fd, 1, &s, &n) && s + n < end)
		end = s + n;
	return end;
}

/* Open a disk read-only, or one of its partitions, named as the disk with
 * p1-p4 after it (/dev/rootp2); its first block in *start.  -1 if not. */
int partopen(const char *name, long *start)
{
	char b[32];
	long len;
	int fd, n = strlen(name), p;
	struct stat s;
	*start = 0;
	if (stat(name, &s) == 0 || n < 3 || n >= (int)sizeof b || name[n - 2] != 'p' ||
	    name[n - 1] < '1' || name[n - 1] > '4')
		return open(name, O_RDONLY);
	p = name[n - 1] - '0';
	memcpy(b, name, n - 2);
	b[n - 2] = 0;
	if ((fd = open(b, O_RDONLY)) < 0)
		return -1;
	if (readpart(fd, p, start, &len) < 0) {
		close(fd);
		errno = ENXIO;
		return -1;
	}
	return fd;
}

/* The name in /dev of disk minor m. */
char *diskname(unsigned m, char *b)
{
	strcpy(b, m < 4 ? "rl0" : m < 12 ? "rk0" : m < 19 || m == 21 ? "rp0" : m > 21 ? "ra0" : "tu0");
	b[2] += m < 4 ? m : m < 12 ? m - 4 : m < 19 ? m - 11 : m == 21 ? 0 : m > 21 ? m - 22 : m - 19;
	return b;
}

char *ttyname(int fd)
{
	static char b[16];
	struct stat s;
	if (fstat(fd, &s) < 0 || !S_ISCHR(s.st_mode) || s.st_rdev >> 8 != 1) {
		errno = ENOTTY;
		return 0;
	}
	strcpy(b, "/dev/");
	ttyline(s.st_rdev & 0377, b + 5);
	return b;
}

/* Pseudo-terminals: /dev/ptmx gives any free one. */
int posix_openpt(int flags) { return open("/dev/ptmx", flags); }
int grantpt(int fd) { (void)fd; return 0; }
int unlockpt(int fd) { (void)fd; return 0; }
char *ptsname(int fd)
{
	static char b[16];
	int u = fcntl(fd, F_PTYUNIT);
	if (u < 0)
		return 0;
	strcpy(b, "/dev/");
	ttyline(12 + u, b + 5);
	return b;
}

int access(const char *p, int mode)
{
	struct stat s;
	unsigned u = getuid(), m;
	if (stat(p, &s) < 0)
		return -1;
	if (!mode)
		return 0;
	if (!u)
		m = mode & X_OK && !(s.st_mode & 0111) ? 0 : 7;
	else if (u == s.st_uid)
		m = s.st_mode >> 6 & 7;
	else if (getgid() == s.st_gid)
		m = s.st_mode >> 3 & 7;
	else
		m = s.st_mode & 7;
	if ((m & mode) != (unsigned)mode) {
		errno = EACCES;
		return -1;
	}
	return 0;
}

char *getcwd(char *buf, size_t size)
{
	char path[256], t[256], name[DIRSIZ + 1];
	struct stat d, up, e;
	struct dirent de;
	int fd;
	path[0] = 0;
	for (;;) {
		if (stat(".", &d) < 0 || stat("..", &up) < 0)
			goto bad;
		if (d.st_ino == up.st_ino && d.st_dev == up.st_dev)
			break;
		if (chdir("..") < 0 || (fd = open(".", O_RDONLY)) < 0)
			goto bad;
		for (;;) {
			if (read(fd, &de, sizeof de) != sizeof de) {
				close(fd);
				goto bad;
			}
			if (!de.d_ino)
				continue;
			memcpy(name, de.d_name, DIRSIZ);
			name[DIRSIZ] = 0;
			if (d.st_dev == up.st_dev ? de.d_ino == d.st_ino :
			    stat(name, &e) == 0 && e.st_dev == d.st_dev && e.st_ino == d.st_ino)
				break;
		}
		close(fd);
		if (strlen(path) + strlen(name) + 2 > sizeof path)
			goto bad;
		strcpy(t, path);
		strcpy(path, "/");
		strcat(path, name);
		strcat(path, t);
	}
	if (!*path)
		strcpy(path, "/");
	chdir(path);
	if (strlen(path) + 1 > size) {
		errno = ERANGE;
		return 0;
	}
	if (!buf && !(buf = malloc(size ? size : strlen(path) + 1)))
		return 0;
	return strcpy(buf, path);
bad:
	if (*path)
		chdir(path);
	return 0;
}

pid_t setsid(void) { return setpgrp(); }
gid_t getegid(void) { return getgid(); }
int creat(const char *p, mode_t m) { return open(p, O_WRONLY | O_CREAT | O_TRUNC, m); }
int raise(int sig) { return kill(getpid(), sig); }

/* Statuses of children reaped while waiting for another. */
static struct { int pid, st; } kept[4];

pid_t waitpid(pid_t pid, int *st, int opt)
{
	int i, w, s;
	for (i = 0; i < 4; i++)
		if (kept[i].pid && (pid <= 0 || kept[i].pid == pid)) {
			w = kept[i].pid;
			if (st)
				*st = kept[i].st;
			kept[i].pid = 0;
			return w;
		}
	for (;;) {
		w = opt & WNOHANG ? waitnb(&s) : wait(&s);
		if (w <= 0 && opt & WNOHANG)	/* children, but none has finished */
			return w;
		if (w < 0 || pid <= 0 || w == pid) {
			if (st && w >= 0)
				*st = s;
			return w;
		}
		for (i = 0; i < 4 && kept[i].pid; i++)
			;
		if (i < 4)
			kept[i].pid = w, kept[i].st = s;
	}
}

int gethostname(char *b, size_t n)
{
	int fd, k = 0;
	if ((fd = open("/etc/hostname", O_RDONLY)) >= 0) {
		k = read(fd, b, n - 1);
		close(fd);
	}
	if (k <= 0)
		k = strlen(strncpy(b, "pdp11", n - 1));
	b[k] = 0;
	b[strcspn(b, "\n")] = 0;
	return 0;
}

int uname(struct utsname *u)
{
	memset(u, 0, sizeof *u);
	strcpy(u->sysname, "pdp11_os");
	gethostname(u->nodename, sizeof u->nodename);
	strcpy(u->release, "1");
	strcpy(u->version, "1");
	strcpy(u->machine, "pdp11");
	return 0;
}


