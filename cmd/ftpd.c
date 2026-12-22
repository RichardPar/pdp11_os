/* ftpd: file transfer server (RFC 959; EPSV, MLSD, SIZE, MDTM and REST of
 * RFC 2428 and 3659).
 *
 *	ftpd [-f] [-P low-high] [port]
 *
 * Callers log in with their name and password and have their own permissions;
 * /etc/ftpusers names those who are not let in.  Each connection is a process
 * of its own, as telnetd's are.  Data connections go only to and from the
 * caller's own address.  -P gives the ports for passive ones, for a firewall
 * or NAT to let through.  -f stays in the foreground and logs to standard
 * error. */
#include <libc.h>
#include <ctype.h>
#include <strings.h>
#include <time.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <netinet/in.h>

#define IDLE 900000L		/* ms: a caller who says nothing is cut off */
#define STALL 120000L		/* a data connection that does not move */

static int net, fg;
static unsigned plo, phi;			/* passive ports; 0: any */
static struct sockaddr_in peer, dest;		/* the caller; PORT's address */
static int pasv = -1, port_;			/* listening; PORT was given */
static char user[16];
static int in, binary;				/* logged in; TYPE I */
static long rest;
static char b[1024];

/* ---- the control connection ---- */

static void reply(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void reply(const char *fmt, ...)
{
	char l[300];
	va_list ap;
	int n;
	va_start(ap, fmt);
	vsnprintf(l, sizeof l - 2, fmt, ap);
	va_end(ap);
	n = strlen(l);
	l[n++] = '\r', l[n++] = '\n';
	if (write(net, l, n) != n)
		_exit(0);
}

static char ib[400];
static int inn, skip;

/* More of what the caller says: 1, 0 if there is none in time, -1 at the end. */
static int more(long ms)
{
	struct pollfd p;
	u8 t[64];
	int n, i;
	p.fd = net;
	p.events = POLLIN;
	if (kpoll(&p, 1, ms) <= 0)
		return 0;
	if ((n = read(net, t, sizeof t)) <= 0)
		return -1;
	for (i = 0; i < n; i++)
		if (skip)			/* telnet's IAC and a command */
			skip = 0;
		else if (t[i] == 255)
			skip = 1;
		else if (t[i] && inn < (int)sizeof ib - 1)
			ib[inn++] = t[i];
		else if (t[i] == '\n')		/* too long: the line still ends */
			ib[inn - 1] = '\n';
	return 1;
}

static void getline_(char *l, int max)
{
	char *e;
	int n, k;
	while (!(e = memchr(ib, '\n', inn)))
		if ((k = more(in ? IDLE : 60000L)) <= 0) {
			if (!k)
				reply("421 Nothing heard for too long; goodbye.");
			_exit(0);
		}
	n = e - ib;
	k = n < max ? n : max - 1;
	memcpy(l, ib, k);
	l[k] = 0;
	if (k && l[k - 1] == '\r')
		l[k - 1] = 0;
	inn -= n + 1;
	memmove(ib, e + 1, inn);
}

/* During a transfer: has the caller given it up? */
static int aborted(void)
{
	int k = more(0L);
	if (k < 0)
		_exit(0);
	if (inn >= 5 && !strncasecmp(ib, "ABOR", 4) && memchr(ib, '\n', inn)) {
		char l[8];
		getline_(l, sizeof l);
		return 1;
	}
	return 0;
}

/* ---- the data connection ---- */

static void nodata(void)
{
	if (pasv >= 0)
		close(pasv);
	pasv = -1;
	port_ = 0;
}

static int ready(int fd, int ev, long ms)
{
	struct pollfd p;
	p.fd = fd;
	p.events = ev;
	return kpoll(&p, 1, ms) > 0;
}

/* Open it, when the caller has been told.  -1 (and the caller told) if not. */
static int data(const char *what)
{
	struct sockaddr_in a;
	socklen_t len;
	int d;
	if (pasv < 0 && !port_) {
		reply("425 Use PASV or PORT first.");
		return -1;
	}
	reply("150 %s follows.", what);
	if (pasv >= 0) {
		for (;;) {		/* nobody else may have or give the data */
			d = -1;
			if (!ready(pasv, POLLIN, 30000L))
				break;
			len = sizeof a;
			if ((d = accept(pasv, (struct sockaddr *)&a, &len)) < 0 ||
			    a.sin_addr.s_addr == peer.sin_addr.s_addr)
				break;
			close(d);
		}
	} else if ((d = socket(AF_INET, SOCK_STREAM, 0)) >= 0 &&
		   connect(d, (struct sockaddr *)&dest, sizeof dest) < 0) {
		close(d);
		d = -1;
	}
	nodata();
	if (d < 0)
		reply("425 No data connection.");
	else
		fcntl(d, F_SETFL, O_NONBLOCK);	/* put() waits, and not for ever */
	return d;
}

/* All n bytes: 1, or 0 if the connection is gone. */
static int put(int d, const char *s, int n)
{
	int k;
	while (n > 0) {
		if (!ready(d, POLLOUT, STALL))
			return 0;
		if ((k = write(d, s, n)) < 0 && errno == EAGAIN)
			continue;
		if (k <= 0)
			return 0;
		s += k, n -= k;
	}
	return 1;
}

static void passive(int ext)
{
	struct sockaddr_in a;
	socklen_t len = sizeof a;
	unsigned p = plo, one = 1;
	u8 *h = (u8 *)&a.sin_addr, *q = (u8 *)&a.sin_port;
	int ok;
	nodata();
	if ((pasv = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
		reply("425 No socket is free; try again later.");
		return;
	}
	setsockopt(pasv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	if (plo)		/* not always the first: the last one may be closing */
		p += (unsigned)ktime() % (phi - plo + 1);
	for (one = 0;; one++) {
		a.sin_port = htons(p);
		ok = bind(pasv, (struct sockaddr *)&a, sizeof a) == 0 && listen(pasv, 1) == 0;
		if (ok || one >= phi - plo)
			break;
		p = p == phi ? plo : p + 1;
	}
	if (!ok || getsockname(pasv, (struct sockaddr *)&a, &len) < 0) {
		nodata();
		reply("425 No port is free; try again later.");
		return;
	}
	p = ntohs(a.sin_port);
	if (ext) {
		reply("229 Entering extended passive mode (|||%u|)", p);
		return;
	}
	len = sizeof a;
	getsockname(net, (struct sockaddr *)&a, &len);
	a.sin_port = htons(p);
	reply("227 Entering passive mode (%u,%u,%u,%u,%u,%u)", h[0], h[1], h[2], h[3], q[0], q[1]);
}

static void port(char *s, int ext)
{
	u8 v[6];
	int i;
	long n;
	nodata();
	dest = peer;
	if (ext) {		/* |1|address|port| */
		char d = *s, *a, *p;
		if (d && s[1] == '1' && s[2] == d && (p = strchr(a = s + 3, d))) {
			*p++ = 0;
			for (i = 0; i < 4 && isdigit((u8)*a); i++) {
				v[i] = atoi(a);
				while (isdigit((u8)*a))
					a++;
				if (*a == '.')
					a++;
			}
			n = atol(p);
			v[4] = n >> 8, v[5] = n;
		} else {
			reply("522 Only protocol 1 here.");
			return;
		}
		i += 2;
	} else
		for (i = 0; i < 6 && isdigit((u8)*s); i++) {
			v[i] = atoi(s);
			while (isdigit((u8)*s))
				s++;
			if (*s == ',')
				s++;
		}
	/* only the caller's own machine, and no service of it */
	if (i != 6 || memcmp(v, &peer.sin_addr, 4) || v[4] < 4) {
		reply("501 That is not an address of yours; try PASV.");
		return;
	}
	memcpy(&dest.sin_port, v + 4, 2);
	port_ = 1;
	reply("200 Done.");
}

/* ---- listings ---- */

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

#define NAMES 300
enum { LIST, NLST, MLSD };
static int ld, lerr, on;	/* the listing's connection; it failed; in b */

static void out(const char *s)
{
	int n = strlen(s);
	if (on + n + 2 > (int)sizeof b) {
		lerr |= !put(ld, b, on);
		on = 0;
	}
	memcpy(b + on, s, n);
	on += n;
	b[on++] = '\r', b[on++] = '\n';
}

static void facts(char *l, const struct stat *st, const char *name)
{
	struct tm *t = gmtime((const time_t *)&st->st_mtime);
	int dir = (st->st_mode & S_IFMT) == S_IFDIR;
	sprintf(l, "type=%s;size=%lu;modify=%04d%02d%02d%02d%02d%02d; %.255s",
		!dir ? "file" : !strcmp(name, ".") ? "cdir" : !strcmp(name, "..") ? "pdir" : "dir",
		(unsigned long)st->st_size, t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
		t->tm_hour, t->tm_min, t->tm_sec, name);
}

static void entry(const char *path, const char *name, int how)
{
	static struct passwd pw;
	static unsigned last = 65535U;
	struct stat st;
	char l[340], *t;
	int i, m;
	if (how == NLST) {
		out(name);
		return;
	}
	if (stat(path, &st) < 0)
		return;
	if (how == MLSD) {
		facts(l, &st, name);
		out(l);
		return;
	}
	m = st.st_mode;
	l[0] = (m & S_IFMT) == S_IFDIR ? 'd' : (m & S_IFMT) == S_IFCHR ? 'c' : '-';
	for (i = 8; i >= 0; i--)
		l[9 - i] = m >> i & 1 ? "xwr"[i % 3] : '-';
	if (st.st_uid != last) {
		last = st.st_uid;
		if (!getpwuid(last, &pw))
			sprintf(pw.name, "%u", last);
	}
	t = timestr(st.st_mtime);		/* Sat Dec 12 15:16:29 2026 */
	i = sprintf(l + 10, " %3u %-8s %-5u %8lu %.6s ", st.st_nlink, pw.name, st.st_gid,
		    (unsigned long)st.st_size, t + 4);
	i = ktime() - st.st_mtime > 15000000L ? sprintf(l + 10 + i, " %.4s", t + 20) + i
					       : sprintf(l + 10 + i, "%.5s", t + 11) + i;
	sprintf(l + 10 + i, " %.255s", name);
	out(l);
}

static int cmp(const void *x, const void *y) { return strcmp(*(char *const *)x, *(char *const *)y); }

/* LIST and the like: a directory, a file, or a pattern for the last name. */
static void list(char *arg, int how)
{
	static char *names[NAMES], pool[6000];	/* the names, one after another */
	static char path[160 + NAME_MAX], shown[160];
	struct direct *de = 0;
	DIR *dp = 0;
	struct stat st;
	char *pat = 0, *s;
	int n, i, used, held = 0, end = 0, all = how == MLSD;

	if (how != MLSD)
		while (*arg == '-') {		/* ls's options, as many clients send */
			for (; *arg && *arg != ' '; arg++)
				all |= *arg == 'a';
			while (*arg == ' ')
				arg++;
		}
	if (strlen(arg) > 120) {
		reply("501 That name is too long.");
		return;
	}
	if (how != MLSD && strpbrk(arg, "*?")) {
		pat = (s = strrchr(arg, '/')) ? s + 1 : arg;
		all = *pat == '.';
		n = pat - arg;
		memcpy(shown, arg, n);
		shown[n] = 0;
	} else {
		strcpy(shown, arg);
		if (*arg && arg[strlen(arg) - 1] != '/')
			strcat(shown, "/");
	}
	if (stat(pat ? *shown ? shown : "." : *arg ? arg : ".", &st) < 0) {
		reply("550 %s: %s.", arg, strerror(errno));
		return;
	}
	if ((st.st_mode & S_IFMT) == S_IFDIR) {
		if (!(dp = opendir(*shown ? shown : "."))) {
			reply("550 %s: %s.", arg, strerror(errno));
			return;
		}
	} else if (how == MLSD) {
		reply("501 %s is not a directory.", arg);
		return;
	}
	if ((ld = data("The list")) < 0) {
		if (dp)
			closedir(dp);
		return;
	}
	on = lerr = 0;
	if (!dp)
		entry(arg, arg, how);
	while (dp && !end && !lerr) {	/* sorted, 300 (or a pool) at a time */
		for (n = used = 0; n < NAMES;) {
			if (!held && !(de = readdir(dp))) {
				end = 1;
				break;
			}
			if ((held = used + de->d_namlen >= (int)sizeof pool))
				break;		/* the first of the next lot */
			if ((all || de->d_name[0] != '.') && (!pat || match(pat, de->d_name))) {
				names[n++] = strcpy(pool + used, de->d_name);
				used += de->d_namlen + 1;
			}
		}
		qsort(names, n, sizeof names[0], cmp);
		for (i = 0; i < n && !lerr; i++) {
			sprintf(path, "%s%s", shown, names[i]);
			/* NLST gives what can be given back to RETR */
			entry(path, how == NLST && *arg ? path : names[i], how);
		}
	}
	if (dp)
		closedir(dp);
	if (!lerr)
		lerr = !put(ld, b, on);
	close(ld);
	if (lerr)
		reply("426 The connection was lost.");
	else
		reply("226 Done.");
}

/* ---- files ---- */

static int isfile(const char *p)
{
	struct stat st;
	return stat(p, &st) < 0 || (st.st_mode & S_IFMT) == S_IFREG;
}

/* The system cuts a name to 14 characters (255 on an ext mount), so that a
 * new file could take an old one's place. */
static int toolong(const char *p)
{
	if (namefits(p))
		return 0;
	reply("553 A name here can have %d characters at most.", DIRSIZ);
	return 1;
}

static void end(int r)
{
	switch (r) {
	case 0: reply("226 Done."); break;
	case 1: reply("426 The connection was lost."); break;
	case 2: reply("426 Given up."); reply("226 ABOR done."); break;
	case 3: reply("452 The disk is full."); break;
	default: reply("451 The file could not be read."); break;
	}
}

static void retr(const char *f)
{
	char t[512];
	int fd, d, n, i, k, r = 0;
	long at = rest;
	if (!isfile(f)) {
		reply("550 %s is not a file.", f);
		return;
	}
	if ((fd = open(f, O_RDONLY)) < 0) {
		reply("550 %s: %s.", f, strerror(errno));
		return;
	}
	if (at)
		lseek(fd, at, SEEK_SET);
	if ((d = data("The file")) < 0) {
		close(fd);
		return;
	}
	while (!r) {
		if ((n = read(fd, binary ? b : t, binary ? sizeof b : sizeof t)) <= 0) {
			r = n < 0 ? 4 : 0;
			break;
		}
		if (!binary) {
			for (i = k = 0; i < n; i++) {
				if (t[i] == '\n')
					b[k++] = '\r';
				b[k++] = t[i];
			}
			n = k;
		}
		if (!put(d, b, n))
			r = 1;
		if (aborted())
			r = 2;
	}
	close(fd);
	close(d);
	end(r);
}

static void stor(const char *f, int append)
{
	int fd, d, n, i, k, cr = 0, r = 0;
	long at = rest;
	char t[513];
	if (toolong(f))
		return;
	if (!isfile(f)) {
		reply("550 %s is not a file.", f);
		return;
	}
	if (pasv < 0 && !port_) {	/* before the file is emptied */
		reply("425 Use PASV or PORT first.");
		return;
	}
	if ((fd = open(f, O_WRONLY | O_CREAT | (append ? O_APPEND : at ? 0 : O_TRUNC), 0666)) < 0) {
		reply("553 %s: %s.", f, strerror(errno));
		return;
	}
	if (at && !append)
		lseek(fd, at, SEEK_SET);
	if ((d = data("Send the file; the end")) < 0) {
		close(fd);
		return;
	}
	while (!r) {
		if (!ready(d, POLLIN, STALL)) {
			r = 1;
			break;
		}
		if ((n = read(d, b, binary ? sizeof b : 512)) <= 0) {
			r = n < 0;
			break;
		}
		if (binary) {
			if (write(fd, b, n) != n)
				r = 3;
		} else {
			for (i = k = 0; i < n; i++) {	/* CR LF: LF; another CR stays */
				if (cr && b[i] != '\n')
					t[k++] = '\r';
				if (!(cr = b[i] == '\r'))
					t[k++] = b[i];
			}
			if (write(fd, t, k) != k)
				r = 3;
		}
		if (aborted())
			r = 2;
	}
	if (cr && !r)
		write(fd, "\r", 1);
	if (close(fd) < 0 && !r)
		r = 3;
	close(d);
	end(r);
}

/* ---- the commands ---- */

static int denied(const char *name)
{
	char l[40], *p;
	int fd = open("/etc/ftpusers", O_RDONLY), no = 0;
	if (fd < 0)
		return !strcmp(name, "root");
	while (!no && fdgetline(fd, l, sizeof l) >= 0) {
		p = strtok(l, " \t\r");
		no = p && !strcmp(p, name);
	}
	close(fd);
	return no;
}

static int pass(const char *pw)
{
	static int tries;
	struct passwd p;
	int ok = pwcheck(user, pw);		/* the same work for any name */
	if (!ok || denied(user) || !getpwnam(user, &p) || setgid(p.gid) < 0 || setuid(p.uid) < 0) {
		if (fg)
			fprintf(stderr, "ftpd: login failed for %s\n", user);
		sleep(2);
		user[0] = 0;
		if (++tries >= 3) {
			reply("421 Login incorrect; goodbye.");
			_exit(0);
		}
		reply("530 Login incorrect.");
		return 0;
	}
	if (chdir(p.home) < 0)
		chdir("/");
	in = 1;
	if (fg)
		fprintf(stderr, "ftpd: %s logged in\n", user);
	reply("230 %s logged in.", user);
	return 1;
}

static void result(int r, const char *what)
{
	if (r < 0)
		reply("550 %s: %s.", what, strerror(errno));
	else
		reply("250 Done.");
}

static void session(void)
{
	static char l[300], from[200], dir[PATH_MAX];
	char *a;
	struct utsname u;
	struct stat st;
	struct tm *t;

	uname(&u);
	reply("220 %s FTP server ready.", u.nodename);
	for (;;) {
		getline_(l, sizeof l);
		for (a = l; *a && *a != ' '; a++)
			*a = toupper((u8)*a);
		while (*a == ' ')
			*a++ = 0;
		if (fg)
			fprintf(stderr, "ftpd: %s %s\n", l, strcmp(l, "PASS") ? a : "*");
		if (l[0] == 'X' && strlen(l) == 4)	/* XCWD, XPWD, XMKD, XRMD; XCUP below */
			memmove(l, l + 1, 4);
#define IS(s) (!strcmp(l, s))
		if (IS("QUIT")) {
			reply("221 Goodbye.");
			return;
		} else if (IS("NOOP")) {
			reply("200 Done.");
		} else if (IS("SYST")) {
			reply("215 UNIX Type: L8");
		} else if (IS("FEAT")) {
			reply("211-Features:\r\n EPSV\r\n EPRT\r\n MDTM\r\n MLST type*;size*;modify*;\r\n"
			      " REST STREAM\r\n SIZE\r\n211 End");
		} else if (IS("HELP")) {
			reply("214 USER PASS CWD CDUP PWD LIST NLST MLSD MLST RETR STOR APPE REST PASV EPSV PORT "
			      "EPRT TYPE SIZE MDTM DELE MKD RMD RNFR RNTO SITE ABOR QUIT");
		} else if (IS("USER")) {
			if (in)
				reply("530 Log out first.");
			else {
				strncpy(user, a, sizeof user - 1);
				reply("331 Password, please.");
			}
		} else if (IS("PASS")) {
			if (in || !user[0])
				reply("503 USER comes first.");
			else
				pass(a);
			memset(l, 0, sizeof l);
		} else if (!in) {
			reply("530 Log in with USER and PASS.");
		} else if (IS("TYPE")) {
			*a = toupper((u8)*a);
			if (*a == 'A' || *a == 'I' || (*a == 'L' && strchr(a, '8'))) {
				binary = *a != 'A';
				reply("200 Type %s.", binary ? "I" : "A");
			} else
				reply("504 Only types A and I.");
		} else if (IS("MODE") || IS("STRU")) {
			if (toupper((u8)*a) == (l[0] == 'M' ? 'S' : 'F'))
				reply("200 Done.");
			else
				reply("504 Only %c here.", l[0] == 'M' ? 'S' : 'F');
		} else if (IS("ALLO")) {
			reply("202 Not needed.");
		} else if (IS("ABOR")) {
			nodata();
			reply("226 Nothing to give up.");
		} else if (IS("PASV")) {
			passive(0);
		} else if (IS("EPSV")) {
			if (*a && *a != '1')
				reply("522 Only protocol 1 here.");
			else
				passive(1);
		} else if (IS("PORT") || IS("EPRT")) {
			port(a, l[0] == 'E');
		} else if (IS("REST")) {
			if (!binary && atol(a))
				reply("504 Only with TYPE I.");
			else if (!isdigit((u8)*a))
				reply("501 How many bytes?");
			else {
				rest = atol(a);
				reply("350 From byte %ld.", rest);
				continue;		/* for the next command */
			}
		} else if (IS("PWD")) {
			if (getcwd(dir, sizeof dir))
				reply("257 \"%s\"", dir);
			else
				reply("550 The directory is gone.");
		} else if (IS("CDUP") || IS("CUP")) {
			result(chdir(".."), "..");
		} else if (IS("LIST")) {
			list(a, LIST);
		} else if (IS("NLST")) {
			list(a, NLST);
		} else if (IS("MLSD")) {
			list(a, MLSD);
		} else if (IS("MLST")) {
			if (stat(*a ? a : ".", &st) < 0)
				result(-1, a);
			else {
				facts(b, &st, *a ? a : ".");
				reply("250-Here:\r\n %s\r\n250 End", b);
			}
		} else if (IS("STAT") && !*a) {
			reply("211 %s is logged in; TYPE %c.", user, binary ? 'I' : 'A');
		} else if (!strstr(" CWD RETR STOR APPE SIZE MDTM DELE MKD RMD RNFR RNTO SITE ", l) || !l[0] || !l[1] || !l[2]) {
			reply("502 No such command here.");
		} else if (!*a) {
			reply("501 %s what?", l);
		} else if (strlen(a) > 120) {
			reply("501 That name is too long.");
		} else if (IS("CWD")) {
			result(chdir(a), a);
		} else if (IS("RETR")) {
			retr(a);
		} else if (IS("STOR") || IS("APPE")) {
			stor(a, l[0] == 'A');
		} else if (IS("SIZE") || IS("MDTM")) {
			if (stat(a, &st) < 0)
				result(-1, a);
			else if ((st.st_mode & S_IFMT) != S_IFREG)
				reply("550 %s is not a file.", a);
			else if (l[0] == 'M') {
				t = gmtime((const time_t *)&st.st_mtime);
				reply("213 %04d%02d%02d%02d%02d%02d", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
				      t->tm_hour, t->tm_min, t->tm_sec);
			} else if (!binary)
				reply("550 Only with TYPE I.");
			else
				reply("213 %ld", (long)st.st_size);
		} else if (IS("DELE")) {
			if (!isfile(a))
				reply("550 %s is not a file.", a);
			else
				result(unlink(a), a);
		} else if (IS("MKD")) {
			if (toolong(a))
				;
			else if (mkdir(a, 0777) < 0)
				result(-1, a);
			else
				reply("257 \"%s\" made.", a);
		} else if (IS("RMD")) {
			result(rmdir(a), a);
		} else if (IS("RNFR")) {
			from[0] = 0;
			if (stat(a, &st) < 0)
				result(-1, a);
			else {
				strcpy(from, a);
				reply("350 And the new name?");
			}
		} else if (IS("RNTO")) {
			if (!from[0])
				reply("503 RNFR comes first.");
			else if (!toolong(a))
				result(rename(from, a), a);
			from[0] = 0;
		} else if (IS("SITE")) {
			char *m = strtok(a, " "), *o = strtok(0, " "), *f = strtok(0, "");
			if (!m || strcasecmp(m, "CHMOD") || !o || !f || strspn(o, "01234567") != strlen(o))
				reply("501 Only SITE CHMOD mode file.");
			else
				result(chmod(f, (int)strtol(o, 0, 8) & 0777), f);
		} else
			reply("502 No such command here.");
		rest = 0;
	}
}

static int usage(void)
{
	fprintf(stderr, "usage: ftpd [-f] [-P low-high] [port]\n");
	return 2;
}

int main(int argc, char **argv)
{
	struct sockaddr_in sin;
	socklen_t len;
	int s, i, one = 1, pid;
	unsigned at = 21;
	char *p;

	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-f"))
			fg = 1;
		else if (!strcmp(argv[i], "-P") && i + 1 < argc && (p = strchr(argv[i + 1], '-'))) {
			plo = (unsigned)atol(argv[++i]);
			phi = (unsigned)atol(p + 1);
			if (plo < 1024 || phi < plo)
				return usage();
		} else if (isdigit((u8)argv[i][0]))
			at = (unsigned)atol(argv[i]);
		else
			return usage();
	if (getuid()) {
		fprintf(stderr, "ftpd: only root can let others log in\n");
		return 1;
	}
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
		perror("ftpd: socket (is netd running?)");
		return 1;
	}
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	memset(&sin, 0, sizeof sin);
	sin.sin_family = AF_INET;
	sin.sin_port = htons(at);
	if (bind(s, (struct sockaddr *)&sin, sizeof sin) < 0 || listen(s, 4) < 0) {
		perror("ftpd: bind");
		return 1;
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
		len = sizeof peer;
		if ((net = accept(s, (struct sockaddr *)&peer, &len)) < 0) {
			if (errno != EINTR && errno != ECONNABORTED)
				sleep(1);
			continue;
		}
		/* Fork twice: init adopts the session and reaps it. */
		if ((pid = fork()) == 0) {
			if (fork() == 0) {
				close(s);
				session();
				close(net);
			}
			_exit(0);
		}
		close(net);
		if (pid > 0)
			waitpid(pid, 0, 0);
	}
}
