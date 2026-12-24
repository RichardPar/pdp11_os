/* bbs: what a caller sees.  It runs as the user bbs on the caller's terminal,
 * started by telnetd -l, or by login for the name "bbs" (SET HOST and serial
 * lines).  One process for each caller; they meet in the files of BBSDIR. */
#include "call.h"

struct user u;
int uno = -1, node = -1;
static u32 start;			/* of the session, or of today's part of it */
static int warned;
static char line[12];

/* ---- this node's record ---- */

static void nodeput(struct node *d)
{
	if (lock("nodes")) {
		struct node x;
		if (rget("nodes.dat", node, &x, sizeof x) && x.pid == d->pid)
			d->flags = x.flags;
		rput("nodes.dat", node, d, sizeof *d);
		unlock("nodes");
	}
}
static struct node self;

void doing(const char *what)
{
	strncpy(self.what, what, sizeof self.what - 1);
	nodeput(&self);
}

static int takenode(void)
{
	struct node d;
	char p[16];
	int i;
	if (!lock("nodes"))
		return 0;
	for (i = 0; i < MAXNODE && nodeget(i, &d); i++)
		;
	if (i < MAXNODE) {
		memset(&self, 0, sizeof self);
		self.pid = getpid();
		self.since = time(0);
		strncpy(self.line, line, sizeof self.line - 1);
		strcpy(self.user, "(logging in)");
		if (rput("nodes.dat", i, &self, sizeof self))
			node = i;
	}
	unlock("nodes");
	if (node < 0)
		return 0;
	sprintf(p, "node/%02d.msg", node);
	unlink(p);
	return 1;
}

static int unflag(void)			/* take the flags set for us */
{
	struct node d;
	int f = 0;
	if (!rget("nodes.dat", node, &d, sizeof d) || !d.flags)
		return 0;
	if (lock("nodes")) {
		if (rget("nodes.dat", node, &d, sizeof d)) {
			f = d.flags;
			d.flags = 0;
			rput("nodes.dat", node, &d, sizeof d);
		}
		unlock("nodes");
	}
	return f;
}

/* ---- time ---- */

static int limit(void) { return u.level >= SYSOP ? 0 : u.mins ? (int)u.mins : cfg.mins; }
static int spent(void) { return (int)((secs() - start) / 60); }

long left(void)
{
	if (uno < 0 || !limit())
		return -1;
	return (long)limit() - u.used - spent();
}

/* ---- the caller's record ---- */

/* Write what is the session's to change, and take up what is the sysop's. */
void usave(void)
{
	static struct user x;
	int ok = 0;
	if (uno < 0)
		return;
	if (u.day != today()) {		/* midnight: a new day's minutes */
		u.day = today();
		u.used = 0;
		start = secs();
	}
	if (!lock("users"))
		return;
	if (rget("users.dat", uno, &x, sizeof x) && x.flags & U_USED && x.first == u.first) {
		ok = 1;
		x.calls = u.calls, x.posts = u.posts, x.ups = u.ups, x.downs = u.downs;
		x.last = u.last, x.day = u.day;
		x.used = u.used + spent();
		memcpy(x.read, u.read, sizeof x.read);
		memcpy(x.from, u.from, sizeof x.from);
		x.flags = (x.flags & ~U_PLAIN) | (u.flags & U_PLAIN);
		rput("users.dat", uno, &x, sizeof x);
		x.used = u.used;
		u = x;
	}
	unlock("users");
	if (!ok || u.flags & U_LOCK)
		gone = 1;		/* deleted or locked out meanwhile */
}

static void leave(void)
{
	if (uno >= 0) {
		logmsg("%d %s: off after %d minutes", node + 1, u.name, spent());
		usave();
	}
	if (node >= 0 && lock("nodes")) {
		struct node d;
		if (rget("nodes.dat", node, &d, sizeof d) && d.pid == (u16)getpid()) {
			memset(&d, 0, sizeof d);
			rput("nodes.dat", node, &d, sizeof d);
		}
		unlock("nodes");
	}
}

static void off(const char *why)
{
	interrupt();
	out("\n|12%s|07\n", why);
	bye(0);
}

static void pages(void)
{
	static struct rd r;
	char p[16], l[160];
	int ok = 0;
	sprintf(p, "node/%02d.msg", node);
	if (!lock("page"))
		return;
	if (access(p, R_OK) == 0 && rdopen(&r, p) == 0) {
		ok = 1;
		unlink(p);		/* still ours to read */
	}
	unlock("page");
	if (!ok)			/* the terminal may be slow: no lock is held now */
		return;
	interrupt();
	while (rdline(&r, l, sizeof l) >= 0)
		out("|13*** %s|07\n", l);
	rdclose(&r);
	resume();
}

/* Each second of waiting. */
static void tick(void)
{
	int f = unflag();
	long l = left();
	if (f & N_KICK)
		off("The sysop has ended this call.");
	if (f & N_PAGE)
		pages();
	if (uno >= 0 && limit() && l <= 0)
		off("Your time for today is used up.  Call again tomorrow.");
	if (l > 0 && l <= 2 && !warned) {
		warned = 1;
		interrupt();
		out("|12*** %ld minute%s left|07\n", l, l == 1 ? "" : "s");
		resume();
	}
	if (cfg.idle && secs() - lastkey > cfg.idle * 60UL)
		off("Nothing typed for too long.");
	if (f & N_CHAT) {
		interrupt();
		out("\n|13*** The sysop calls you to the chat room.|07\n");
		{
			char *p = inprompt, *b = inbuf, w[sizeof self.what];
			strcpy(w, self.what);
			inprompt = 0;
			doing("Chat");
			chat();
			doing(w);
			inprompt = p, inbuf = b;
		}
		resume();
	}
}

/* ---- small things the other parts use ---- */

int menu(const char *pr)
{
	int c;
	inprompt = (char *)pr, inbuf = "";
	interrupt();
	resume();
	do
		c = key(-1L);
	while (c != '\n' && (c <= ' ' || c > '~'));
	inprompt = 0;
	if (c >= 'a' && c <= 'z')
		c -= 040;
	if (c != '\n')
		putchar(c);
	out("\n");
	nlines = 0;
	return c;
}

int number(const char *pr)
{
	char b[8];
	if (!ask(pr, b, 6, 0) || b[0] < '0' || b[0] > '9')
		return -1;
	return atoi(b);
}

/* limit: seconds, 0 for none but the caller's own time. */
int run(char **av, long lim)
{
	char path[100];
	u32 t0 = secs();
	int pid, st = 0, r, f = 0, i, stop = 0, ours;

	if (av[0][0] == '/')
		strcpy(path, av[0]);
	else
		sprintf(path, "/bin/%s", av[0]);
	fflush(stdout);
	ours = !strncmp(av[0], "bbs", 3);
	if (!ours)
		termend();
	if ((pid = fork()) == 0) {
		for (i = 1; i < NSIG; i++)
			signal(i, SIG_DFL);
		for (i = 3; i < 20; i++)
			close(i);
		/* our own stay in raw mode: in the other, what a transfer's far end
		 * sends at once would wait for the end of a line */
		if (!ours)
			stty(0, T_DEFAULT);
		setenv("HOME", BBSDIR, 1);
		setenv("USER", BBSUSER, 1);
		setenv("SHELL", "/bin/bbs", 1);
		execv(path, av);
		perror(path);
		_exit(126);
	}
	if (pid < 0) {
		termraw();
		out("The system is too busy now.\n");
		return -1;
	}
	while ((r = waitnb(&st)) != pid) {
		if (r < 0 && errno != EINTR)
			break;
		usleep(200000L);
		f |= unflag();
		if (gone || f & N_KICK || (lim && secs() - t0 >= (u32)lim) || (uno >= 0 && limit() && left() <= 0)) {
			if (!stop++)
				kill(pid, SIGTERM);
			else if (stop > 10)
				kill(pid, SIGKILL);
		}
	}
	termraw();
	lastkey = secs();
	if (gone)
		bye(0);
	if (f)				/* what came meanwhile, for tick() */
		nodeflag(node, f);
	if (stop)
		return -1;
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* ---- the main menu's things ---- */

static void who(void)
{
	struct node d;
	char b[24];
	int i;
	out("\n|11Node Name                    Line    Since           Doing|07\n");
	for (i = 0; i < MAXNODE; i++)
		if (nodeget(i, &d))
			out("|15%3d|07  %-23s %-7.7s %s %s\n", i + 1, d.user, d.line, dstr(d.since, b), d.what);
}

static void page(void)
{
	char b[110];
	struct node d;
	int n;
	who();
	if ((n = number("|14Page which node?|07 ") - 1) < 0)
		return;
	if (n >= MAXNODE || n == node || !nodeget(n, &d)) {
		out("Nobody to page there.\n");
		return;
	}
	if (!ask("|14Say:|07 ", b, sizeof b, 0))
		return;
	clean(b);
	out(nodepage(n, u.name, b) ? "Sent.\n" : "It could not be sent.\n");
}

static void users(void)
{
	struct user x;
	char b[24];
	int i;
	nlines = 0;
	out("\n|11Name                    From                    Calls Posts  Last call|07\n");
	for (i = 0; rget("users.dat", i, &x, sizeof x); i++)
		if (x.flags & U_USED) {
			out("%-23s %-23s %5u %5u  %s\n", x.name, x.from, x.calls, x.posts, dstr(x.last, b));
			if (!more())
				break;
		}
}

static void doors(void)
{
	struct door d;
	char *av[10], *p;
	int i, n, k;
	long l;

	for (;;) {
		doing("Doors");
		nlines = 0;
		out("\n|11 No  Door|07\n");
		for (i = n = 0; i < MAXDOOR; i++)
			if (rget("doors.dat", i, &d, sizeof d) && d.used && u.level >= d.level) {
				out("|15%3d|07  %s\n", i + 1, d.name);
				n++;
				if (!more())
					break;
			}
		if (!n) {
			out("There are none.\n");
			return;
		}
		n = number("|14Which one (Enter: none)?|07 ") - 1;
		if (n < 0)
			return;
		if (n >= MAXDOOR || !rget("doors.dat", n, &d, sizeof d) || !d.used || u.level < d.level)
			continue;
		for (k = 0, p = strtok(d.cmd, " "); p && k < 9; p = strtok(0, " "))
			av[k++] = p;
		av[k] = 0;
		if (!k)
			continue;
		doing(d.name);
		logmsg("%d %s: door %s", node + 1, u.name, d.name);
		l = d.mins * 60L;
		k = run(av, l);
		out("\033[0m%s\n", color ? "\033[?25h" : "");
		if (k < 0)
			out("|12Time is up for that door.|07\n");
		anykey();
	}
}

static int newpw(struct user *x)
{
	char a[24], b[24];
	for (;;) {
		if (!ask("|14New password (4 to 23 characters):|07 ", a, sizeof a, A_HIDE))
			return 0;
		if (strlen(a) < 4) {
			out("That is too short.\n");
			continue;
		}
		ask("|14Again:|07 ", b, sizeof b, A_HIDE);
		if (!strcmp(a, b))
			break;
		out("They are not the same.\n");
	}
	setpass(x, a);
	return 1;
}

static void you(void)
{
	static struct user x;
	char b[24];
	long l;
	for (;;) {
		l = left();
		out("\n|11%s|07 from %s, level %u.  Calls %u, posts %u, uploads %u, downloads %u.\n"
		    "First call %s.  ", u.name, u.from, u.level, u.calls, u.posts, u.ups, u.downs, dstr(u.first, b));
		out(l < 0 ? "No time limit.\n" : "%ld minutes left today.\n", l);
		switch (menu("|14[P]assword, [F]rom, [C]olour on or off, [Q]uit:|07 ")) {
		case 'P':
			ask("|14Present password:|07 ", b, sizeof b, A_HIDE);
			if (!chkpass(&u, b)) {
				out("That is not it.\n");
				break;
			}
			if (newpw(&u) && lock("users")) {
				if (rget("users.dat", uno, &x, sizeof x) && x.first == u.first) {
					memcpy(x.salt, u.salt, sizeof x.salt);
					memcpy(x.hash, u.hash, sizeof x.hash);
					rput("users.dat", uno, &x, sizeof x);
				}
				unlock("users");
				out("Changed.\n");
			}
			break;
		case 'F':
			if (ask("|14Calling from:|07 ", b, sizeof b, 0)) {
				clean(b);
				strcpy(u.from, b);
				usave();
			}
			break;
		case 'C':
			u.flags ^= U_PLAIN;
			if (u.flags & U_PLAIN)
				out("\033[0m");
			color = !(u.flags & U_PLAIN);
			usave();
			break;
		case 'Q':
			return;
		}
	}
}

static void sysop(void)
{
	static char *av[] = { "bbsadm", 0 };
	doing("Managing the BBS");
	run(av, 0L);
	cfgload();
	out("\033[0m\n");
}

/* @NAME@ in the text files */
static const char *var(const char *n)
{
	static char b[24];
	long l;
	if (!strcmp(n, "BBS"))
		return cfg.name;
	if (!strcmp(n, "SYSOP"))
		return cfg.sysop;
	if (!strcmp(n, "USER"))
		return uno >= 0 ? u.name : "caller";
	if (!strcmp(n, "NODE")) {
		sprintf(b, "%d", node + 1);
		return b;
	}
	if (!strcmp(n, "DATE"))
		return dstr(time(0), b);
	if (!strcmp(n, "TIME"))
		return dstr(time(0), b) + 10;
	if (!strcmp(n, "ONLINE")) {
		struct node d;
		int i, c = 0;
		for (i = 0; i < MAXNODE; i++)
			c += nodeget(i, &d);
		sprintf(b, "%d", c);
		return b;
	}
	if (!strcmp(n, "USERS")) {
		static struct user x;
		int i, c = 0;
		for (i = 0; rget("users.dat", i, &x, sizeof x); i++)
			c += (x.flags & U_USED) != 0;
		sprintf(b, "%d", c);
		return b;
	}
	if (!strcmp(n, "CALLS") || !strcmp(n, "POSTS") || !strcmp(n, "LEVEL") || !strcmp(n, "UPS") || !strcmp(n, "DOWNS")) {
		sprintf(b, "%u", uno < 0 ? 0 : n[0] == 'C' ? u.calls : n[0] == 'P' ? u.posts : n[0] == 'L' ? u.level :
			n[0] == 'U' ? u.ups : u.downs);
		return b;
	}
	if (!strcmp(n, "LAST"))
		return uno < 0 ? "never" : dstr(u.last, b);
	if (!strcmp(n, "LEFT")) {
		l = left();
		if (l < 0)
			return "no limit";
		sprintf(b, "%ld minutes", l);
		return b;
	}
	return 0;
}

/* ---- logging in ---- */

static int namefine(const char *s)
{
	int n;
	for (n = 0; s[n]; n++)
		if (!((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= 'A' && s[n] <= 'Z') ||
		      (s[n] >= '0' && s[n] <= '9') || strchr(" .-'", s[n])))
			return 0;
	return n >= 2 && strcasecmp(s, "new") && strcasecmp(s, "all") && strcasecmp(s, "sysop");
}

static int join(void)
{
	struct user x;
	if (!cfg.newusers) {
		out("This BBS is not taking new callers.\n");
		return -1;
	}
	show("newuser.txt");
	memset(&u, 0, sizeof u);
	for (;;) {
		if (!ask("|14The name you want:|07 ", u.name, NAMESZ, 0))
			return -1;
		clean(u.name);
		if (!namefine(u.name))
			out("Use 2 to 23 letters, digits and blanks.\n");
		else if (finduser(u.name, &x) >= 0)
			out("Somebody has that name.\n");
		else
			break;
	}
	if (!newpw(&u))
		return -1;
	ask("|14Where are you calling from?|07 ", u.from, NAMESZ, 0);
	clean(u.from);
	u.level = cfg.newlevel;
	u.rows = 24;
	if ((uno = adduser(&u)) < 0) {
		out("That did not work; try another name.\n");
		return -1;
	}
	logmsg("%d %s: new caller from %s", node + 1, u.name, u.from);
	return uno;
}

/* Count a wrong password for user no, or forget them after a right one: 1 if the
 * name is closed.  That stops new calls only: one that is on goes on, or anybody
 * could end it from outside. */
static int tried(int no, int right)
{
	struct user x;
	int r = 1;
	if (!lock("users"))
		return 1;
	if (rget("users.dat", no, &x, sizeof x)) {
		if (right && !shut(&x)) {
			if (x.fails) {
				x.fails = 0;
				rput("users.dat", no, &x, sizeof x);
			}
		} else if (!right && x.fails < 255) {
			x.fails++;
			rput("users.dat", no, &x, sizeof x);
			if (cfg.maxfail && x.fails == cfg.maxfail)
				logmsg("%d %s: closed after %d wrong passwords", node + 1, x.name, x.fails);
		}
		r = shut(&x);
	}
	unlock("users");
	return r;
}

static int login(void)
{
	char n[NAMESZ], pw[24];
	struct node d;
	int tries, i, no;

	for (tries = 0; tries < 3;) {
		if (!ask("|14Your name, or NEW:|07 ", n, sizeof n, 0)) {
			tries++;
			continue;
		}
		clean(n);
		if (!strcasecmp(n, "new")) {
			if (join() >= 0)
				return 1;
			tries++;
			continue;
		}
		ask("|14Password:|07 ", pw, sizeof pw, A_HIDE);
		memset(&u, 0, sizeof u);
		no = finduser(n, &u);
		/* whether the password is right is not said once the name is closed */
		if (no >= 0 && (shut(&u) || tried(no, chkpass(&u, pw)))) {
			out("There were too many wrong passwords for this name: ask the sysop.\n");
			memset(&u, 0, sizeof u);
			sleep(2);
			return 0;
		}
		if (!chkpass(&u, pw) || no < 0) {	/* the same work for an unknown name */
			logmsg("%d wrong name or password for %s", node + 1, n);
			out("Wrong name or password.\n");
			memset(&u, 0, sizeof u);
			sleep(2);
			tries++;
			continue;
		}
		if (u.flags & U_LOCK) {
			out("The sysop has locked this name.\n");
			return 0;
		}
		for (i = 0; i < MAXNODE; i++)
			if (i != node && nodeget(i, &d) && d.uno == (u16)(no + 1)) {
				out("You are on already, at node %d.\n", i + 1);
				if (!yes("End that call?", 1))
					return 0;
				nodeflag(i, N_KICK);
				for (tries = 0; tries < 20 && nodeget(i, &d) && d.uno == (u16)(no + 1); tries++)
					usleep(500000L);
				finduser(n, &u);	/* as that call left it */
			}
		uno = no;
		return 1;
	}
	return 0;
}

static void bulletins(void)
{
	char f[16];
	int n, any = 0;
	for (n = 1; n <= 9; n++) {
		sprintf(f, "bulletin%d.txt", n);
		if (show(f))
			any = 1, anykey();
	}
	if (!any)
		out("There are no bulletins.\n");
}

int main(void)
{
	struct msg m;
	char pr[60], b[24];
	char *t;
	long l;
	u32 num;
	int n;

	umask(077);
	if (chdir(BBSDIR) < 0 || access("users.dat", R_OK) < 0) {
		fdprintf(1, "The BBS is not set up here: root runs bbsadm -i.\r\n");
		sleep(1);
		return 1;
	}
	if (gtty(0) < 0)
		return 1;
	if ((t = ttyname(0)))
		strncpy(line, strncmp(t, "/dev/", 5) ? t : t + 5, sizeof line - 1);
	cfgload();
	start = secs();
	onbye = leave;
	onvar = var;
	termbegin();
	if (!takenode()) {
		out("All nodes are busy.  Call again later.\n");
		bye(0);
	}
	ontick = tick;
	detect();
	show("welcome.txt");
	if (!login()) {
		out("Goodbye.\n");
		bye(0);
	}
	if (u.flags & U_PLAIN)
		color = 0;
	start = secs();
	if (u.day != today()) {
		u.day = today();
		u.used = 0;
	}
	self.uno = uno + 1;
	strcpy(self.user, u.name);
	doing("Main menu");
	chatname = u.name;
	u.calls++;
	num = u.last;
	u.last = time(0);
	logmsg("%d %s: on at %s, call %u", node + 1, u.name, line, u.calls);
	usave();
	if (limit() && left() <= 0)
		off("Your time for today is used up.  Call again tomorrow.");
	if (show("bulletin1.txt"))
		anykey();
	show("main.txt");		/* its picture clears the screen: then the news */
	out("Welcome, |15%s|07.  ", u.name);
	if (num)
		out("You last called on %s.", dstr(num, b));
	out("\n");
	for (n = 0, num = u.read[0]; n < 99 && mget(0, num, 1, &m, u.name); num = m.num)
		n += !strcasecmp(m.to, u.name);
	if (n)
		out("|13You have new mail: %d.|07  Press E at the main menu.\n", n);
	for (;;) {
		doing("Main menu");
		l = left();
		sprintf(pr, l < 0 ? "|14Main|07 (? for the menu): " : "|14Main|07 (%ld min left, ? for the menu): ", l);
		n = menu(pr);
		usave();		/* takes up what the sysop has changed */
		switch (n) {
		case '?': case '\n': show("main.txt"); break;
		case 'M': messages(); break;
		case 'E': mail(); break;
		case 'F': files(); break;
		case 'D': doors(); break;
		case 'C': doing("Chat"); chat(); break;
		case 'W': who(); break;
		case 'P': page(); break;
		case 'B': bulletins(); break;
		case 'U': users(); break;
		case 'Y': you(); break;
		case 'S':
			if (u.level >= SYSOP)
				sysop();
			break;
		case 'G': case 'Q':
			if (yes("Leave the BBS?", 1)) {
				show("goodbye.txt");
				bye(0);
			}
			break;
		}
	}
}
