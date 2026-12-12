/* user: list, add, delete, lock and unlock accounts. */
#include <libc.h>

#define PW "/etc/passwd"
#define SH "/etc/shadow"

static int die(const char *a, const char *b)
{
	fdprintf(2, "user: %s: %s\n", a, b);
	exit(1);
}

/* Split a line at colons into f[0..n). */
static void split(char *l, char **f, int n)
{
	int i;
	for (i = 0; i < n; i++) {
		f[i] = l;
		while (*l && *l != ':')
			l++;
		if (*l)
			*l++ = 0;
	}
}

/* Copy user's shadow line into l; 0 if none. */
static int shadow(const char *name, char *l, int max)
{
	int fd = open(SH, O_RDONLY), n = strlen(name), ok = 0;
	if (fd < 0)
		return 0;
	while (!ok && fdgetline(fd, l, max) >= 0)
		ok = !strncmp(l, name, n) && l[n] == ':';
	close(fd);
	return ok;
}

static void list(void)
{
	char l[200], s[120], *f[7], *g[3];
	int fd = open(PW, O_RDONLY);
	if (fd < 0)
		die(PW, strerror(errno));
	printf("USER       UID HOME             STATE    NAME\n");
	while (fdgetline(fd, l, sizeof l) >= 0) {
		const char *st = "-";
		split(l, f, 7);
		if (!*f[0])
			continue;
		if (geteuid() == 0) {
			st = "no login";
			if (shadow(f[0], s, sizeof s)) {
				split(s, g, 3);
				st = g[2][0] == '!' ? "locked" : strcmp(g[2], "open") ? "ok" : "open";
			}
		}
		printf("%-8s %5s %-16s %-8s %s\n", f[0], f[2], f[5], st, f[4]);
	}
	close(fd);
}

/* One above every uid in use, by an account or by a directory in /home. */
static unsigned newuid(void)
{
	char l[200], path[32], *f[7];
	struct dirent de;
	struct stat st;
	unsigned max = 99, u;
	int fd = open(PW, O_RDONLY);
	if (fd < 0)
		die(PW, strerror(errno));
	while (fdgetline(fd, l, sizeof l) >= 0) {
		split(l, f, 7);
		if ((u = (unsigned)atol(f[2])) > max)
			max = u;
	}
	close(fd);
	if ((fd = open("/home", O_RDONLY)) >= 0) {
		while (read(fd, &de, sizeof de) == sizeof de) {
			if (!de.d_ino)
				continue;
			strcpy(path, "/home/");
			strncpy(path + 6, de.d_name, DIRSIZ);
			path[6 + DIRSIZ] = 0;
			if (stat(path, &st) == 0 && st.st_uid > max)
				max = st.st_uid;
		}
		close(fd);
	}
	if (max >= 60000u)
		die("add", "no free uid");
	return max + 1;
}

static void home(char *b, const char *name)
{
	strcpy(b, "/home/");
	strcat(b, name);
}

static void add(int argc, char **argv)
{
	char line[160], dir[24], full[41], num[7], *name = argv[2], *s;
	struct passwd p;
	struct stat st;
	unsigned uid, v;
	int i;

	for (s = name; *s; s++)
		if (!((*s >= 'a' && *s <= 'z') || (s > name && ((*s >= '0' && *s <= '9') || *s == '_'))))
			break;
	if (*s || s == name || s - name > 8)
		die(name, "use 1 to 8 of a-z 0-9 _, starting with a letter");
	if (getpwnam(name, &p))
		die(name, "already exists");
	full[0] = 0;
	for (i = 3; i < argc; i++) {
		if (strlen(full) + strlen(argv[i]) + 2 > sizeof full)
			die("add", "full name too long (40 characters)");
		if (i > 3)
			strcat(full, " ");
		strcat(full, argv[i]);
	}
	for (s = full; *s; s++)
		if (*s == ':' || *s < ' ' || *s > '~')
			die("add", "bad character in full name");
	home(dir, name);
	if (stat(dir, &st) == 0)
		die(dir, "already exists; move it away first");
	v = uid = newuid();
	s = num + sizeof num - 1;
	*s = 0;
	do
		*--s = '0' + v % 10;
	while (v /= 10);
	strcpy(line, name);
	strcat(line, ":x:");
	strcat(line, s);
	strcat(line, ":");
	strcat(line, s);
	strcat(line, ":");
	strcat(line, full);
	strcat(line, ":");
	strcat(line, dir);
	strcat(line, ":/bin/sh");
	/* no stale password may apply to the new account */
	if (pwedit(SH, 0600, name, NULL) < 0 || pwedit(PW, 0644, name, line) < 0)
		die("add", "password file busy or disk full");
	if (mkdir(dir, 0755) < 0 || chown(dir, uid, uid) < 0)
		perror(dir);
	printf("added %s, uid %u, home %s\n", name, uid, dir);
	if (newpass(name) < 0)
		printf("no password set: %s cannot log in until you run passwd %s\n", name, name);
}

/* Remove a tree; there are no symbolic links.  path is used as a stack. */
static int rmtree(char *path, unsigned max)
{
	struct stat st;
	struct dirent de;
	int fd, n = strlen(path), found;

	if (stat(path, &st) < 0)
		return -1;
	if ((st.st_mode & S_IFMT) != S_IFDIR)
		return unlink(path);
	do {
		if ((fd = open(path, O_RDONLY)) < 0)
			return -1;
		found = 0;
		while (!found && read(fd, &de, sizeof de) == sizeof de)
			found = de.d_ino && strncmp(de.d_name, ".", DIRSIZ) && strncmp(de.d_name, "..", DIRSIZ);
		close(fd);
		if (found) {
			if (n + DIRSIZ + 2u > max)
				return -1;
			path[n] = '/';
			memcpy(path + n + 1, de.d_name, DIRSIZ);
			path[n + 1 + DIRSIZ] = 0;
			if (rmtree(path, max) < 0)
				return -1;	/* path names the culprit */
			path[n] = 0;
		}
	} while (found);
	return rmdir(path);
}

static void del(const char *name, int rm)
{
	static char dir[120];
	struct passwd p;
	struct pinfo pi;
	int i;

	if (!getpwnam(name, &p))
		die(name, "no such user");
	if (p.uid == 0)
		die(name, "cannot delete the superuser");
	for (i = 0; getproc(i, &pi) == 0; i++)
		if (pi.state != P_FREE && pi.uid == p.uid)
			die(name, "is logged in or has running processes");
	if (pwedit(PW, 0644, name, NULL) < 0 || pwedit(SH, 0600, name, NULL) < 0)
		die("del", "password file busy or disk full");
	home(dir, name);
	if (!rm)
		printf("deleted %s; %s kept\n", name, p.home);
	else if (strcmp(dir, p.home))
		printf("deleted %s; unusual home %s kept\n", name, p.home);
	else if (rmtree(dir, sizeof dir) < 0)
		die(dir, "account deleted, but this could not be removed");
	else
		printf("deleted %s and %s\n", name, p.home);
}

static void lock(const char *name, int on)
{
	char l[120], n[120], *f[3];
	struct passwd p;

	if (!getpwnam(name, &p))
		die(name, "no such user");
	if (on && p.uid == 0)
		die(name, "cannot lock the superuser");
	if (!shadow(name, l, sizeof l))
		die(name, "has no password");
	split(l, f, 3);
	if ((f[2][0] == '!') == on)
		die(name, on ? "already locked" : "not locked");
	strcpy(n, f[0]);
	strcat(n, ":");
	strcat(n, f[1]);
	strcat(n, on ? ":!" : ":");
	strcat(n, on ? f[2] : f[2] + 1);
	if (pwedit(SH, 0600, name, n) < 0)
		die("lock", "password file busy or disk full");
	printf("%s %s\n", name, on ? "locked" : "unlocked");
}

int main(int argc, char **argv)
{
	char *c = argc > 1 ? argv[1] : "";

	if (!strcmp(c, "list") && argc == 2) {
		list();
		return 0;
	}
	if (argc >= 3 && (!strcmp(c, "add") || !strcmp(c, "del") || !strcmp(c, "lock") ||
	    !strcmp(c, "unlock"))) {
		if (getuid() != 0)
			die(c, "only root may do this");
		if (!strcmp(c, "add")) {
			add(argc, argv);
			return 0;
		}
		if (!strcmp(c, "del") && argc == 4 && !strcmp(argv[2], "-r")) {
			del(argv[3], 1);
			return 0;
		}
		if (argc == 3) {
			if (!strcmp(c, "del"))
				del(argv[2], 0);
			else
				lock(argv[2], !strcmp(c, "lock"));
			return 0;
		}
	}
	fdprintf(2, "usage: user list\n       user add name [full name]\n"
		"       user del [-r] name       (-r: remove the home directory too)\n"
		"       user lock name\n       user unlock name\n");
	return 1;
}
