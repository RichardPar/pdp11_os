/* cp, mv (by argv[0]): files only.  -v names each file as it is done. */
#include <libc.h>
static int verbose;
static int one(char *from, char *to, int mv)
{
	struct stat a, b;
	char path[128];
	int in, out;
	if (stat(from, &a) < 0) {
		perror(from);
		return 1;
	}
	if ((a.st_mode & S_IFMT) != S_IFREG) {
		fdprintf(2, "%s: not a regular file\n", from);
		return 1;
	}
	if (stat(to, &b) == 0 && (b.st_mode & S_IFMT) == S_IFDIR) {
		if (strlen(to) + strlen(basename(from)) > 120)
			return 1;
		strcpy(path, to);
		strcat(path, "/");
		strcat(path, basename(from));
		to = path;
	}
	if (stat(to, &b) == 0 && a.st_ino == b.st_ino && a.st_dev == b.st_dev) {
		fdprintf(2, "%s: same file\n", to);
		return 1;
	}
	if (mv) {
		if (unlink(to) < 0 && errno != ENOENT) {
			perror(to);
			return 1;
		}
		if (link(from, to) < 0) {
			if (errno == EXDEV)
				goto copy;
			perror(to);
			return 1;
		}
		if (unlink(from) < 0) {
			perror(from);
			unlink(to);
			return 1;
		}
		if (verbose)
			printf("%s -> %s\n", from, to);
		return 0;
	}
copy:
	if ((in = open(from, O_RDONLY)) < 0) {
		perror(from);
		return 1;
	}
	if ((out = open(to, O_WRONLY | O_CREAT | O_TRUNC, a.st_mode & 0777)) < 0 || copyfd(in, out) < 0) {
		perror(to);
		if (mv)
			unlink(to);
		return 1;
	}
	close(in);
	close(out);
	if (mv) {		/* to another disk */
		chown(to, a.st_uid, a.st_gid);
		chmod(to, a.st_mode & 07777);
		if (unlink(from) < 0) {
			perror(from);
			unlink(to);
			return 1;
		}
	}
	if (verbose)
		printf("%s -> %s\n", from, to);
	return 0;
}
int main(int argc, char **argv)
{
	struct stat st;
	int mv = !strcmp(basename(argv[0]), "mv"), i, rc = 0;
	while (argc > 1 && !strcmp(argv[1], "-v")) {
		verbose = 1;
		argc--, argv++;
	}
	if (argc < 3) {
		fdprintf(2, "usage: %s [-v] from... to\n", argv[0]);
		return 1;
	}
	if (argc > 3 && (stat(argv[argc - 1], &st) < 0 || (st.st_mode & S_IFMT) != S_IFDIR)) {
		fdprintf(2, "%s: not a directory\n", argv[argc - 1]);
		return 1;
	}
	for (i = 1; i < argc - 1; i++)
		rc |= one(argv[i], argv[argc - 1], mv);
	return rc;
}
