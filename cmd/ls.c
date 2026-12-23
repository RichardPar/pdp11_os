#include <libc.h>
#define MAX 400
#define POOL 12000		/* the names, one after another */
static char names[POOL];
static char *ord[MAX];
static int lflag, aflag, dflag, multi, rc;

static void show(char *path, char *name)
{
	struct stat st;
	static struct passwd pw;
	static unsigned lastuid = 65535;
	int i, m;
	if (stat(path, &st) < 0) {
		perror(path);
		rc = 1;
		return;
	}
	if (lflag) {
		m = st.st_mode;
		putchar((m & S_IFMT) == S_IFDIR ? 'd' : (m & S_IFMT) == S_IFCHR ? 'c' : '-');
		for (i = 8; i >= 0; i--) {
			int c = m >> i & 1 ? "xwr"[i % 3] : '-';
			if (i == 6 && m & S_ISUID) c = 's';
			if (i == 3 && m & S_ISGID) c = 's';
			if (i == 0 && m & S_ISVTX) c = 't';
			putchar(c);
		}
		if (st.st_uid != lastuid) {
			lastuid = st.st_uid;
			if (!getpwuid(lastuid, &pw))
				sprintf(pw.name, "%u", lastuid);	/* no account: its number */
		}
		printf("%3u %-8s", st.st_nlink, pw.name);
		if ((m & S_IFMT) == S_IFCHR)
			printf("%4u,%3u ", st.st_rdev >> 8, st.st_rdev & 0377);
		else
			printf("%8lu ", st.st_size);
		printf("%.12s ", timestr(st.st_mtime) + 4);
	}
	printf("%s\n", name);
}

static void list(char *p)
{
	struct stat st;
	struct direct *de;
	DIR *d;
	char path[PATH_MAX], *t;
	int n = 0, i, j, l = strlen(p), used = 0;

	if (stat(p, &st) < 0 || (st.st_mode & S_IFMT) != S_IFDIR || dflag) {
		show(p, p);
		return;
	}
	if (multi)
		printf("%s:\n", p);		/* only a directory gets a heading */
	if (!(d = opendir(p)) || l > PATH_MAX - NAME_MAX - 2) {
		perror(p);
		rc = 1;
		return;
	}
	while (n < MAX && (de = readdir(d)) && used + de->d_namlen < POOL)
		if (aflag || de->d_name[0] != '.') {
			ord[n++] = strcpy(names + used, de->d_name);
			used += de->d_namlen + 1;
		}
	closedir(d);
	for (i = 1; i < n; i++)
		for (j = i; j > 0 && strcmp(ord[j - 1], ord[j]) > 0; j--)
			t = ord[j], ord[j] = ord[j - 1], ord[j - 1] = t;
	for (i = 0; i < n; i++) {
		if (!lflag) {
			printf("%s\n", ord[i]);
			continue;
		}
		strcpy(path, p);
		strcat(path, "/");
		strcat(path, ord[i]);
		show(path, ord[i]);
	}
}

int main(int argc, char **argv)
{
	int i;
	char *s;
	for (i = 1; i < argc && argv[i][0] == '-'; i++)
		for (s = argv[i] + 1; *s; s++)
			*s == 'l' ? (lflag = 1) : *s == 'a' ? (aflag = 1) : *s == 'd' ? (dflag = 1) : 0;
	if (i == argc)
		list(".");
	multi = argc - i > 1;
	for (; i < argc; i++)
		list(argv[i]);
	return rc;
}
