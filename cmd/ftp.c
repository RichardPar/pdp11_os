/* ftp: file transfer client (RFC 959).
 *
 *	ftp [-Ainv] [host [port]]
 *
 * Commands come from standard input: a terminal, or a file of them, which
 * ends with status 1 if one failed.  -A has the server connect to us for
 * the data (PORT) in place of PASV, -i does not ask for each file of mget,
 * mput and mdelete, -n does not log in by itself, -v shows the whole talk.
 * ^C gives up a transfer, or else the connection. */
#include <libc.h>
#include <ctype.h>
#include <strings.h>
#include <time.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define MAXARG 20

static int net = -1;			/* the control connection */
static struct sockaddr_in peer;
static char host[64];
static int binary = 1, passive = 1, asking = 1, autolog = 1, verbose, tty, failed;
static volatile int intr;
static char rep[200];			/* the last reply's last line */
static char b[1024];

static void onint(int s) { signal(s, onint); intr = 1; }

static int ready(int fd, int ev, long ms)
{
	struct pollfd p;
	p.fd = fd;
	p.events = ev;
	return kpoll(&p, 1, ms) > 0;
}

/* What a server says is shown without its control characters: they could be
 * commands to the terminal. */
static void show(const char *s, int n)
{
	for (; n-- > 0; s++)
		if (((u8)*s >= ' ' && *s != 127 && ((u8)*s < 128 || (u8)*s >= 160)) || *s == '\t' || *s == '\n')
			putchar(*s);
}

static int bad(const char *what, const char *why)
{
	printf("%s: %s\n", what, why);
	failed = 1;
	return -1;
}

static void hangup(void)
{
	if (net >= 0)
		close(net);
	net = -1;
}

/* ---- the talk ---- */

/* A whole reply: its number, -1 if the connection is gone.  Shown if it is bad
 * news or loud. */
static int reply(int loud)
{
	static char ib[256];
	static int n, i, of = -1;
	int code = 0, k = 0, first = 1, c, num;
	if (of != net)
		n = i = 0, of = net;
	if (net < 0)
		return -1;
	for (;;) {
		if (i >= n) {
			if (!ready(net, POLLIN, intr ? 0L : -1L) && intr) {
				intr = 0;
				of = -1;
				hangup();
				return bad("\nconnection", "given up");
			}
			i = 0;
			if ((n = read(net, ib, sizeof ib)) <= 0) {
				if (n < 0 && errno == EINTR)
					continue;
				of = -1;
				hangup();
				return bad(host, "the connection was closed");
			}
		}
		c = ib[i++];
		if (c != '\n') {
			if (c && c != '\r' && k < (int)sizeof rep - 1)
				rep[k++] = c;
			continue;
		}
		rep[k] = 0;
		num = k >= 3 && isdigit((u8)rep[0]) && isdigit((u8)rep[1]) && isdigit((u8)rep[2]) ? atoi(rep) : 0;
		if (first)
			code = num;
		if (loud || verbose || code >= 400) {
			show(rep, k);
			putchar('\n');
		}
		first = 0;
		k = 0;
		if (num && num == code && rep[3] != '-')
			break;
	}
	if (code >= 400)
		failed = 1;
	if (code == 421)
		hangup();
	return code;
}

static int say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int say(const char *fmt, ...)
{
	char l[260];
	va_list ap;
	int n;
	if (net < 0)
		return bad("ftp", "not connected");
	va_start(ap, fmt);
	vsnprintf(l, sizeof l - 2, fmt, ap);
	va_end(ap);
	if (verbose)
		printf("---> %s\n", strncmp(l, "PASS ", 5) ? l : "PASS *");
	fflush(stdout);
	n = strlen(l);
	l[n++] = '\r', l[n++] = '\n';
	if (write(net, l, n) != n) {
		hangup();
		return bad(host, "the connection was lost");
	}
	return 0;
}
/* A command that ends in one reply. */
#define ask(loud, ...) (say(__VA_ARGS__) < 0 ? -1 : reply(loud))
static int good(int code) { return code >= 200 && code < 300; }

static int login(const char *name, const char *pw)
{
	char u[40], p[64];
	struct passwd me;
	int r;
	if (!name) {
		if (!getpwuid(getuid(), &me))
			strcpy(me.name, "guest");
		printf("Name (%s): ", me.name);
		fflush(stdout);
		if (fdgetline(0, u, sizeof u) < 0)
			return -1;
		name = u[0] ? u : me.name;
	}
	if ((r = ask(0, "USER %s", name)) == 331) {
		if (!pw) {
			if (getpass("Password: ", p, sizeof p) < 0)
				return -1;
			pw = p;
		}
		r = ask(1, "PASS %s", pw);
	}
	memset(p, 0, sizeof p);
	if (!good(r))
		return bad("login", "refused; try again with: user name");
	return binary ? ask(0, "TYPE I") : 0;
}

static int c_open(int n, char **v)
{
	struct addrinfo hints, *ai;
	int s, e;
	if (net >= 0)
		return bad("ftp", "connected already; close first");
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if ((e = getaddrinfo(v[1], n > 2 ? v[2] : "21", &hints, &ai)))
		return bad(v[1], gai_strerror(e));
	memcpy(&peer, ai->ai_addr, sizeof peer);
	freeaddrinfo(ai);
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0)
		return bad("socket (is netd running?)", strerror(errno));
	if (connect(s, (struct sockaddr *)&peer, sizeof peer) < 0) {
		e = errno;
		close(s);
		intr = 0;
		return bad(v[1], strerror(e));
	}
	net = s;
	strncpy(host, v[1], sizeof host - 1);
	if (!good(reply(1))) {
		hangup();
		return -1;
	}
	return autolog ? login(0, 0) : 0;
}

/* ---- the data connection ---- */

/* Ready one: a socket to listen on (*wait 1) or connected, or -1. */
static int data(int *wait)
{
	struct sockaddr_in a;
	socklen_t len = sizeof a;
	unsigned v[6];
	u8 *h = (u8 *)&a.sin_addr, *q = (u8 *)&a.sin_port;
	char *p;
	int d;
	*wait = !passive;
	if (passive) {
		if (ask(0, "PASV") != 227)
			return net < 0 ? -1 : bad("ftp", "no PASV here; try: passive");
		for (p = rep + 4; *p && !isdigit((u8)*p); p++)
			;
		if (sscanf(p, "%u,%u,%u,%u,%u,%u", v, v + 1, v + 2, v + 3, v + 4, v + 5) != 6)
			return bad("ftp", "that was no address");
		a = peer;	/* not the one given, which may be behind NAT, or another's */
		q[0] = v[4], q[1] = v[5];
		if ((d = socket(AF_INET, SOCK_STREAM, 0)) < 0)
			return bad("socket", strerror(errno));
		if (connect(d, (struct sockaddr *)&a, sizeof a) < 0) {
			close(d);
			return bad("data connection", strerror(errno));
		}
		return d;
	}
	if ((d = socket(AF_INET, SOCK_STREAM, 0)) < 0)
		return bad("socket", strerror(errno));
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	if (bind(d, (struct sockaddr *)&a, sizeof a) < 0 || listen(d, 1) < 0 ||
	    getsockname(d, (struct sockaddr *)&a, &len) < 0) {
		close(d);
		return bad("data connection", strerror(errno));
	}
	v[4] = q[0], v[5] = q[1];
	len = sizeof a;
	getsockname(net, (struct sockaddr *)&a, &len);
	if (!good(ask(0, "PORT %u,%u,%u,%u,%u,%u", h[0], h[1], h[2], h[3], v[4], v[5]))) {
		close(d);
		return -1;
	}
	return d;
}

/* Send the command and return the open connection; -1 if it was refused. */
static int start(const char *cmd, const char *arg, long at)
{
	struct sockaddr_in a;
	socklen_t len = sizeof a;
	int d, c, wait, r;
	if (net < 0)
		return bad("ftp", "not connected");
	if ((d = data(&wait)) < 0)
		return -1;
	if (at && ask(0, "REST %ld", at) != 350) {
		close(d);
		return bad("ftp", "it can not go on in the middle");
	}
	r = *arg ? ask(0, "%s %s", cmd, arg) : ask(0, "%s", cmd);
	if (r < 100 || r >= 200) {
		close(d);
		return -1;
	}
	if (wait) {
		c = -1;
		if (ready(d, POLLIN, 60000L) && (c = accept(d, (struct sockaddr *)&a, &len)) >= 0 &&
		    a.sin_addr.s_addr != peer.sin_addr.s_addr) {
			close(c);		/* somebody else */
			c = -1;
		}
		close(d);
		if ((d = c) < 0) {
			bad("ftp", "no data connection came");
			reply(0);
			return -1;
		}
	}
	return d;
}

/* The end of a transfer: the last reply, and what it came to. */
static int finish(int err, long bytes, const struct timespec *t0)
{
	struct timespec t;
	long ms, rate;
	int gaveup = intr;
	intr = 0;
	if (gaveup)
		bad("\nftp", "given up");
	if (!good(reply(0)) || err || gaveup)
		return -1;
	if (!t0)
		return 0;
	clock_gettime(CLOCK_MONOTONIC, &t);
	ms = (t.tv_sec - t0->tv_sec) * 1000 + (t.tv_nsec - t0->tv_nsec) / 1000000L;
	if (ms < 1)
		ms = 1;
	rate = bytes < 2000000L ? bytes * 1000 / ms : bytes / ms * 1000;
	fprintf(stderr, "%ld bytes in %ld.%ld seconds, %ld.%ld KB/s\n", bytes, ms / 1000, ms % 1000 / 100,
		rate / 1024, rate % 1024 * 10 / 1024);
	return 0;
}

static void progress(long bytes, time_t *last, int end)
{
	static int shown;
	time_t now;
	if (!tty || !isatty(2))
		return;
	if (end) {
		if (shown)
			fprintf(stderr, "\r                    \r");
		shown = 0;
		return;
	}
	now = time(0);
	if (!*last)
		*last = now;
	if (now - *last >= 2) {
		fprintf(stderr, "\r%ld KB", bytes / 1024);
		*last = now;
		shown = 1;
	}
}

/* The system cuts names to 14 characters: one file could take another's place. */
static int toolong(const char *p)
{
	const char *s = strrchr(p, '/');
	if (strlen(s ? s + 1 : p) <= DIRSIZ)
		return 0;
	bad(p, "too long for a name here (14 characters); give another: get remote local");
	return 1;
}

static int isdir(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
}

/* Fetch: to a file, or "-" for standard output. */
static int get(const char *from, const char *to, int more)
{
	struct timespec t0;
	struct stat st;
	time_t last = 0;
	long n = 0, at = 0;
	int d, fd = 1, k, i, j, cr = 0, err = 0, out = !strcmp(to, "-"), new = 0;
	char t[513];
	if (!out) {
		if (toolong(to))
			return -1;
		if (isdir(to))
			return bad(to, "is a directory");
		new = stat(to, &st) < 0;
		if (more && !new)
			at = st.st_size;
		/* it is emptied only when the server has the file */
		if ((fd = open(to, O_WRONLY | O_CREAT, 0666)) < 0)
			return bad(to, strerror(errno));
		lseek(fd, at, SEEK_SET);
	} else
		fflush(stdout);
	if ((d = start("RETR", from, at)) < 0) {
		if (!out) {
			close(fd);
			if (new)
				unlink(to);
		}
		return -1;
	}
	if (!out && !more) {
		close(fd);
		if ((fd = open(to, O_WRONLY | O_TRUNC)) < 0)
			err = bad(to, strerror(errno));
	}
	clock_gettime(CLOCK_MONOTONIC, &t0);
	while (!err && !intr) {
		if ((k = read(d, b, binary ? sizeof b : 512)) <= 0) {
			if (k < 0 && !intr)
				err = bad(from, strerror(errno));
			break;
		}
		n += k;
		if (!binary) {
			for (i = j = 0; i < k; i++) {	/* CR LF: LF; another CR stays */
				if (cr && b[i] != '\n')
					t[j++] = '\r';
				if (!(cr = b[i] == '\r'))
					t[j++] = b[i];
			}
			memcpy(b, t, k = j);
		}
		if (k && write(fd, b, k) != k && !intr)
			err = bad(to, "could not be written; is the disk full?");
		if (!out)
			progress(n, &last, 0);
	}
	if (cr)
		write(fd, "\r", 1);
	progress(n, &last, 1);
	close(d);
	if (!out && fd >= 0)
		close(fd);
	return finish(err, n, out ? 0 : &t0);
}

static int put(const char *from, const char *to, const char *cmd)
{
	struct timespec t0;
	struct stat st;
	time_t last = 0;
	long n = 0;
	int d, fd, k, i, j, w, err = 0;
	char t[512];
	if (stat(from, &st) < 0)
		return bad(from, strerror(errno));
	if ((st.st_mode & S_IFMT) != S_IFREG)
		return bad(from, "is not a file");
	if ((fd = open(from, O_RDONLY)) < 0)
		return bad(from, strerror(errno));
	if ((d = start(cmd, to, 0L)) < 0) {
		close(fd);
		return -1;
	}
	clock_gettime(CLOCK_MONOTONIC, &t0);
	while (!err && !intr && (k = read(fd, binary ? b : t, binary ? sizeof b : sizeof t)) != 0) {
		if (k < 0) {
			if (!intr)
				err = bad(from, strerror(errno));
			break;
		}
		if (!binary) {
			for (i = j = 0; i < k; i++) {
				if (t[i] == '\n')
					b[j++] = '\r';
				b[j++] = t[i];
			}
			k = j;
		}
		for (i = 0; i < k && !intr; i += w)
			if ((w = write(d, b + i, k - i)) <= 0) {
				if (!intr)	/* the server says why */
					err = -1;
				break;
			}
		n += k;
		progress(n, &last, 0);
	}
	progress(n, &last, 1);
	close(fd);
	close(d);
	return finish(err, n, &t0);
}

/* ---- many files ---- */

static const char *base(const char *p)
{
	const char *s = strrchr(p, '/');
	return s ? s + 1 : p;
}

static int match(const char *p, const char *s)
{
	for (; *p; p++, s++) {
		if (*p == '*') {
			while (*p == '*')
				p++;
			for (; *s; s++)
				if (match(p, s))
					return 1;
			return !*p;
		}
		if (!*s || (*p != '?' && *p != *s))
			return 0;
	}
	return !*s;
}

/* Yes, no, or give the rest up (-1). */
static int sure(const char *what, const char *name)
{
	char l[20];
	if (!asking || !tty)
		return 1;
	printf("%s ", what);
	show(name, strlen(name));
	printf("? (y, n, all, quit) ");
	fflush(stdout);
	if (fdgetline(0, l, sizeof l) < 0) {
		intr = 0;
		putchar('\n');
		return -1;
	}
	if (tolower((u8)l[0]) == 'a')
		return 2;
	return tolower((u8)l[0]) == 'q' ? -1 : tolower((u8)l[0]) != 'n';
}

static char *names;			/* one after another, each ended by a 0 */
static unsigned used;
#define ROOM 12000

static int keep(const char *s)
{
	unsigned k = strlen(s) + 1;
	if (used + k > ROOM)
		return bad("ftp", "too many names; not all are taken");
	memcpy(names + used, s, k);
	used += k;
	return 0;
}

/* The server's names for a pattern. */
static int remote(const char *pat)
{
	char l[200];
	int d, k, i, n = 0, full = 0;
	if ((d = start("NLST", pat, 0L)) < 0)
		return -1;
	while ((k = read(d, b, sizeof b)) > 0)
		for (i = 0; i < k; i++)
			if (b[i] == '\n') {
				l[n] = 0;
				if (n && !full)
					full = keep(l);
				n = 0;
			} else if (b[i] != '\r' && b[i] && n < (int)sizeof l - 1)
				l[n++] = b[i];
	close(d);
	return finish(0, 0L, 0);
}

static int local(const char *pat)
{
	struct dirent de;
	char dir[120], nm[DIRSIZ + 1], path[140];
	const char *p = base(pat);
	int fd, k = p - pat;
	if (!strpbrk(p, "*?"))
		return keep(pat);
	if (k >= (int)sizeof dir)
		return bad(pat, "too long");
	memcpy(dir, pat, k);
	dir[k] = 0;
	if ((fd = open(*dir ? dir : ".", O_RDONLY)) < 0)
		return bad(*dir ? dir : ".", strerror(errno));
	while (read(fd, &de, sizeof de) == sizeof de) {
		memcpy(nm, de.d_name, DIRSIZ);
		nm[DIRSIZ] = 0;
		if (!de.d_ino || (nm[0] == '.' && *p != '.') || !match(p, nm))
			continue;
		sprintf(path, "%s%s", dir, nm);
		if (!isdir(path) && keep(path) < 0)
			break;
	}
	close(fd);
	return 0;
}

static int many(int n, char **v)		/* mget, mput, mdelete */
{
	char what = v[0][1], *s;
	const char *nm;
	int i, r, all = 0, found = 0;
	if (net < 0)
		return bad("ftp", "not connected");
	if (!names && !(names = malloc(ROOM)))
		return bad("ftp", "out of memory");
	used = 0;
	for (i = 1; i < n; i++)
		what == 'p' ? local(v[i]) : remote(v[i]);
	for (s = names; s < names + used && net >= 0; s += strlen(s) + 1) {
		found = 1;
		nm = base(s);		/* a server does not choose the directory here */
		if (what == 'g' && (!*nm || !strcmp(nm, ".") || !strcmp(nm, "..") || !strcmp(nm, "-")))
			continue;
		if (!all) {
			if ((r = sure(v[0], s)) < 0)
				break;
			if (!r)
				continue;
			all = r == 2;
		}
		if (what != 'd') {
			show(nm, strlen(nm));
			printf(": ");
			fflush(stdout);
		}
		if (what == 'g')
			r = get(s, nm, 0);
		else if (what == 'p')
			r = put(s, nm, "STOR");
		else
			r = good(ask(0, "DELE %s", s)) ? 0 : -1;
		(void)r;
	}
	return found ? 0 : bad(v[0], "no such files");
}

/* ---- the commands ---- */

static int c_list(int n, char **v)
{
	char arg[120];
	int d, k, i;
	arg[0] = 0;
	for (i = 1; i < n; i++)
		if (strlen(arg) + strlen(v[i]) + 2 < sizeof arg) {
			strcat(arg, i > 1 ? " " : "");
			strcat(arg, v[i]);
		}
	if ((d = start(v[0][0] == 'n' ? "NLST" : "LIST", arg, 0L)) < 0)
		return -1;
	while (!intr && (k = read(d, b, sizeof b)) > 0)
		show(b, k);
	fflush(stdout);
	close(d);
	return finish(0, 0L, 0);
}

static int c_get(int n, char **v)
{
	return get(v[1], n > 2 ? v[2] : base(v[1]), v[0][0] == 'r');
}
static int c_put(int n, char **v)
{
	return put(v[1], n > 2 ? v[2] : base(v[1]), v[0][0] == 'a' ? "APPE" : "STOR");
}
static int c_user(int n, char **v) { return login(v[1], n > 2 ? v[2] : 0); }
static int c_close(int n, char **v)
{
	(void)n, (void)v;
	if (net >= 0)
		ask(0, "QUIT");
	hangup();
	return 0;
}
static int c_bye(int n, char **v)
{
	c_close(n, v);
	fflush(stdout);
	exit(!tty && failed);
}
static int c_type(int n, char **v)
{
	int want = n > 1 ? tolower((u8)v[1][0]) != 'a' : v[0][0] == 'b';
	if (net >= 0 && !good(ask(0, "TYPE %c", want ? 'I' : 'A')))
		return -1;
	binary = want;
	return 0;
}
static int c_cd(int n, char **v)
{
	return good(n > 1 && strcmp(v[1], "..") ? ask(0, "CWD %s", v[1]) : ask(0, "CDUP")) ? 0 : -1;
}
static int c_pwd(int n, char **v) { (void)n, (void)v; return ask(1, "PWD"); }
static int c_lcd(int n, char **v)
{
	char d[128];
	if (n > 1 && chdir(v[1]) < 0)
		return bad(v[1], strerror(errno));
	printf("Here: %s\n", getcwd(d, sizeof d) ? d : "?");
	return 0;
}
static int c_one(int n, char **v)		/* a command of one name */
{
	(void)n;
	return ask(v[0][0] == 's' || (v[0][0] == 'm' && v[0][1] == 'o'), "%s %s", !strcmp(v[0], "delete") ? "DELE" :
		   !strcmp(v[0], "mkdir") ? "MKD" : !strcmp(v[0], "rmdir") ? "RMD" :
		   !strcmp(v[0], "size") ? "SIZE" : "MDTM", v[1]);
}
static int c_rename(int n, char **v)
{
	(void)n;
	return ask(0, "RNFR %s", v[1]) == 350 ? ask(0, "RNTO %s", v[2]) : -1;
}
static int c_chmod(int n, char **v) { (void)n; return ask(0, "SITE CHMOD %s %s", v[1], v[2]); }
static int c_quote(int n, char **v)
{
	char l[200];
	int i;
	l[0] = 0;
	for (i = 1; i < n; i++)
		if (strlen(l) + strlen(v[i]) + 2 < sizeof l) {
			strcat(l, i > 1 ? " " : "");
			strcat(l, v[i]);
		}
	return ask(1, "%s", l);
}
static int c_flag(int n, char **v)
{
	int *f = v[0][0] == 'v' ? &verbose : v[0][1] == 'r' ? &asking : &passive;
	(void)n;
	*f = !*f;
	printf("%s is %s\n", v[0], *f ? "on" : "off");
	return 0;
}
static int c_status(int n, char **v)
{
	(void)n, (void)v;
	if (net >= 0)
		printf("Connected to %s (%s).\n", host, inet_ntoa(peer.sin_addr));
	else
		printf("Not connected.\n");
	printf("type %s, passive %s, prompt %s, verbose %s\n", binary ? "binary" : "ascii",
	       passive ? "on" : "off", asking ? "on" : "off", verbose ? "on" : "off");
	return 0;
}
static int c_help(int, char **);

static const struct cmd {
	const char *name;
	int (*f)(int, char **);
	int min, max;			/* arguments */
	const char *args, *help;
} cmds[] = {
	{"append", c_put, 1, 2, "local [remote]", "add a file to the end of one there"},
	{"ascii", c_type, 0, 0, "", "text: line ends are changed"},
	{"binary", c_type, 0, 0, "", "any file, as it is (the default)"},
	{"bye", c_bye, 0, 0, "", "end; also quit, exit"},
	{"cd", c_cd, 0, 1, "[directory]", "go to a directory there; alone: up"},
	{"chmod", c_chmod, 2, 2, "mode file", "change a file's mode there"},
	{"close", c_close, 0, 0, "", "end the connection"},
	{"delete", c_one, 1, 1, "file", "delete a file there"},
	{"dir", c_list, 0, 5, "[name]", "list a directory there; also ls"},
	{"exit", c_bye, 0, 0, "", 0},
	{"get", c_get, 1, 2, "remote [local]", "fetch a file; local -: show it"},
	{"help", c_help, 0, 1, "[command]", "this list; also ?"},
	{"lcd", c_lcd, 0, 1, "[directory]", "go to a directory here"},
	{"ls", c_list, 0, 5, "[name]", 0},
	{"mdelete", many, 1, MAXARG, "names...", "delete files there, as *.c"},
	{"mget", many, 1, MAXARG, "names...", "fetch files, as *.c"},
	{"mkdir", c_one, 1, 1, "directory", "make a directory there"},
	{"modtime", c_one, 1, 1, "file", "when a file there was changed"},
	{"mput", many, 1, MAXARG, "names...", "send files, as *.c"},
	{"nlist", c_list, 0, 5, "[name]", "list only names"},
	{"open", c_open, 1, 2, "host [port]", "connect"},
	{"passive", c_flag, 0, 0, "", "who opens data connections: on, we do"},
	{"prompt", c_flag, 0, 0, "", "ask for each file of mget and the like"},
	{"put", c_put, 1, 2, "local [remote]", "send a file"},
	{"pwd", c_pwd, 0, 0, "", "the directory there"},
	{"quit", c_bye, 0, 0, "", 0},
	{"quote", c_quote, 1, MAXARG, "words...", "send a command as it is"},
	{"reget", c_get, 1, 2, "remote [local]", "go on fetching a file that is here in part"},
	{"rename", c_rename, 2, 2, "from to", "rename a file there"},
	{"rmdir", c_one, 1, 1, "directory", "remove a directory there"},
	{"size", c_one, 1, 1, "file", "a file's size"},
	{"status", c_status, 0, 0, "", "the connection and the settings"},
	{"type", c_type, 1, 1, "ascii|binary", 0},
	{"user", c_user, 1, 2, "name [password]", "log in"},
	{"verbose", c_flag, 0, 0, "", "show the whole talk"},
};
#define NCMD ((int)(sizeof cmds / sizeof cmds[0]))

static const struct cmd *find(const char *s)
{
	int i, k = strlen(s), n = 0, at = 0;
	if (!strcmp(s, "?"))
		s = "help", k = 4;
	for (i = 0; i < NCMD; i++) {
		if (!strcmp(cmds[i].name, s))
			return &cmds[i];
		if (!strncmp(cmds[i].name, s, k))
			n++, at = i;
	}
	if (n == 1)
		return &cmds[at];
	bad(s, n ? "could be more than one command" : "no such command; try: help");
	return 0;
}

static int c_help(int n, char **v)
{
	const struct cmd *c;
	int i;
	if (n > 1) {
		if ((c = find(v[1])))
			printf("%s %s\n", c->name, c->args);
		return 0;
	}
	for (c = cmds; c < cmds + NCMD; c++)
		if (c->help) {
			i = printf("%s %s", c->name, c->args);
			printf("%*s%s\n", i < 25 ? 25 - i : 1, "", c->help);
		}
	printf("!command%17srun a command here\n", "");
	return 0;
}

/* Words; "two words" in quotes are one. */
static int split(char *s, char **v)
{
	int n = 0, q;
	while (n < MAXARG) {
		while (*s == ' ' || *s == '\t')
			s++;
		if (!*s)
			break;
		q = *s == '"';
		v[n++] = s += q;
		while (*s && (q ? *s != '"' : *s != ' ' && *s != '\t'))
			s++;
		if (*s)
			*s++ = 0;
	}
	v[n] = 0;
	return n;
}

int main(int argc, char **argv)
{
	static char l[300];
	const struct cmd *c;
	char *v[MAXARG + 1], *s;
	int n, i;

	for (i = 1; i < argc && argv[i][0] == '-'; i++)
		for (s = argv[i] + 1; *s; s++)
			if (*s == 'A')
				passive = 0;
			else if (*s == 'i')
				asking = 0;
			else if (*s == 'n')
				autolog = 0;
			else if (*s == 'v')
				verbose = 1;
			else {
				i = argc + 1;
				break;
			}
	if (i > argc || argc - i > 2) {
		fprintf(stderr, "usage: ftp [-Ainv] [host [port]]\n");
		return 2;
	}
	tty = isatty(0);
	signal(SIGINT, onint);
	signal(SIGPIPE, SIG_IGN);
	if (i < argc && c_open(argc - i + 1, argv + i - 1) < 0 && !tty)
		return 1;
	for (;;) {
		intr = 0;
		if (tty)
			printf("ftp> ");
		fflush(stdout);
		if (fdgetline(0, l, sizeof l) < 0) {
			if (intr) {
				putchar('\n');
				continue;
			}
			if (tty)
				putchar('\n');
			c_bye(0, 0);
		}
		if ((s = strchr(l, '\r')))
			*s = 0;
		for (s = l; *s == ' ' || *s == '\t'; s++)
			;
		if (*s == '!') {
			system(s + 1);
			continue;
		}
		if (*s == '#' || !(n = split(s, v)) || !(c = find(v[0])))
			continue;
		if (n - 1 < c->min || n - 1 > c->max) {
			printf("usage: %s %s\n", c->name, c->args);
			failed = 1;
			continue;
		}
		v[0] = (char *)c->name;
		c->f(n, v);
	}
}
