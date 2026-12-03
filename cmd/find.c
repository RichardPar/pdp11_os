/* find [path...] [-name pattern] [-type f|d|c]: prints matching paths.
 * Patterns use * and ?. */
#include <libc.h>
static char path[128], *name;
static int type, rc;

static int match(const char *p, const char *s)
{
	for (; *p; p++, s++) {
		if (*p == '*') {
			do
				if (match(p + 1, s))
					return 1;
			while (*s++);
			return 0;
		}
		if (!*s || (*p != '?' && *p != *s))
			return 0;
	}
	return !*s;
}
static void walk(void)
{
	struct stat st;
	struct dirent de;
	unsigned n = strlen(path);
	long off = 0;
	int fd, m;

	if (stat(path, &st) < 0) {
		perror(path);
		rc = 1;
		return;
	}
	m = (int)(st.st_mode & S_IFMT);
	if ((!name || match(name, basename(path))) &&
	    (!type || m == (int)(type == 'f' ? S_IFREG : type == 'd' ? S_IFDIR : S_IFCHR)))
		printf("%s\n", path);
	if (m != S_IFDIR)
		return;
	for (;; off += sizeof de) {	/* closed while below: see rm.c */
		if ((fd = open(path, O_RDONLY)) < 0) {
			perror(path);
			rc = 1;
			return;
		}
		lseek(fd, off, 0);
		while ((m = read(fd, &de, sizeof de)) == sizeof de &&
		       (!de.d_ino || !strncmp(de.d_name, ".", DIRSIZ) || !strncmp(de.d_name, "..", DIRSIZ)))
			off += sizeof de;
		close(fd);
		if (m != sizeof de)
			return;
		if (n + DIRSIZ + 2 > sizeof path) {
			fdprintf(2, "%s: path too long\n", path);
			rc = 1;
			return;
		}
		m = n && path[n - 1] == '/' ? 0 : 1;
		if (m)
			path[n] = '/';
		strncpy(path + n + m, de.d_name, DIRSIZ);
		path[n + m + DIRSIZ] = 0;
		walk();
		path[n] = 0;
	}
}
int main(int argc, char **argv)
{
	int i, n;
	for (n = 1; n < argc && argv[n][0] != '-'; n++)
		;
	for (i = n; i < argc; i += 2)
		if (i + 1 < argc && !strcmp(argv[i], "-name"))
			name = argv[i + 1];
		else if (i + 1 < argc && !strcmp(argv[i], "-type") && *argv[i + 1] && strchr("fdc", *argv[i + 1]))
			type = *argv[i + 1];
		else {
			fdprintf(2, "usage: find [path...] [-name pattern] [-type f|d|c]\n");
			return 1;
		}
	for (i = 1; i < n || i == 1; i++) {
		strncpy(path, i < n ? argv[i] : ".", sizeof path - 1);
		walk();
	}
	return rc;
}
