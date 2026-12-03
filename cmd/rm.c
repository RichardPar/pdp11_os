/* rm [-rf] file...   -r: directories and their contents, but nothing on a
 * disk mounted inside them.  -f: say nothing about missing files. */
#include <libc.h>

static char path[128];
static int rc, rflag, fflag;
static unsigned top;			/* disk we started on */

static void fail(const char *why)
{
	fdprintf(2, "%s: %s\n", path, why);
	rc = 1;
}

static void rm(int depth)
{
	struct stat st;
	struct dirent de;
	unsigned n = strlen(path);
	long off = 0;
	int fd;

	if (stat(path, &st) < 0) {
		if (!fflag || errno != ENOENT)
			fail(strerror(errno));
		return;
	}
	if ((st.st_mode & S_IFMT) != S_IFDIR) {
		if (unlink(path) < 0)
			fail(strerror(errno));
		return;
	}
	if (!rflag) {
		fail("is a directory");
		return;
	}
	if (!depth)
		top = st.st_dev;
	else if (st.st_dev != top) {
		fail("another disk is mounted here: not removed");
		return;
	}
	/* Closed while working below it, so depth is not limited by open
	 * files.  Removing an entry does not move the others. */
	for (;; off += sizeof de) {
		if ((fd = open(path, O_RDONLY)) < 0) {
			fail(strerror(errno));
			return;
		}
		lseek(fd, off, 0);
		while (read(fd, &de, sizeof de) == sizeof de) {
			if (de.d_ino && strncmp(de.d_name, ".", DIRSIZ) &&
			    strncmp(de.d_name, "..", DIRSIZ))
				goto found;
			off += sizeof de;
		}
		close(fd);
		break;
	found:
		close(fd);
		if (n + DIRSIZ + 2 > sizeof path) {
			fail("path too long");
			return;
		}
		path[n] = '/';
		strncpy(path + n + 1, de.d_name, DIRSIZ);
		path[n + 1 + DIRSIZ] = 0;
		rm(depth + 1);
		path[n] = 0;
	}
	if (rmdir(path) < 0)
		fail(strerror(errno));
}

int main(int argc, char **argv)
{
	char *p, *b;
	int i;

	for (i = 1; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
		if (!strcmp(argv[i], "--")) {
			i++;
			break;
		}
		for (p = argv[i] + 1; *p; p++)
			if (*p == 'r')
				rflag = 1;
			else if (*p == 'f')
				fflag = 1;
			else
				goto usage;
	}
	if (i >= argc && !fflag)
		goto usage;
	for (; i < argc; i++) {
		if (strlen(argv[i]) >= sizeof path) {
			fdprintf(2, "rm: path too long\n");
			rc = 1;
			continue;
		}
		strcpy(path, argv[i]);
		for (p = path + strlen(path); p > path + 1 && p[-1] == '/'; )
			*--p = 0;
		b = basename(path);
		if (!*path || !strcmp(path, "/") || !strcmp(b, ".") || !strcmp(b, "..")) {
			fail("refusing to remove this");
			continue;
		}
		rm(0);
	}
	return rc;
usage:
	fdprintf(2, "usage: rm [-rf] file...\n");
	return 1;
}
