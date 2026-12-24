/* pkg: a package manager, as apt-get is one.
 *
 *	pkg update			fetch each repository's index
 *	pkg install name|file.pkg ...	fetch and install, with what they need
 *	pkg remove name ...		take a package's files away
 *	pkg upgrade			install what the index has newer
 *	pkg search [text]		available packages, by name or description
 *	pkg show name			what is known of one
 *	pkg list			what is installed
 *	pkg owns /path			which package a file came from
 *	pkg clean			empty the cache of downloaded packages
 *	pkg -f ...			go on past a file another package owns, a
 *					needed package, a bad checksum
 *
 * A package is a tar archive (gzipped or not) with a first member +CONTROL:
 *
 *	Package: name
 *	Version: 1.0
 *	Depends: other, another
 *	Description: one line
 *
 * and the files as they go under /.  Two more members may come first:
 * +INSTALL, a shell script run (sh +INSTALL install|upgrade name version)
 * with / the current directory once the files are in; and +REMOVE, run
 * (sh +REMOVE remove name version) before they are taken away, with
 * the one the package had been installed with.  A script that fails stops a
 * removal (-f goes on) and is reported for an install.  A repository is a directory, for
 * http://host[:port]/dir, NODE::dir (DECnet, by dncopy) or a path (a
 * mounted ftp, nfs or disk) with the
 * packages and an index, Packages: the +CONTROL of each, one after another
 * and divided by a blank line, with Filename:, Size: and CRC: (CRC-32C, 8
 * hex digits) added.  tools/mkpkg.py makes both.  /etc/pkg/sources.list
 * names them, a line each (and so do the *.list in /etc/pkg/sources.list.d):
 *
 *	http://192.168.10.151:8080/pdp11
 *	cppnod::pkg
 *
 * Two ndbm data bases in /lib/pkg do the looking up, which is what makes
 * it quick however much there is:  avail, a record for each package in the
 * index (rebuilt by update); status, "i:name" for each installed package and
 * "f:/path" for each file with the package that owns it (so that a clash is
 * found with one fetch, and owns is instant).  The list of a package's files
 * is /lib/pkg/list/name, too long for an ndbm item. */
#include <libc.h>
#include <ndbm.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define ROOT "/lib/pkg"
#define SOURCES "/etc/pkg/sources.list"
#define AVAIL ROOT "/avail"
#define STATUS ROOT "/status"
#define REC 760			/* a record: with its key it must fit one page of 1024 */
#define NAMELEN 32
#define MAXREPO 8
#define MAXDEPTH 8

static int force, errors;
static char repo[MAXREPO][128];
static int nrepo;
static DBM *adb, *sdb;

u32 crc32c(u32 c, const u8 *p, u16 n);	/* crc32c.s */

static void die(const char *s, const char *why)
{
	flush();
	fdprintf(2, "pkg: %s%s%s\n", s, why ? ": " : "", why ? why : "");
	exit(1);
}

static void need_root(void)
{
	if (geteuid())
		die("you must be root", 0);
}

static void ensure_dirs(void)
{
	mkdir(ROOT, 0755);
	mkdir(ROOT "/list", 0755);
	mkdir(ROOT "/cache", 0755);
	mkdir(ROOT "/tmp", 0755);
}

/* ---- data bases ---- */

static datum dat(const char *s)
{
	datum d;
	d.dptr = (char *)s;
	d.dsize = strlen(s);
	return d;
}

static DBM *opendb(const char *name, int create)
{
	DBM *db = dbm_open(name, create ? O_RDWR | O_CREAT : O_RDONLY, 0644);
	if (!db && create)
		die(name, 0);
	return db;
}

static void closedbs(void)
{
	if (adb)
		dbm_close(adb);
	if (sdb)
		dbm_close(sdb);
	adb = sdb = 0;
}

/* a value as a C string, in b */
static char *get(DBM *db, const char *key, char *b, int max)
{
	datum v;
	if (!db)
		return 0;
	v = dbm_fetch(db, dat(key));
	if (!v.dptr)
		return 0;
	if (v.dsize > max - 1)
		v.dsize = max - 1;
	memcpy(b, v.dptr, v.dsize);
	b[v.dsize] = 0;
	return b;
}

static int put(DBM *db, const char *key, const char *val)
{
	if (dbm_store(db, dat(key), dat(val), DBM_REPLACE) < 0) {
		fdprintf(2, "pkg: data base: cannot store %s\n", key);
		errors++;
		return -1;
	}
	return 0;
}

/* Field "Key: value" of a record of such lines, into out; 0 if it has none. */
static char *field(const char *rec, const char *key, char *out, int max)
{
	int n = strlen(key), i;
	const char *p = rec;
	while (*p) {
		if (!strncmp(p, key, n) && p[n] == ':') {
			p += n + 1;
			while (*p == ' ')
				p++;
			for (i = 0; *p && *p != '\n' && i < max - 1; i++)
				out[i] = *p++;
			out[i] = 0;
			return out;
		}
		while (*p && *p != '\n')
			p++;
		if (*p)
			p++;
	}
	return 0;
}

/* ---- versions: 1.10 is above 1.9; a part that is not a number goes by letters ---- */

static int vcmp(const char *a, const char *b)
{
	while (*a || *b) {
		if (*a >= '0' && *a <= '9' && *b >= '0' && *b <= '9') {
			long x = 0, y = 0;
			while (*a >= '0' && *a <= '9')
				x = x * 10 + *a++ - '0';
			while (*b >= '0' && *b <= '9')
				y = y * 10 + *b++ - '0';
			if (x != y)
				return x < y ? -1 : 1;
		} else {
			if (*a != *b)
				return (u8)*a < (u8)*b ? -1 : 1;
			if (*a)
				a++;
			if (*b)
				b++;
		}
	}
	return 0;
}

/* ---- configuration ---- */

/* One line of a sources file: a repository, with or without the word "repo" or "deb" before it. */
static void source(char *line)
{
	char *p = line, *e;
	if (!(e = strchr(p, '#')))
		e = p + strlen(p);
	*e = 0;
	while (*p == ' ' || *p == '\t')
		p++;
	if ((!strncmp(p, "repo", 4) || !strncmp(p, "deb", 3)) && (p[3] == ' ' || p[3] == '\t' || p[4] == ' ' || p[4] == '\t'))
		while (*p && *p != ' ' && *p != '\t')
			p++;
	while (*p == ' ' || *p == '\t')
		p++;
	for (e = p; *e && *e != ' ' && *e != '\t' && *e != '\r'; e++)	/* the rest of the line is a label */
		;
	*e = 0;
	while (e > p && e[-1] == '/')
		*--e = 0;
	if (!*p || nrepo == MAXREPO || strlen(p) >= sizeof repo[0])
		return;
	for (int i = 0; i < nrepo; i++)
		if (!strcmp(repo[i], p))
			return;
	strcpy(repo[nrepo++], p);
}

static void readfile(const char *path)
{
	struct rd r;
	char line[200];
	if (rdopen(&r, path) < 0)
		return;
	while (rdline(&r, line, sizeof line) >= 0)
		source(line);
	rdclose(&r);
}

/* /etc/pkg/sources.list, then the *.list files of /etc/pkg/sources.list.d */
static void readconf(void)
{
	DIR *d;
	struct direct *e;
	char p[96];
	int n;
	readfile(SOURCES);
	if (!(d = opendir(SOURCES ".d")))
		return;
	while ((e = readdir(d))) {
		n = strlen(e->d_name);
		if (n > 5 && n < 40 && !strcmp(e->d_name + n - 5, ".list")) {
			sprintf(p, SOURCES ".d/%s", e->d_name);
			readfile(p);
		}
	}
	closedir(d);
}

/* ---- fetching: http://host[:port]/path, or a file (a mounted directory) ---- */

static int isdn(const char *u)	/* NODE::file */
{
	return u[0] != '/' && strstr(u, "::") && !strstr(u, "://");
}

/* repository and file: a separator unless the repository ends in one (NODE::, DISK:[DIR]) */
static void joinurl(char *out, const char *base, const char *file)
{
	int n = strlen(base);
	sprintf(out, "%s%s%s", base, n && strchr(":]>/", base[n - 1]) ? "" : "/", file);
}

static int reap(int kid);

static int fetch_http(const char *url, int out)
{
	char host[64], port[8] = "80", path[160], b[512], req[256], status[16];
	const char *p = url + 7;
	struct addrinfo hints, *ai;
	int s, n, i, e, hdr = 1, st = 0, ns = 0, eol = 0;

	for (i = 0; *p && *p != '/' && *p != ':' && i < (int)sizeof host - 1; )
		host[i++] = *p++;
	host[i] = 0;
	if (*p == ':') {
		for (p++, i = 0; *p && *p != '/' && i < (int)sizeof port - 1; )
			port[i++] = *p++;
		port[i] = 0;
	}
	strcpy(path, *p ? p : "/");
	if (!host[0])
		return fdprintf(2, "pkg: %s: no host\n", url), -1;
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if ((e = getaddrinfo(host, port, &hints, &ai))) {
		fdprintf(2, "pkg: %s: %s\n", host, gai_strerror(e));
		return -1;
	}
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0 || connect(s, ai->ai_addr, ai->ai_addrlen) < 0) {
		fdprintf(2, "pkg: %s: %s\n", host, strerror(errno));
		if (s >= 0)
			close(s);
		return -1;
	}
	sprintf(req, "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: pkg\r\nConnection: close\r\n\r\n", path, host);
	if (send(s, req, strlen(req), 0) < 0) {
		fdprintf(2, "pkg: %s: %s\n", host, strerror(errno));
		close(s);
		return -1;
	}
	while ((n = recv(s, b, sizeof b, 0)) > 0) {
		char *body = b;
		if (hdr) {		/* up to the blank line; its first line is the status */
			for (i = 0; i < n && hdr; i++) {
				if (!st && ns < (int)sizeof status - 1)
					status[ns++] = b[i];
				if (b[i] == '\n') {
					st = 1;
					if (eol)	/* an empty line */
						hdr = 0;
					eol = 1;
				} else if (b[i] != '\r')
					eol = 0;
			}
			if (hdr)
				continue;
			status[ns] = 0;
			if (strncmp(status, "HTTP/", 5) || !strstr(status, " 200")) {
				for (i = 0; status[i]; i++)
					if (status[i] == '\r' || status[i] == '\n')
						status[i] = 0;
				fdprintf(2, "pkg: %s: %s\n", url, status[0] ? status : "no answer");
				close(s);
				return -1;
			}
			body = b + i;
			n -= i;
		}
		for (i = 0; i < n; ) {
			e = write(out, body + i, n - i);
			if (e <= 0) {
				fdprintf(2, "pkg: write: %s\n", strerror(errno));
				close(s);
				return -1;
			}
			i += e;
		}
	}
	close(s);
	if (n < 0 || hdr) {
		fdprintf(2, "pkg: %s: %s\n", url, n < 0 ? strerror(errno) : "no answer");
		return -1;
	}
	return 0;
}

/* NODE::spec by way of dncopy */
static int fetch_dn(const char *spec, const char *dest)
{
	int kid;
	if ((kid = fork()) < 0)
		die("fork", 0);
	if (!kid) {
		int i;
		for (i = 3; i < 32; i++)
			close(i);
		execl("/bin/dncopy", "dncopy", "-b", spec, dest, (char *)0);
		fdprintf(2, "pkg: /bin/dncopy: %s\n", strerror(errno));
		_exit(1);
	}
	return reap(kid);
}

/* url (or a path) to the file dest */
static int fetch(const char *url, const char *dest)
{
	int out, in, r;
	if ((out = open(dest, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) {
		fdprintf(2, "pkg: %s: %s\n", dest, strerror(errno));
		return -1;
	}
	if (!strncmp(url, "http://", 7))
		r = fetch_http(url, out);
	else if (isdn(url)) {
		close(out);
		out = -1;
		r = fetch_dn(url, dest);
	} else {
		if (!strncmp(url, "file:", 5))
			url += 5;
		if ((in = open(url, O_RDONLY)) < 0) {
			fdprintf(2, "pkg: %s: %s\n", url, strerror(errno));
			r = -1;
		} else {
			r = copyfd(in, out) < 0 ? -1 : 0;
			close(in);
		}
	}
	if (out >= 0)
		close(out);
	if (r < 0)
		unlink(dest);
	return r;
}

/* size and CRC-32C of a file */
static int filecrc(const char *path, u32 *size, u32 *crc)
{
	u8 b[512];
	int fd = open(path, O_RDONLY), n;
	u32 c = 0xffffffffUL, sz = 0;
	if (fd < 0)
		return -1;
	while ((n = read(fd, b, sizeof b)) > 0) {
		c = crc32c(c, b, n);
		sz += n;
	}
	close(fd);
	*size = sz;
	*crc = ~c;
	return n < 0 ? -1 : 0;
}

/* ---- running tar ---- */

/* tar with these arguments, its standard output a pipe if rd: the pipe's end, and kid its process */
static int tar(const char *a, const char *b, const char *c, const char *d, const char *e, int rd, int *kid)
{
	int p[2] = {-1, -1}, i;
	if (rd && pipe(p) < 0)
		die("pipe", 0);
	if ((*kid = fork()) < 0)
		die("fork", 0);
	if (!*kid) {
		if (rd)
			dup2(p[1], 1);
		for (i = 3; i < 32; i++)
			close(i);
		execl("/bin/tar", "tar", a, b, c, d, e, (char *)0);
		fdprintf(2, "pkg: /bin/tar: %s\n", strerror(errno));
		_exit(1);
	}
	if (rd)
		close(p[1]);
	return rd ? p[0] : -1;
}

static int reap(int kid)
{
	int w, st = 0;
	while ((w = wait(&st)) >= 0 && w != kid)
		;
	return w == kid && !st ? 0 : -1;
}

/* the +CONTROL of a package file, into rec */
static int control(const char *file, char *rec, int max)
{
	int kid, fd, n = 0, r;
	mkdir(ROOT "/tmp", 0755);
	unlink(ROOT "/tmp/+CONTROL");
	tar("xf", file, "-C", ROOT "/tmp", "+CONTROL", 0, &kid);
	r = reap(kid);
	if (r < 0 || (fd = open(ROOT "/tmp/+CONTROL", O_RDONLY)) < 0) {
		fdprintf(2, "pkg: %s: not a package (no +CONTROL)\n", file);
		return -1;
	}
	while (n < max - 1 && (r = read(fd, rec + n, max - 1 - n)) > 0)
		n += r;
	close(fd);
	unlink(ROOT "/tmp/+CONTROL");
	rec[n] = 0;
	return 0;
}

/* ---- installed packages ---- */

static int validname(const char *s)
{
	int n = 0;
	for (; *s; s++, n++)
		if (!((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '+' || *s == '.' || *s == '_'))
			return 0;
	return n > 0 && n < NAMELEN;
}

static char *installed(const char *name, char *rec, int max)
{
	char key[NAMELEN + 4];
	sprintf(key, "i:%s", name);
	return get(sdb, key, rec, max);
}

/* is word one of the comma and space separated words of list */
static int hasword(const char *list, const char *w)
{
	int n = strlen(w);
	const char *p = list;
	while (*p) {
		while (*p == ' ' || *p == ',')
			p++;
		if (!strncmp(p, w, n) && (p[n] == 0 || p[n] == ',' || p[n] == ' '))
			return 1;
		while (*p && *p != ',' && *p != ' ')
			p++;
	}
	return 0;
}

static void listpath(char *b, const char *name, const char *ext)
{
	sprintf(b, ROOT "/list/%s%s", name, ext);
}

/* "dir/file" of the lines tar prints, with / before: 0 for what is not a file of the package */
static char *member(char *line)
{
	int n;
	while (line[0] == '.' && line[1] == '/')
		line += 2;
	while (*line == '/')
		line++;
	n = strlen(line);
	if (!n || line[n - 1] == '/' || line[0] == '+')
		return 0;
	*--line = '/';
	return line;
}

/* sh script action name version: 0 if it ended well */
static int runscript(const char *script, const char *action, const char *name, const char *ver)
{
	int kid, i;
	flush();
	if ((kid = fork()) < 0)
		die("fork", 0);
	if (!kid) {
		for (i = 3; i < 32; i++)
			close(i);
		chdir("/");
		execl("/bin/sh", "sh", script, action, name, ver, (char *)0);
		fdprintf(2, "pkg: /bin/sh: %s\n", strerror(errno));
		_exit(1);
	}
	return reap(kid);
}

/* a file tar put at the top of / (+INSTALL, +REMOVE), moved to dest; it need not be there */
static int takeaway(const char *name, const char *dest)
{
	int in, out, r;
	char from[16];
	sprintf(from, "/%s", name);
	if (rename(from, dest) == 0)
		return 0;
	if ((in = open(from, O_RDONLY)) < 0)
		return -1;
	if ((out = open(dest, O_WRONLY | O_CREAT | O_TRUNC, 0755)) < 0) {
		close(in);
		return -1;
	}
	r = copyfd(in, out);
	close(in);
	close(out);
	unlink(from);
	return r;
}

static void rmparents(char *path)
{
	char *s;
	while ((s = strrchr(path, '/')) && s != path) {
		*s = 0;
		if (rmdir(path) < 0)
			break;
	}
}

static int remove_pkg(const char *name, int quiet);

/* Install the package file; rec is its control.  0 if done. */
static int install_file(const char *file, const char *rec)
{
	char name[NAMELEN], ver[32], deps[200], oldver[32], key[160], own[NAMELEN], line[160], lst[64], lnew[64];
	static char old[REC];
	char *path;
	int kid, fd, n = 0, hadold, clash = 0, hasinst;
	char scr[64], rscr[64];
	struct rd r;
	FILE *f;

	if (!field(rec, "Package", name, sizeof name) || !validname(name))
		return fdprintf(2, "pkg: %s: no good Package in +CONTROL\n", file), -1;
	if (!field(rec, "Version", ver, sizeof ver))
		return fdprintf(2, "pkg: %s: no Version in +CONTROL\n", file), -1;
	if (!field(rec, "Depends", deps, sizeof deps))
		deps[0] = 0;
	hadold = installed(name, old, sizeof old) != 0;
	if (hadold) {
		if (!field(old, "Version", oldver, sizeof oldver))
			oldver[0] = 0;
		if (!strcmp(oldver, ver) && !force)
			return printf("%s %s is already installed\n", name, ver), 0;
	}
	listpath(lst, name, "");
	listpath(lnew, name, ".new");

	/* what it holds, and who has them already */
	fd = tar("tf", file, 0, 0, 0, 1, &kid);
	if (!(f = fopen(lnew, "w")))
		die(lnew, 0);
	r.fd = fd;
	r.n = r.i = 0;
	while (rdline(&r, line, sizeof line) >= 0) {
		if (!(path = member(line)))
			continue;
		if (strlen(path) > 120) {
			fdprintf(2, "pkg: %s: %s: name too long\n", name, path);
			clash++;
			continue;
		}
		sprintf(key, "f:%s", path);
		if (get(sdb, key, own, sizeof own) && strcmp(own, name)) {
			fdprintf(2, "pkg: %s is in %s as well\n", path, own);
			clash++;
		}
		fprintf(f, "%s\n", path);
		n++;
	}
	close(fd);
	fclose(f);
	if (reap(kid) < 0 || (clash && !force)) {
		unlink(lnew);
		if (!clash)
			fdprintf(2, "pkg: %s: cannot read the archive\n", file);
		else
			fdprintf(2, "pkg: %s not installed (-f to overwrite)\n", name);
		return -1;
	}

	printf("%s %s %s (%d files)\n", hadold ? "Upgrading" : "Installing", name, ver, n);
	flush();
	tar("xf", file, "-C", "/", 0, 0, &kid);
	if (reap(kid) < 0) {
		fdprintf(2, "pkg: %s: tar failed; its list is in %s\n", name, lnew);
		return -1;
	}
	unlink("/+CONTROL");
	sprintf(scr, ROOT "/tmp/%s.install", name);
	sprintf(rscr, ROOT "/list/%s.remove", name);
	unlink(scr);
	unlink(rscr);
	hasinst = takeaway("+INSTALL", scr) == 0;
	takeaway("+REMOVE", rscr);

	/* the old package's own files that this one has not */
	if (hadold && rdopen(&r, lst) == 0) {
		while (rdline(&r, line, sizeof line) >= 0) {
			sprintf(key, "f:%s", line);
			dbm_delete(sdb, dat(key));
		}
		rdclose(&r);
	}
	rdopen(&r, lnew);
	while (rdline(&r, line, sizeof line) >= 0) {
		sprintf(key, "f:%s", line);
		put(sdb, key, name);
	}
	rdclose(&r);
	if (hadold && rdopen(&r, lst) == 0) {
		while (rdline(&r, line, sizeof line) >= 0) {
			sprintf(key, "f:%s", line);
			if (!get(sdb, key, own, sizeof own)) {
				unlink(line);
				rmparents(line);
			}
		}
		rdclose(&r);
	}
	rename(lnew, lst);
	sprintf(key, "i:%s", name);
	sprintf(old, "Version: %s\nDepends: %s\n", ver, deps);
	put(sdb, key, old);
	if (hasinst) {
		int bad = runscript(scr, hadold ? "upgrade" : "install", name, ver);
		unlink(scr);
		if (bad) {
			fdprintf(2, "pkg: %s: its install script failed (the package is installed)\n", name);
			return -1;
		}
	}
	return 0;
}

/* ---- finding in the index ---- */

static char *avail(const char *name, char *rec, int max)
{
	return get(adb, name, rec, max);
}

static int depth;

static int install_name(const char *name);

/* the packages named in deps, installed first (a process has an 8 KB stack: this
 * and install_name, which recurse, keep their buffers small) */
static int needs(const char *deps)
{
	char w[NAMELEN], have[4];
	const char *p;
	int i;
	for (p = deps; *p; ) {
		while (*p == ' ' || *p == ',')
			p++;
		for (i = 0; *p && *p != ' ' && *p != ',' && i < NAMELEN - 1; )
			w[i++] = *p++;
		w[i] = 0;
		if (!i)
			continue;
		if (installed(w, have, sizeof have))
			continue;
		if (install_name(w) < 0 && !force)
			return -1;
	}
	return 0;
}

static char srec[REC];		/* a record being looked at: used, then left, around a call of install_name */

static void getsum(const char *rec, u32 *size, u32 *crc)
{
	char v[16];
	*size = field(rec, "Size", v, sizeof v) ? strtoul(v, 0, 10) : 0;
	*crc = field(rec, "CRC", v, sizeof v) ? strtoul(v, 0, 16) : 0;
}

/* Fetch what the index says of name into the cache, check it, and install it
 * (the files of its needs first).  0 if done. */
static int get_and_install(const char *name)
{
	char deps[200], url[260], fn[64], tmp[96], base[128];
	u32 size, crc, wantsize, wantcrc;
	int r = 0;

	if (!avail(name, srec, sizeof srec)) {
		fdprintf(2, "pkg: no package %s (pkg update?)\n", name);
		return -1;
	}
	if (!field(srec, "Depends", deps, sizeof deps))
		deps[0] = 0;
	if (!field(srec, "Filename", fn, sizeof fn) || fn[0] == '/' || strstr(fn, "..") ||
	    !field(srec, "Repo", base, sizeof base)) {
		fdprintf(2, "pkg: %s: no good Filename in the index\n", name);
		return -1;
	}
	getsum(srec, &wantsize, &wantcrc);
	if (++depth > MAXDEPTH) {
		fdprintf(2, "pkg: %s: needs go too deep\n", name);
		depth--;
		return -1;
	}
	if (needs(deps) < 0)
		r = -1;
	depth--;
	if (r < 0)
		return -1;
	joinurl(url, base, fn);
	sprintf(tmp, ROOT "/cache/%s", strrchr(fn, '/') ? strrchr(fn, '/') + 1 : fn);
	printf("Get: %s\n", url);
	flush();
	if (fetch(url, tmp) < 0)
		return -1;
	if (filecrc(tmp, &size, &crc) < 0 || (wantsize && size != wantsize) || (wantcrc && crc != wantcrc)) {
		fdprintf(2, "pkg: %s: wrong size or checksum%s\n", fn, force ? ", going on" : "");
		if (!force)
			return -1;
	}
	if (control(tmp, srec, sizeof srec) < 0 || install_file(tmp, srec) < 0)
		return -1;
	unlink(tmp);
	return 0;
}

static int install_name(const char *name)
{
	char have[4];
	if (installed(name, have, sizeof have) && !force)
		return 0;
	return get_and_install(name);
}

/* ---- commands ---- */

static void cmd_update(void)
{
	int i, got = 0, n = 0;
	char tmp[] = ROOT "/cache/Packages", line[200], rec[REC], *nl, name[NAMELEN], ver[32], cur[REC], curv[32], url[160];
	struct rd r;
	int inrec, len;

	need_root();
	ensure_dirs();
	if (!nrepo)
		die("no repository: add a line, such as http://host/dir, to " SOURCES, 0);
	closedbs();
	unlink(AVAIL ".dir");
	unlink(AVAIL ".pag");
	adb = opendb(AVAIL, 1);
	for (i = 0; i < nrepo; i++) {
		joinurl(url, repo[i], "Packages");
		printf("Get: %s\n", url);
		flush();
		if (fetch(url, tmp) < 0) {
			errors++;
			continue;
		}
		got++;
		rdopen(&r, tmp);
		rec[0] = 0;
		len = 0;
		inrec = 0;
		for (;;) {
			int l = rdline(&r, line, sizeof line);
			if (l > 0 && line[l - 1] == '\r')
				line[--l] = 0;
			if (l > 0) {
				if (len + l + 1 < REC - 140 - (int)strlen(repo[i])) {
					strcpy(rec + len, line);
					len += l;
					rec[len++] = '\n';
					rec[len] = 0;
				}
				inrec = 1;
				continue;
			}
			if (inrec) {
				if (field(rec, "Package", name, sizeof name) && validname(name) &&
				    field(rec, "Version", ver, sizeof ver) && strstr(rec, "Filename:")) {
					sprintf(rec + len, "Repo: %s\n", repo[i]);
					if (!avail(name, cur, sizeof cur) ||
					    (field(cur, "Version", curv, sizeof curv) && vcmp(ver, curv) > 0))
						n += put(adb, name, rec) == 0;
				}
				rec[0] = 0;
				len = 0;
				inrec = 0;
			}
			if (l < 0)
				break;
		}
		rdclose(&r);
		unlink(tmp);
	}
	(void)nl;
	printf("%d packages available\n", n);
	if (!got)
		exit(1);
}

static void need_avail(void)
{
	if (!adb && !(adb = opendb(AVAIL, 0)))
		fdprintf(2, "pkg: no index: run pkg update\n"), exit(1);
}

static void cmd_install(int argc, char **argv)
{
	int i;
	static char rec[REC];
	char have[4];
	need_root();
	ensure_dirs();
	closedbs();
	sdb = opendb(STATUS, 1);
	adb = opendb(AVAIL, 0);
	for (i = 0; i < argc; i++) {
		if (strchr(argv[i], '/') || strstr(argv[i], ".pkg")) {	/* a file */
			if (control(argv[i], rec, sizeof rec) < 0) {
				errors++;
				continue;
			}
			char deps[200];
			if (!field(rec, "Depends", deps, sizeof deps))
				deps[0] = 0;
			depth = 0;
			if (needs(deps) < 0 || install_file(argv[i], rec) < 0)
				errors++;
		} else {
			depth = 0;
			if (installed(argv[i], have, sizeof have) && !force)
				printf("%s is already the newest version\n", argv[i]);
			else if (install_name(argv[i]) < 0)
				errors++;
		}
	}
}

/* the installed packages that need name (a name of one in b), 0 if none */
static int needed_by(const char *name, char *who)
{
	datum k, v;
	static char rec[REC];
	char deps[200];
	for (k = dbm_firstkey(sdb); k.dptr; k = dbm_nextkey(sdb)) {
		if (k.dsize < 3 || k.dptr[0] != 'i' || k.dptr[1] != ':')
			continue;
		v = dbm_fetch(sdb, k);
		if (!v.dptr || v.dsize >= REC)
			continue;
		memcpy(rec, v.dptr, v.dsize);
		rec[v.dsize] = 0;
		if (field(rec, "Depends", deps, sizeof deps) && hasword(deps, name)) {
			int n = k.dsize - 2;
			if (n > NAMELEN - 1)
				n = NAMELEN - 1;
			memcpy(who, k.dptr + 2, n);
			who[n] = 0;
			return 1;
		}
	}
	return 0;
}

static int remove_pkg(const char *name, int quiet)
{
	static char rec[REC];
	char who[NAMELEN], lst[64], line[160], key[160];
	struct rd r;
	int n = 0;
	(void)quiet;
	if (!installed(name, rec, sizeof rec)) {
		fdprintf(2, "pkg: %s is not installed\n", name);
		return -1;
	}
	if (needed_by(name, who) && !force) {
		fdprintf(2, "pkg: %s is needed by %s (-f to remove it anyway)\n", name, who);
		return -1;
	}
	printf("Removing %s\n", name);
	flush();
	{
		char rscr[64], ver[32];
		sprintf(rscr, ROOT "/list/%s.remove", name);
		if (access(rscr, 0) == 0) {
			if (!field(rec, "Version", ver, sizeof ver))
				ver[0] = 0;
			if (runscript(rscr, "remove", name, ver) && !force) {
				fdprintf(2, "pkg: %s: its remove script failed (-f to remove it anyway)\n", name);
				return -1;
			}
			unlink(rscr);
		}
	}
	listpath(lst, name, "");
	if (rdopen(&r, lst) == 0) {
		while (rdline(&r, line, sizeof line) >= 0) {
			sprintf(key, "f:%s", line);
			dbm_delete(sdb, dat(key));
			if (unlink(line) == 0)
				n++;
			rmparents(line);
		}
		rdclose(&r);
	}
	sprintf(key, "i:%s", name);
	dbm_delete(sdb, dat(key));
	unlink(lst);
	return 0;
}

static void cmd_remove(int argc, char **argv)
{
	int i;
	need_root();
	closedbs();
	sdb = opendb(STATUS, 1);
	for (i = 0; i < argc; i++)
		if (remove_pkg(argv[i], 0) < 0)
			errors++;
}

static void cmd_upgrade(void)
{
	static char rec[REC], arec[REC];
	char names[16][NAMELEN], ver[32], av[32];
	int n = 0, i, more = 0;
	datum k, v;
	need_root();
	ensure_dirs();
	closedbs();
	sdb = opendb(STATUS, 1);
	need_avail();
	for (k = dbm_firstkey(sdb); k.dptr; k = dbm_nextkey(sdb)) {
		if (k.dsize < 3 || k.dptr[0] != 'i' || k.dptr[1] != ':')
			continue;
		v = dbm_fetch(sdb, k);
		if (!v.dptr || v.dsize >= REC)
			continue;
		memcpy(rec, v.dptr, v.dsize);
		rec[v.dsize] = 0;
		k.dsize -= 2;
		if (k.dsize > NAMELEN - 1)
			continue;
		memcpy(names[n], k.dptr + 2, k.dsize);
		names[n][k.dsize] = 0;
		if (!field(rec, "Version", ver, sizeof ver) || !avail(names[n], arec, sizeof arec) ||
		    !field(arec, "Version", av, sizeof av) || vcmp(av, ver) <= 0)
			continue;
		if (n < 16)
			n++;
		else
			more = 1;
	}
	if (!n)
		return (void)printf("Everything is up to date\n");
	for (i = 0; i < n; i++) {
		depth = 0;
		if (get_and_install(names[i]) < 0)
			errors++;
	}
	if (more)
		printf("More to upgrade: run pkg upgrade again\n");
}

static void cmd_search(const char *text)
{
	datum k, v;
	char rec[REC], name[NAMELEN], ver[32], desc[100], ins[REC];
	int n = 0;
	need_avail();
	sdb = opendb(STATUS, 0);
	for (k = dbm_firstkey(adb); k.dptr; k = dbm_nextkey(adb)) {
		v = dbm_fetch(adb, k);
		if (!v.dptr || v.dsize >= REC || k.dsize >= NAMELEN)
			continue;
		memcpy(rec, v.dptr, v.dsize);
		rec[v.dsize] = 0;
		memcpy(name, k.dptr, k.dsize);
		name[k.dsize] = 0;
		if (!field(rec, "Version", ver, sizeof ver))
			continue;
		if (!field(rec, "Description", desc, sizeof desc))
			desc[0] = 0;
		if (text && !strstr(name, text) && !strstr(desc, text))
			continue;
		printf("%-16s %-10s %c %s\n", name, ver, installed(name, ins, sizeof ins) ? '*' : ' ', desc);
		n++;
	}
	if (!n)
		printf("Nothing matches\n");
}

static void cmd_show(const char *name)
{
	char rec[REC], ins[REC], v[32];
	need_avail();
	sdb = opendb(STATUS, 0);
	if (!avail(name, rec, sizeof rec)) {
		if (!installed(name, ins, sizeof ins))
			die(name, "unknown package");
		printf("Package: %s\n%sStatus: installed (not in the index)\n", name, ins);
		return;
	}
	fputs(rec, stdout);
	if (installed(name, ins, sizeof ins))
		printf("Installed: %s\n", field(ins, "Version", v, sizeof v) ? v : "?");
	else
		printf("Installed: no\n");
}

static void cmd_list(void)
{
	datum k, v;
	char rec[REC], ver[32], name[NAMELEN];
	int n = 0;
	if (!(sdb = opendb(STATUS, 0))) {
		printf("Nothing installed\n");
		return;
	}
	for (k = dbm_firstkey(sdb); k.dptr; k = dbm_nextkey(sdb)) {
		if (k.dsize < 3 || k.dsize - 2 >= NAMELEN || k.dptr[0] != 'i' || k.dptr[1] != ':')
			continue;
		v = dbm_fetch(sdb, k);
		if (!v.dptr || v.dsize >= REC)
			continue;
		memcpy(rec, v.dptr, v.dsize);
		rec[v.dsize] = 0;
		memcpy(name, k.dptr + 2, k.dsize - 2);
		name[k.dsize - 2] = 0;
		printf("%-16s %s\n", name, field(rec, "Version", ver, sizeof ver) ? ver : "?");
		n++;
	}
	if (!n)
		printf("Nothing installed\n");
}

static void cmd_owns(const char *path)
{
	char key[160], own[NAMELEN];
	if (!(sdb = opendb(STATUS, 0)))
		die("nothing is installed", 0);
	if (strlen(path) > 120)
		die(path, "name too long");
	sprintf(key, "f:%s", path);
	if (!get(sdb, key, own, sizeof own)) {
		fdprintf(2, "pkg: %s: not from a package\n", path);
		exit(1);
	}
	printf("%s: %s\n", path, own);
}

static void cmd_clean(void)
{
	DIR *d;
	struct direct *e;
	char p[160];
	need_root();
	if (!(d = opendir(ROOT "/cache")))
		return;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		sprintf(p, ROOT "/cache/%s", e->d_name);
		unlink(p);
	}
	closedir(d);
}

static void cmd_sources(void)
{
	int i;
	for (i = 0; i < nrepo; i++)
		printf("%s\n", repo[i]);
	if (!nrepo)
		printf("No repositories: see " SOURCES "\n");
}

static void usage(void)
{
	fdprintf(2, "usage: pkg [-f] update | install {name|file.pkg}... | remove name... | upgrade\n"
		    "       pkg search [text] | show name | list | owns /path | sources | clean\n");
	exit(1);
}

int main(int argc, char **argv)
{
	const char *c;
	if (argc > 1 && !strcmp(argv[1], "-f")) {
		force = 1;
		argc--, argv++;
	}
	if (argc < 2)
		usage();
	c = argv[1];
	argc -= 2;
	argv += 2;
	readconf();
	if (!strcmp(c, "update"))
		cmd_update();
	else if (!strcmp(c, "install") && argc)
		cmd_install(argc, argv);
	else if ((!strcmp(c, "remove") || !strcmp(c, "purge")) && argc)
		cmd_remove(argc, argv);
	else if (!strcmp(c, "upgrade"))
		cmd_upgrade();
	else if (!strcmp(c, "search"))
		cmd_search(argc ? argv[0] : 0);
	else if (!strcmp(c, "show") && argc == 1)
		cmd_show(argv[0]);
	else if (!strcmp(c, "list"))
		cmd_list();
	else if (!strcmp(c, "owns") && argc == 1)
		cmd_owns(argv[0]);
	else if (!strcmp(c, "clean"))
		cmd_clean();
	else if (!strcmp(c, "sources"))
		cmd_sources();
	else
		usage();
	closedbs();
	return errors ? 1 : 0;
}
