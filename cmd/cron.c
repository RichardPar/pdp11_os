/* cron: run commands at set times, from /etc/crontab.
 *
 *	cron [-f]	the daemon; -f stays in the foreground
 *	cron -t [file]	only check the table
 *
 * Each line of the table is five time fields (minute, hour, day of the month,
 * month, day of the week), a user, and a command for sh.  The table is read
 * again when it changes.  It says what root runs, so it must belong to root
 * and be writable by nobody else. */
#include <libc.h>
#include <ctype.h>

#define TABLE "/etc/crontab"
#define MAXJOB 40
#define STEP 5			/* minutes: a bigger jump is the clock being set */

static struct job {
	u8 set[5][8];		/* a bit for each value of a field */
	u8 any;			/* bit i: field i began with * */
	char user[16], cmd[160];
} job[MAXJOB];
static int njob, fg, bad;
static const char *table = TABLE;
static const struct { int lo, hi; const char *names; } field[5] = {
	{ 0, 59, 0 }, { 0, 23, 0 }, { 1, 31, 0 },
	{ 1, 12, "janfebmaraprmayjunjulaugsepoctnovdec" },
	{ 0, 7, "sunmontuewedthufrisat" }
};
#define HAS(s, v) ((s)[(v) >> 3] & 1 << ((v) & 7))

/* A daemon has no terminal of its own: messages, and what the commands write,
 * go to the console, opened each time because a login there revokes it. */
static int console(void)
{
	int fd = fg ? dup(2) : open("/dev/console", O_WRONLY);
	return fd < 0 ? open("/dev/null", O_WRONLY) : fd;
}

static void say(const char *what, int line, const char *why)
{
	int fd = console();
	if (line)
		fdprintf(fd, "cron: %s line %d: %s\n", what, line, why);
	else
		fdprintf(fd, "cron: %s: %s\n", what, why);
	close(fd);
	bad = 1;
}

/* A number, or for months and days a name; -1 if neither. */
static int value(char **p, int f)
{
	const char *n = field[f].names;
	char *s = *p;
	int i, v = 0;

	if (isdigit((unsigned char)*s)) {
		for (; isdigit((unsigned char)*s); s++)
			if ((v = v * 10 + *s - '0') > 99)
				return -1;
		*p = s;
		return v;
	}
	for (i = 0; n && n[3 * i]; i++)
		if (tolower((unsigned char)s[0]) == n[3 * i] &&
		    tolower((unsigned char)s[1]) == n[3 * i + 1] &&
		    tolower((unsigned char)s[2]) == n[3 * i + 2]) {
			*p = s + 3;
			return i + field[f].lo;
		}
	return -1;
}

/* One field: a list of *, a, a-b, each range with perhaps /step.  0 if wrong. */
static int parse(char *s, int f, u8 *set)
{
	int a, b, step;
	for (;;) {
		if (*s == '*') {
			s++;
			a = field[f].lo;
			b = f == 4 ? 6 : field[f].hi;
		} else {
			if ((a = b = value(&s, f)) < 0)
				return 0;
			if (*s == '-') {
				s++;
				b = value(&s, f);
			} else if (*s == '/')
				return 0;
		}
		step = 1;
		if (*s == '/') {
			s++;
			if (!isdigit((unsigned char)*s) || (step = value(&s, f)) < 1)
				return 0;
		}
		if (a < field[f].lo || b > field[f].hi || a > b)
			return 0;
		for (; a <= b; a += step)
			set[a >> 3] |= 1 << (a & 7);
		if (!*s)
			return 1;
		if (*s++ != ',')
			return 0;
	}
}

static char *word(char **p)
{
	char *s = *p, *w;
	while (*s == ' ' || *s == '\t')
		s++;
	for (w = s; *s && *s != ' ' && *s != '\t'; s++)
		;
	if (*s)
		*s++ = 0;
	*p = s;
	return w;
}

/* A line of the table into j: 0, or what is wrong with it. */
static const char *entry(char *p, struct job *j)
{
	struct passwd pw;
	char *w;
	int i;

	memset(j, 0, sizeof *j);
	for (i = 0; i < 5; i++) {
		w = word(&p);
		if (*w == '*')
			j->any |= 1 << i;
		if (!parse(w, i, j->set[i]))
			return "bad time";
	}
	if (HAS(j->set[4], 7))
		j->set[4][0] |= 1;		/* 7 is Sunday too */
	w = word(&p);
	if (strlen(w) >= sizeof j->user || !getpwnam(w, &pw))
		return "no such user";
	strcpy(j->user, w);
	while (*p == ' ' || *p == '\t')
		p++;
	if (!*p)
		return "no command";
	if (strlen(p) >= sizeof j->cmd)
		return "command too long";
	strcpy(j->cmd, p);
	return 0;
}

static void load(void)
{
	static struct rd r;
	struct stat st;
	char line[256], *p;
	const char *why;
	int n, len;

	njob = 0;
	if (rdopen(&r, table) < 0) {
		say(table, 0, strerror(errno));
		return;
	}
	/* of the file opened, not of whatever has the name by now */
	if (fstat(r.fd, &st) < 0 || (st.st_mode & S_IFMT) != S_IFREG || st.st_uid || st.st_mode & 022) {
		rdclose(&r);
		say(table, 0, "must be root's, and writable only by root");
		return;
	}
	for (n = 1; (len = rdline(&r, line, sizeof line)) >= 0; n++) {
		for (p = line; *p == ' ' || *p == '\t'; p++)
			;
		if (len < (int)sizeof line - 1 && (!*p || *p == '#'))
			continue;
		if (len == sizeof line - 1) {	/* the rest must not pass for a line */
			while ((len = rdline(&r, line, sizeof line)) == sizeof line - 1)
				;
			why = "too long";
		}
		else if (njob == MAXJOB)
			why = "too many commands";
		else
			why = entry(p, &job[njob]);
		if (why)
			say(table, n, why);
		else
			njob++;
	}
	rdclose(&r);
}

static void start(struct job *j)
{
	char home[48], user[24], shell[48], *ev[5];
	static char *av[4] = { "sh", "-c" };
	struct passwd pw;
	int fd, i;

	if ((i = fork()) != 0) {
		if (i < 0)
			say(j->user, 0, "cannot start a process");
		return;
	}
	if (!getpwnam(j->user, &pw)) {
		say(j->user, 0, "no such user");
		_exit(1);
	}
	/* the console is opened before the process leads a group, and so does
	 * not take it from whoever is logged in there */
	fd = console();
	close(0);
	open("/dev/null", O_RDONLY);
	dup2(fd, 1);
	dup2(fd, 2);
	for (i = 3; i < 32; i++)
		close(i);
	setpgrp();
	if (setgid(pw.gid) < 0 || setuid(pw.uid) < 0)
		_exit(1);
	umask(022);
	if (chdir(pw.home) < 0)
		chdir("/");
	signal(SIGHUP, SIG_DFL);
	signal(SIGINT, SIG_DFL);
	signal(SIGQUIT, SIG_DFL);
	signal(SIGPIPE, SIG_DFL);
	strcat(strcpy(home, "HOME="), pw.home);
	strcat(strcpy(user, "USER="), pw.name);
	strcat(strcpy(shell, "SHELL="), pw.shell);
	ev[0] = home;
	ev[1] = user;
	ev[2] = shell;
	ev[3] = "PATH=/bin";
	ev[4] = NULL;
	av[2] = j->cmd;
	execve("/bin/sh", av, ev);
	_exit(127);
}

/* Start what is due in minute m, counted from 1970. */
static void due(long m)
{
	time_t t = m * 60;
	struct tm *tm = gmtime(&t);
	struct job *j;
	int dom, dow;

	for (j = job; j < job + njob; j++) {
		if (!HAS(j->set[0], tm->tm_min) || !HAS(j->set[1], tm->tm_hour) ||
		    !HAS(j->set[3], tm->tm_mon + 1))
			continue;
		dom = HAS(j->set[2], tm->tm_mday) != 0;
		dow = HAS(j->set[4], tm->tm_wday) != 0;
		/* both days given: either will do */
		if (j->any & (1 << 2 | 1 << 4) ? dom && dow : dom || dow)
			start(j);
	}
}

static int running(void)
{
	struct pinfo p;
	int i;
	for (i = 0; getproc(i, &p) >= 0; i++)
		if (p.state != P_FREE && p.state != P_ZOMBIE && p.uid == 0 &&
		    p.pid != (u16)getpid() && !strncmp(p.comm, "cron", DIRSIZ))
			return 1;
	return 0;
}

int main(int argc, char **argv)
{
	struct stat st, old;
	long m, last;
	int c, test = 0, st1;

	while ((c = getopt(argc, argv, "ft")) != -1)
		if (c == 'f')
			fg = 1;
		else if (c == 't')
			test = 1;
		else
			goto usage;
	if (argc - optind > test) {
usage:
		fdprintf(2, "usage: cron [-f] | cron -t [file]\n");
		return 1;
	}
	if (test) {
		fg = 1;
		if (optind < argc)
			table = argv[optind];
		load();
		printf("%d command%s\n", njob, njob == 1 ? "" : "s");
		return bad;
	}
	if (getuid()) {
		fdprintf(2, "cron: not permitted\n");
		return 1;
	}
	if (running()) {
		fdprintf(2, "cron: already running\n");
		return 1;
	}
	if (!fg) {
		if ((c = fork()) != 0) {
			if (c < 0)
				perror("cron: fork");
			return c < 0;
		}
		setpgrp();
		chdir("/");
		close(0);
		open("/dev/null", O_RDWR);
		dup2(0, 1);
		dup2(0, 2);
		signal(SIGINT, SIG_IGN);
	}
	signal(SIGHUP, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	memset(&old, 0, sizeof old);
	last = time(0) / 60;
	for (c = 1;; c = 0) {
		if (stat(table, &st) < 0)
			memset(&st, 0, sizeof st);
		if (c || memcmp(&st, &old, sizeof st)) {
			old = st;
			load();
		}
		m = time(0) / 60;
		if (m > last + STEP || m < last - STEP)
			last = m - 1;		/* the clock was set: go on from there */
		while (last < m)		/* set back a little: wait for last to pass */
			due(++last);
		while (waitnb(&st1) > 0)
			;
		c = 60 - (int)(time(0) % 60);
		sleep(c > 10 ? 10 : c);		/* short, to see the clock being set */
	}
}
