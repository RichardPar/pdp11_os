/* httpd: a small web server.  HTTP/1.0 GET and HEAD of the files under a
 * document root, and /status, a page made on the spot with what sysinfo,
 * df, who, ps and ncp show.
 *
 *	httpd [-f] [-c config] [-p port] [-r root]
 *
 * /etc/httpd (or -c) gives the settings, one a line:
 *	port 80
 *	root /www		the document root
 *	user guest		whose permissions the files are read with
 * and -p and -r override them.  A directory gives its index.html, or a
 * list of what is in it.  No path may hold "..": nothing outside the root
 * is served.  Each connection is a process of its own, as telnetd's are.
 * -f stays in the foreground and logs each request to standard error. */
#include <libc.h>
#include <ctype.h>
#include <strings.h>
#include <time.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/sockreq.h>
#include <sys/dnreq.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static int port = 80, fg;
static char root[64] = "/www", user[16] = "guest";
static int net;

/* ---- output, buffered ---- */

static char ob[1024];
static int on;

static void oflush(void)
{
	if (on && write(net, ob, on) != on)
		_exit(0);		/* the client went */
	on = 0;
}

static void put(const char *s, int n)
{
	while (n > 0) {
		int k = (int)sizeof ob - on < n ? (int)sizeof ob - on : n;
		memcpy(ob + on, s, k);
		on += k, s += k, n -= k;
		if (on == sizeof ob)
			oflush();
	}
}

static void out(const char *fmt, ...)
{
	char b[300];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	put(b, strlen(b));
}

/* Text for HTML: <, > and & escaped. */
static void text(const char *s)
{
	for (; *s; s++)
		if (*s == '<')
			put("&lt;", 4);
		else if (*s == '>')
			put("&gt;", 4);
		else if (*s == '&')
			put("&amp;", 5);
		else
			put(s, 1);
}

static void header(int code, const char *what, const char *type, long len)
{
	out("HTTP/1.0 %d %s\r\nServer: pdp11_os httpd\r\nConnection: close\r\n", code, what);
	if (type)
		out("Content-Type: %s\r\n", type);
	if (len >= 0)
		out("Content-Length: %ld\r\n", len);
	out("\r\n");
}

static void top(const char *title, int refresh)
{
	struct utsname u;
	uname(&u);
	out("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\">\n");
	if (refresh)
		out("<meta http-equiv=\"refresh\" content=\"%d\">\n", refresh);
	out("<title>%s - %s</title>\n<link rel=\"stylesheet\" href=\"/style.css\">\n</head><body>\n", title, u.nodename);
	out("<header><div class=\"lights\">");
	{
		int i;
		long t = time(0);
		for (i = 0; i < 16; i++)	/* the front panel's lamps: the time */
			out("<span class=\"%s\"></span>", t >> (15 - i) & 1 ? "on" : "off");
	}
	out("</div><h1>%s</h1><nav><a href=\"/\">Welcome</a> <a href=\"/status\">Status</a></nav></header>\n<main>\n", u.nodename);
}

static void bottom(void)
{
	struct utsname u;
	uname(&u);
	out("</main>\n<footer>%s %s on a PDP-11 &middot; served by httpd</footer>\n</body></html>\n", u.sysname, u.release);
}

static void error(int code, const char *what, const char *why, int head)
{
	char b[400];
	int n;
	n = snprintf(b, sizeof b, "<!DOCTYPE html>\n<html><head><title>%d %s</title>"
		     "<link rel=\"stylesheet\" href=\"/style.css\"></head><body><main>"
		     "<h2>%d %s</h2><p>%s</p><p><a href=\"/\">Welcome page</a></p></main></body></html>\n",
		     code, what, code, what, why);
	header(code, what, "text/html", n);
	if (!head)
		put(b, n);
}

/* ---- the status page ---- */

static void bar(unsigned used, unsigned total)
{
	unsigned pc = total ? (unsigned)((unsigned long)used * 100 / total) : 0;
	out("<div class=\"bar\"><div style=\"width:%u%%\" class=\"%s\"></div></div>", pc, pc > 90 ? "full" : "");
}

static void row(const char *what)
{
	out("<tr><th>%s</th><td>", what);
}

static void status(int head)
{
	static struct pinfo tab[40];
	struct machinfo m;
	struct minfo k;
	struct utsname u;
	struct timespec t;
	struct ifinfo f;
	struct dninfo d;
	struct dfree df;
	struct utmp ut;
	struct passwd pw;
	char b[40], n[8];
	long up, now = time(0);
	int i, fd, any, np = 0;

	header(200, "OK", "text/html", -1);
	if (head)
		return;
	top("Status", 30);
	machinfo(&m);
	getmem(&k);
	uname(&u);
	clock_gettime(CLOCK_MONOTONIC, &t);
	up = t.tv_sec;

	out("<section><h2>System</h2><table>\n");
	row("System");
	out("%s release %s, host %s</td></tr>\n", u.sysname, u.release, u.nodename);
	row("Time");
	text(ctime(&now));
	out("</td></tr>\n");
	row("Up");
	if (up >= 86400L)
		out("%ld day%s, ", up / 86400, up >= 172800L ? "s" : "");
	out("%ld:%02ld:%02ld</td></tr>\n", up / 3600 % 24, up / 60 % 60, up % 60);
	row("Processor");
	out("%s, %s</td></tr>\n", m.cpu == M_1170 ? "PDP-11/70" : m.cpu == M_J11 ? "J-11" : "PDP-11",
	    m.fpu ? "FP11 floating point" : "floating point in software");
	row("Memory");
	out("%u KB: kernel %u, cache %u, programs %u, free %u", m.mem, k.kernel, k.cache,
	    k.total - k.kernel - k.cache - k.free, k.free);
	bar(k.total - k.free, k.total);
	out("</td></tr>\n");
	row("Processes");
	out("%u of %u, %u open files of %u</td></tr>\n", k.procs, k.nproc, k.files, k.nfile);
	out("</table></section>\n");

	out("<section><h2>Disks</h2><table><tr><th>Disk</th><th>On</th><th>Size</th><th>Free</th><th></th></tr>\n");
	for (i = 0; i < 20; i++) {
		if (getdf(i, &df) < 0)
			continue;
		out("<tr><td>%s</td><td>", i ? diskname(i - 1, n) : "rp0");
		text(df.on);
		out("</td><td>%lu KB</td><td>%lu KB</td><td>", df.nblocks / 2, df.nfree / 2);
		bar((unsigned)((df.nblocks - df.nfree) / 16), (unsigned)(df.nblocks / 16));
		out("</td></tr>\n");
	}
	out("</table></section>\n");

	out("<section><h2>Network</h2><table>\n");
	row("TCP/IP");
	if (ifget(&f) == 0)
		out("%u.%u.%u.%u%s%s, %lu frames in, %lu out", f.addr[0], f.addr[1], f.addr[2], f.addr[3],
		    f.flags & IF_DHCP ? " (DHCP)" : "", f.flags & IF_UP ? "" : " (down)", f.rx, f.tx);
	else
		out("not running");
	out("</td></tr>\n");
	row("DECnet");
	if (dnet_info(&d) == 0) {
		memcpy(b, d.name, 8);
		b[8] = 0;
		out("node %u.%u (", d.addr >> 10, d.addr & 01777);
		text(b);
		out("), %u of %u links", d.links, d.maxlinks);
		if (d.router)
			out(", router %u.%u", d.router >> 10, d.router & 01777);
	} else
		out("not running");
	out("</td></tr>\n</table></section>\n");

	out("<section><h2>Users</h2><table><tr><th>User</th><th>Line</th><th>Since</th></tr>\n");
	any = 0;
	if ((fd = open("/etc/utmp", O_RDONLY)) >= 0) {
		while (read(fd, &ut, sizeof ut) == sizeof ut) {
			time_t w = ut.time;
			char nm[9], ln[9];
			if (!ut.name[0])
				continue;
			memcpy(nm, ut.name, 8), nm[8] = 0;
			memcpy(ln, ut.line, 8), ln[8] = 0;
			out("<tr><td>");
			text(nm);
			out("</td><td>");
			text(ln);
			out("</td><td>");
			strncpy(b, ctime(&w), sizeof b - 1);
			b[sizeof b - 1] = 0;
			if (strchr(b, '\n'))
				*strchr(b, '\n') = 0;
			text(b);
			out("</td></tr>\n");
			any = 1;
		}
		close(fd);
	}
	if (!any)
		out("<tr><td colspan=\"3\">nobody</td></tr>\n");
	out("</table></section>\n");

	out("<section><h2>Processes</h2><table><tr><th>PID</th><th>User</th><th>KB</th><th>Time</th><th>Command</th></tr>\n");
	for (i = 0; np < (int)(sizeof tab / sizeof tab[0]) && getproc(i, &tab[np]) == 0; i++)
		if (tab[np].state != P_FREE)
			np++;
	for (i = 1; i < np; i++) {	/* in order of PID, as ps lists them */
		struct pinfo t = tab[i];
		int j;
		for (j = i; j > 0 && tab[j - 1].pid > t.pid; j--)
			tab[j] = tab[j - 1];
		tab[j] = t;
	}
	for (i = 0; i < np; i++) {
		struct pinfo *p = &tab[i];
		unsigned long s = p->ticks / 60;
		char c[DIRSIZ + 1];
		if (!getpwuid(p->uid, &pw))
			sprintf(pw.name, "%u", p->uid);
		memcpy(c, p->comm, DIRSIZ), c[DIRSIZ] = 0;
		out("<tr><td>%u</td><td>%s</td><td>%u</td><td>%lu:%02lu</td><td>", p->pid, pw.name, p->kbytes, s / 60, s % 60);
		text(c);
		out("</td></tr>\n");
	}
	out("</table></section>\n");
	bottom();
}

/* ---- files ---- */

static const char *type(const char *p)
{
	static const char *const t[] = {
		".html", "text/html", ".htm", "text/html", ".css", "text/css",
		".txt", "text/plain", ".c", "text/plain", ".h", "text/plain", ".js", "text/javascript",
		".png", "image/png", ".gif", "image/gif", ".jpg", "image/jpeg", ".svg", "image/svg+xml",
		".ico", "image/x-icon", 0 };
	const char *e = strrchr(p, '.');
	int i;
	if (e && !strchr(e, '/'))
		for (i = 0; t[i]; i += 2)
			if (!strcasecmp(e, t[i]))
				return t[i + 1];
	return "application/octet-stream";
}

static void listing(const char *url, const char *path, int head)
{
	struct dirent de;
	struct stat st;
	char p[200], nm[DIRSIZ + 1];
	int fd = open(path, O_RDONLY);
	header(200, "OK", "text/html", -1);
	if (head) {
		close(fd);
		return;
	}
	top("Index", 0);
	out("<section><h2>Index of ");
	text(url);
	out("</h2><table>\n");
	while (read(fd, &de, sizeof de) == sizeof de) {
		if (!de.d_ino)
			continue;
		memcpy(nm, de.d_name, DIRSIZ), nm[DIRSIZ] = 0;
		if (nm[0] == '.')
			continue;
		snprintf(p, sizeof p, "%s/%s", path, nm);
		if (stat(p, &st) < 0)
			continue;
		out("<tr><td><a href=\"%s%s%s%s\">", url, url[strlen(url) - 1] == '/' ? "" : "/", nm,
		    (st.st_mode & S_IFMT) == S_IFDIR ? "/" : "");
		text(nm);
		out("%s</a></td><td>%ld</td></tr>\n", (st.st_mode & S_IFMT) == S_IFDIR ? "/" : "", (long)st.st_size);
	}
	close(fd);
	out("</table></section>\n");
	bottom();
}

static void file(const char *url, int head)
{
	char path[200], b[512];
	struct stat st;
	int fd, n;
	if (strstr(url, "..") || url[0] != '/') {
		error(403, "Forbidden", "That path is not served.", head);
		return;
	}
	snprintf(path, sizeof path, "%s%s", root, url);
	if (stat(path, &st) < 0) {
		error(404, "Not Found", "There is no such page here.", head);
		return;
	}
	if ((st.st_mode & S_IFMT) == S_IFDIR) {
		char ix[220];
		if (url[strlen(url) - 1] != '/') {	/* so relative links work */
			out("HTTP/1.0 301 Moved\r\nLocation: %s/\r\nContent-Length: 0\r\nConnection: close\r\n\r\n", url);
			return;
		}
		snprintf(ix, sizeof ix, "%sindex.html", path);
		if (stat(ix, &st) < 0) {
			listing(url, path, head);
			return;
		}
		strcpy(path, ix);
	}
	if ((fd = open(path, O_RDONLY)) < 0) {
		error(403, "Forbidden", "That file may not be read.", head);
		return;
	}
	header(200, "OK", type(path), (long)st.st_size);
	if (!head) {
		oflush();
		while ((n = read(fd, b, sizeof b)) > 0)
			if (write(net, b, n) != n)
				break;
	}
	close(fd);
}

/* %xx to the byte; the query dropped. */
static void decode(char *s)
{
	char *o = s;
	for (; *s && *s != '?' && *s != '#'; s++)
		if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
			char h[3] = { s[1], s[2], 0 };
			*o++ = (char)strtol(h, 0, 16);
			s += 2;
		} else
			*o++ = *s;
	*o = 0;
}

static void serve(void)
{
	static char req[1024];
	char *meth, *url, *ver;
	struct pollfd p;
	int n = 0, k, head;

	/* the request, up to its blank line, within 20 seconds */
	p.fd = net;
	p.events = POLLIN;
	while (n < (int)sizeof req - 1 && !strstr(req, "\r\n\r\n") && !strstr(req, "\n\n")) {
		if (poll(&p, 1, 20000) <= 0 || (k = read(net, req + n, sizeof req - 1 - n)) <= 0)
			return;
		req[n += k] = 0;
	}
	meth = strtok(req, " \r\n");
	url = strtok(0, " \r\n");
	ver = strtok(0, "\r\n");
	if (fg)
		fprintf(stderr, "httpd: %s %s\n", meth ? meth : "?", url ? url : "?");
	if (!meth || !url) {
		error(400, "Bad Request", "That was not an HTTP request.", 0);
		oflush();
		return;
	}
	(void)ver;
	head = !strcmp(meth, "HEAD");
	if (!head && strcmp(meth, "GET"))
		error(501, "Not Implemented", "Only GET and HEAD are served here.", 0);
	else {
		decode(url);
		if (!strcmp(url, "/status") || !strcmp(url, "/status.html"))
			status(head);
		else
			file(url, head);
	}
	oflush();
}

static void config(const char *f)
{
	char l[120], *k, *v;
	FILE *fp = fopen(f, "r");
	if (!fp)
		return;
	while (fgets(l, sizeof l, fp)) {
		if (l[0] == '#' || !(k = strtok(l, " \t\n")) || !(v = strtok(0, " \t\n")))
			continue;
		if (!strcmp(k, "port"))
			port = atoi(v);
		else if (!strcmp(k, "root"))
			strncpy(root, v, sizeof root - 1);
		else if (!strcmp(k, "user"))
			strncpy(user, v, sizeof user - 1);
	}
	fclose(fp);
}

int main(int argc, char **argv)
{
	struct sockaddr_in sin;
	struct passwd pw;
	const char *conf = "/etc/httpd", *r = 0;
	int s, c, pid, one = 1, i, p = 0;

	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-c") && i + 1 < argc)
			conf = argv[++i];
	config(conf);
	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-f"))
			fg = 1;
		else if (!strcmp(argv[i], "-c") && i + 1 < argc)
			i++;
		else if (!strcmp(argv[i], "-p") && i + 1 < argc)
			p = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-r") && i + 1 < argc)
			r = argv[++i];
		else {
			fprintf(stderr, "usage: httpd [-f] [-c config] [-p port] [-r root]\n");
			return 2;
		}
	if (p)
		port = p;
	if (r)
		strncpy(root, r, sizeof root - 1);
	if (strlen(root) > 1 && root[strlen(root) - 1] == '/')
		root[strlen(root) - 1] = 0;
	{
		struct stat st;
		if (stat(root, &st) < 0 || (st.st_mode & S_IFMT) != S_IFDIR) {
			fprintf(stderr, "httpd: %s: not a directory\n", root);
			return 1;
		}
	}
	if (getuid() == 0 && !getpwnam(user, &pw)) {
		fprintf(stderr, "httpd: %s: no such user\n", user);
		return 1;
	}
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
		perror("httpd: socket (is netd running?)");
		return 1;
	}
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	memset(&sin, 0, sizeof sin);
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_ANY);
	sin.sin_port = htons(port);
	if (bind(s, (struct sockaddr *)&sin, sizeof sin) < 0 || listen(s, 4) < 0) {
		perror("httpd: bind");
		return 1;
	}
	if (getuid() == 0) {		/* the port is ours: no need to be root */
		setgid(pw.gid);
		setuid(pw.uid);
	}
	if (!fg) {
		if ((pid = fork()) != 0)
			return pid < 0;
		setsid();
		close(0);
		open("/dev/null", O_RDWR);
		dup2(0, 1);
		dup2(0, 2);
	}
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, fg ? SIG_DFL : SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	for (;;) {
		if ((c = accept(s, 0, 0)) < 0) {
			if (errno != EINTR)
				sleep(1);
			continue;
		}
		/* Fork twice: init adopts each connection's process. */
		if ((pid = fork()) == 0) {
			if (fork() == 0) {
				close(s);
				net = c;
				serve();
				close(c);
				_exit(0);
			}
			_exit(0);
		}
		close(c);
		if (pid > 0)
			waitpid(pid, 0, 0);
	}
}
