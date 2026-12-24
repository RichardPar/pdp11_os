/* mount [device directory]
 * mount -a				the mounts listed in /etc/mounts
 * mount [-t] 'NODE::dir' directory	another DECnet node's files, served by
 *					/lib/dnmount; -t traces its DAP
 * mount [-t] [-o opts] host:/path dir	a directory another machine exports by
 *					NFS, served by /lib/nfsmount
 * mount [-t] [-o opts] ftp://[user[:pass]@]host/path dir
 *					an FTP server's directory, served by
 *					/lib/ftpmount
 * mount [-t] [-r] device[p1-4] directory	an ext2, ext3 or ext4 filesystem, on a
 *					disk or one of its partitions, served by
 *					/lib/extmount; -r read-only */
#include <libc.h>

#define MOUNTS "/etc/mounts"
#define NM 8
#define TRIES 30		/* mount -a: every 10 seconds, for 5 minutes */

/* Is something mounted on dir? */
static int mounted(const char *dir)
{
	struct mnt m;
	int i;
	for (i = 0; getmnt(i, &m) == 0; i++)
		if (m.on[0] && !strcmp(m.on, dir))
			return 1;
	return 0;
}

/* Is byte at of fd these two? */
static int has(int fd, long at, int a, int b)
{
	unsigned char m[2];
	return lseek(fd, at, 0) == at && read(fd, m, 2) == 2 && m[0] == a && m[1] == b;
}

/* Does src name an ext2, ext3 or ext4 filesystem (and not this system's, whose
 * loader lies where ext's magic would), or a partition (devicep2)? */
static int isext(const char *src)
{
	long start;
	int fd = partopen(src, O_RDONLY, &start), r;
	struct stat s;
	if (fd < 0)
		return stat(src, &s) < 0;	/* devicepN, not there: extmount says why */
	r = has(fd, start * 512 + 1080, 0x53, 0xef) &&
	    !has(fd, (start + fsbase(fd)) * 512, 0x44, 0x50);	/* PDF1, high word first */
	close(fd);
	return r;
}

/* One mount, as its own process; 0 if it is made.  quiet: errors go nowhere. */
static int one(char *src, char *dir, char *opts, int quiet)
{
	char *a[7];
	int n = 0, pid, st, fd;
	a[n++] = "mount";
	if (*opts)
		a[n++] = "-o", a[n++] = opts;
	a[n++] = src, a[n++] = dir, a[n] = 0;
	if ((pid = fork()) < 0)
		return -1;
	if (!pid) {
		if (quiet && (fd = open("/dev/null", O_WRONLY)) >= 0)
			dup2(fd, 2), close(fd);
		if (!strncmp(src, "ftp://", 6))
			execv("/lib/ftpmount", a);
		else if (strstr(src, "::"))
			execv("/lib/dnmount", a);
		else if (strstr(src, ":/"))
			execv("/lib/nfsmount", a);
		else if (isext(src))
			execv("/lib/extmount", a);
		else if (!*opts && mount(src, dir) == 0)
			_exit(0);
		else
			fdprintf(2, "mount: %s on %s: %s\n", src, dir, *opts ? "options are for NFS" : strerror(errno));
		_exit(1);
	}
	while (waitpid(pid, &st, 0) < 0)
		;
	return WIFEXITED(st) && !WEXITSTATUS(st) ? 0 : -1;
}

/* mount -a: each line of /etc/mounts is source directory [options], where a
 * source's spaces are inside "", as in NODE"user password"::.  A directory
 * that is not there is made.  What cannot be mounted yet (the network takes a
 * while to come up at boot) is tried again every 10 seconds, for 5 minutes;
 * what is mounted already is left. */
static int all(void)
{
	static char b[1024];
	char *src[NM], *dir[NM], *opt[NM], *s, *e;
	int fd, n = 0, k = 0, i, t, left, q;
	if ((fd = open(MOUNTS, O_RDONLY)) < 0) {
		perror(MOUNTS);
		return 1;
	}
	while (k < (int)sizeof b - 1 && (i = read(fd, b + k, sizeof b - 1 - k)) > 0)
		k += i;
	close(fd);
	b[k] = 0;
	for (s = b; *s && n < NM; s = e) {
		char *w[3];
		int nw = 0;
		if ((e = strchr(s, '\n')))
			*e++ = 0;
		else
			e = s + strlen(s);
		while (nw < 3) {
			while (*s == ' ' || *s == '\t' || *s == '\r')
				*s++ = 0;
			if (!*s || *s == '#')
				break;
			w[nw++] = s;
			for (q = 0; *s && (q || (*s != ' ' && *s != '\t' && *s != '\r')); s++)
				if (*s == '"')
					q = !q;
		}
		if (*s && *s != '#')	/* past the options */
			for (; *s && *s != '#'; s++)
				;
		*s = 0;
		if (nw < 2)
			continue;
		src[n] = w[0], dir[n] = w[1], opt[n] = nw > 2 ? w[2] : "";
		n++;
	}
	for (t = 1; ; t++) {
		left = 0;
		for (i = 0; i < n; i++) {
			if (!src[i])
				continue;
			mkdir(dir[i], 0755);
			if (mounted(dir[i]) || one(src[i], dir[i], opt[i], t < TRIES) == 0)
				src[i] = 0;
			else
				left++;
		}
		if (!left)
			return 0;
		if (t == TRIES)
			return 1;
		sleep(10);
	}
}

int main(int argc, char **argv)
{
	struct mnt m;
	char n[8];
	int i;
	if (argc == 1) {
		for (i = 0; getmnt(i, &m) == 0; i++)
			if (m.from[0])
				printf("%s on %s\n", m.from, m.on);
			else if (m.on[0])
				printf("/dev/%s on %s, %lu blocks\n", diskname(i, n), m.on, m.nblocks);
		return 0;
	}
	if (argc == 2 && !strcmp(argv[1], "-a"))
		return all();
	if (argc >= 3 && !strncmp(argv[argc - 2], "ftp://", 6)) {
		argv[0] = "ftpmount";
		execv("/lib/ftpmount", argv);
		perror("/lib/ftpmount");
		return 1;
	}
	if (argc >= 3 && strstr(argv[argc - 2], "::")) {
		argv[0] = "dnmount";
		execv("/lib/dnmount", argv);
		perror("/lib/dnmount");
		return 1;
	}
	if (argc >= 3 && strstr(argv[argc - 2], ":/")) {
		argv[0] = "nfsmount";
		execv("/lib/nfsmount", argv);
		perror("/lib/nfsmount");
		return 1;
	}
	if (argc >= 3 && argv[argc - 2][0] == '/' && isext(argv[argc - 2])) {
		argv[0] = "extmount";
		execv("/lib/extmount", argv);
		perror("/lib/extmount");
		return 1;
	}
	if (argc != 3) {
		fdprintf(2, "usage: mount [device directory]\n"
			    "       mount -a\n"
			    "       mount 'NODE::dir' directory\n"
			    "       mount [-o options] host:/path directory\n"
			    "       mount [-o options] ftp://host/path directory\n"
			    "       mount [-t] [-r] device[p1-4] directory  (ext2, ext3, ext4)\n");
		return 1;
	}
	if (mount(argv[1], argv[2]) < 0) {
		fdprintf(2, "mount: %s on %s: %s\n", argv[1], argv[2],
			errno == EINVAL ? "no filesystem there (or directory not a full path)" : strerror(errno));
		return 1;
	}
	return 0;
}
