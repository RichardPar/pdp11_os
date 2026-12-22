/* rm [-rf] file...   -r: directories and their contents, but nothing on a
 * disk mounted inside them.  -f: say nothing about missing files. */
#include <libc.h>

static char path[PATH_MAX];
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
	struct direct *de;
	DIR *d;
	unsigned n = strlen(path), kept = 0, k;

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
	 * files.  Each time round, the first entry not yet tried: those
	 * removed are gone, and those that stayed are counted in kept. */
	for (;;) {
		if (!(d = opendir(path))) {
			fail(strerror(errno));
			return;
		}
		for (k = 0; (de = readdir(d)) &&
		     (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..") || k++ < kept);)
			;
		closedir(d);
		if (!de)
			break;
		if (n + de->d_namlen + 2 > sizeof path) {
			fail("path too long");
			return;
		}
		path[n] = '/';
		strcpy(path + n + 1, de->d_name);
		rm(depth + 1);
		if (stat(path, &st) == 0)
			kept++;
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
