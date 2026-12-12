/* zip and lha make a new archive beside the old one, then put it in its place.
 * The files to go in are listed on disk first: the old members of the same
 * names are left out, and memory would not hold the names. */
#include "arc.h"

static char tmp[3][MAXPATH];	/* archive, list, spool */
static int fds[3];
static struct stat skip[2];
static u8 lb[256];
static u16 lpos, llen;
int junkpaths;

static void clear(void)
{
	int i;
	for (i = 0; i < 3; i++)
		if (tmp[i][0])
			unlink(tmp[i]);
}

static void stopped(int sig)
{
	(void)sig;
	clear();
	_exit(1);
}

static int work(int i)
{
	if ((fds[i] = open(tmp[i], O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0) {
		oops(tmp[i], 0);
		clear();
		exit(1);
	}
	return fds[i];
}

int liststart(const char *archive)
{
	const char *s = strrchr(archive, '/');
	int i, n = s ? s + 1 - archive : 0;

	if (strlen(archive) + 10 > MAXPATH) {
		oops(archive, "name too long");
		exit(1);
	}
	for (i = 0; i < 3; i++)
		sprintf(tmp[i], "%.*s%c%u.tmp", n, archive, "abc"[i], getpid());
	signal(SIGINT, stopped);
	signal(SIGTERM, stopped);
	signal(SIGHUP, stopped);
	work(0);
	work(1);
	fstat(fds[0], &skip[0]);
	if (stat(archive, &skip[1]) < 0)
		skip[1] = skip[0];
	return fds[0];
}

int spool(void) { return work(2); }

int listfile(const char *path, struct stat *st)
{
	int i;
	if (!S_ISDIR(st->st_mode) && !S_ISREG(st->st_mode)) {
		oops(path, "not a file: left out");
		return 0;
	}
	if (junkpaths && S_ISDIR(st->st_mode))
		return 0;
	for (i = 0; i < 2; i++)		/* not the archive itself, nor its work files */
		if (st->st_dev == skip[i].st_dev && st->st_ino == skip[i].st_ino)
			return 0;
	for (i = 0; i < 3; i++)
		if (tmp[i][0] && !strcmp(path, tmp[i]))
			return 0;
	i = strlen(path);
	if (strchr(path, '\n')) {
		oops(path, "name has a newline: left out");
		return 0;
	}
	return wrall(fds[1], path, i) < 0 || wrall(fds[1], "\n", 1) < 0 ? -1 : 0;
}

void listrewind(void)
{
	lseek(fds[1], 0, 0);
	lpos = llen = 0;
}

int listnext(char *path)
{
	int r;
	u16 n = 0;
	for (;;) {
		if (lpos == llen) {
			if ((r = read(fds[1], lb, sizeof lb)) <= 0)
				return 0;
			llen = r;
			lpos = 0;
		}
		if (lb[lpos] == '\n') {
			lpos++;
			path[n] = 0;
			return 1;
		}
		if (n < MAXPATH - 1)
			path[n++] = lb[lpos];
		lpos++;
	}
}

/* name: as in the archive, perhaps with / after a directory's */
int listhas(const char *name)
{
	static char p[MAXPATH];
	const char *s;
	int n = strlen(name);
	while (n > 1 && name[n - 1] == '/')
		n--;
	for (listrewind(); listnext(p); ) {
		s = junkpaths ? basename(p) : cleanname(p);
		if (s && !strncmp(s, name, n) && (!s[n] || !strcmp(s + n, "/")))
			return 1;
	}
	return 0;
}

int listend(const char *archive, int ok)
{
	struct stat st;
	ok = ok && !arc_bad;
	if (ok && stat(archive, &st) < 0) {
		unsigned m = umask(0);
		umask(m);
		st.st_mode = 0666 & ~m;
	}
	if (ok && (chmod(tmp[0], st.st_mode & 07777) < 0 || rename(tmp[0], archive) < 0)) {
		oops(archive, 0);
		ok = 0;
	} else if (ok)
		tmp[0][0] = 0;
	clear();
	return ok;
}

int copybytes(int from, int to, u32 n)
{
	u16 k;
	int r;
	while (n) {
		k = n > 8192 ? 8192 : n;
		if ((r = read(from, arcmem, k)) <= 0) {
			oops("the archive", "ends too soon");
			arc_bad = 1;
			return -1;
		}
		if (wrall(to, arcmem, r) < 0)
			return -1;
		n -= r;
	}
	return 0;
}
