/* Shell: pipelines, < > >> redirection, ; & && ||, quotes, * and ? globs,
 * # comments, $? and $$, scripts.  Builtins: cd exit exec umask wait. */
#include <libc.h>

#define MAXARG 120
#define POOL 3000

static char line[512], pool[POOL], *tok[MAXARG + 1];
static unsigned char quoted[MAXARG + 1];
static int ntok, pp, status, interactive, ttyflags;

static void err(const char *a, const char *b)
{
	fprintf(2, "%s: %s\n", a, b);
	status = 1;
}

/* Wildcards in literal (quoted) text are stored with the top bit set. */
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
		if (!*s || (*p != '?' && (*p & 0177) != (*s & 0177)))
			return 0;
	}
	return !*s;
}

static int addtok(const char *a, const char *b, int q)
{
	unsigned n = strlen(a) + strlen(b) + 1;
	if (ntok >= MAXARG || pp + n > POOL)
		return -1;
	tok[ntok] = strcat(strcpy(pool + pp, a), b);
	quoted[ntok++] = q;
	pp += n;
	return 0;
}

/* Expand wildcards in the last path component. */
static int glob(char *w)
{
	char dir[64], name[DIRSIZ + 1], *base = w, *p;
	struct dirent de;
	int fd, first = ntok, i, j, wild = 0;

	for (p = w; *p; p++) {
		if (*p == '/')
			base = p + 1;
		if (*p == '*' || *p == '?')
			wild = 1;
	}
	if (wild && base - w < (int)sizeof dir) {
		memcpy(dir, w, base - w);
		dir[base - w] = 0;
		if ((fd = open(*dir ? dir : ".", O_RDONLY)) >= 0) {
			while (read(fd, &de, sizeof de) == sizeof de) {
				if (!de.d_ino || (de.d_name[0] == '.' && *base != '.'))
					continue;
				memcpy(name, de.d_name, DIRSIZ);
				name[DIRSIZ] = 0;
				if (match(base, name) && addtok(dir, name, 1) < 0) {
					close(fd);
					return -1;
				}
			}
			close(fd);
		}
		for (i = first + 1; i < ntok; i++)	/* sort */
			for (j = i; j > first && strcmp(tok[j - 1], tok[j]) > 0; j--) {
				p = tok[j];
				tok[j] = tok[j - 1];
				tok[j - 1] = p;
			}
	}
	if (ntok > first)
		return 0;
	for (p = w; *p; p++)
		*p &= 0177;
	return addtok(w, "", 1);
}

static int utoa(char *b, unsigned v)
{
	char t[6];
	int i = 0, n = 0;
	do
		t[i++] = '0' + v % 10;
	while (v /= 10);
	while (i)
		b[n++] = t[--i];
	return n;
}

/* Split into tokens; operators are unquoted tokens. */
static int lex(char *s)
{
	char w[256], op[3];
	int n, q;

	ntok = pp = 0;
	for (;;) {
		while (*s == ' ' || *s == '\t')
			s++;
		if (!*s || *s == '#')
			break;
		if (strchr("|&;<>", *s)) {
			op[0] = *s++;
			op[1] = op[2] = 0;
			if (*s == op[0] && op[0] != '<' && op[0] != ';')
				op[1] = *s++;
			if (addtok(op, "", 0) < 0)
				goto big;
			continue;
		}
		for (n = q = 0; *s && (q || !strchr(" \t|&;<>", *s)); s++) {
			if (n > (int)sizeof w - 8)
				goto big;
			if (q ? *s == q : *s == '\'' || *s == '"')
				q = q ? 0 : *s;
			else if (*s == '\\' && q != '\'' && s[1])
				w[n++] = *++s | 0200;
			else if (*s == '$' && q != '\'' && s[1] == '?')
				n += utoa(w + n, status), s++;
			else if (*s == '$' && q != '\'' && s[1] == '$')
				n += utoa(w + n, getpid()), s++;
			else
				w[n++] = q ? *s | 0200 : *s;
		}
		if (q) {
			err("sh", "unmatched quote");
			return -1;
		}
		w[n] = 0;
		if (glob(w) < 0)
			goto big;
	}
	tok[ntok] = NULL;
	return 0;
big:
	err("sh", "line too long");
	return -1;
}

static int isop(int i, const char *s) { return i < ntok && !quoted[i] && !strcmp(tok[i], s); }

static void run(char **av)
{
	static char *shav[MAXARG + 2];
	char path[80];
	int i;

	if (strchr(av[0], '/') || strlen(av[0]) > 60)
		strncpy(path, av[0], sizeof path - 1), path[sizeof path - 1] = 0;
	else {
		strcpy(path, "/bin/");
		strcat(path, av[0]);
	}
	execv(path, av);
	if (errno == ENOEXEC) {		/* a script */
		shav[0] = "sh";
		shav[1] = path;
		for (i = 1; av[i] && i < MAXARG; i++)
			shav[i + 1] = av[i];
		execv("/bin/sh", shav);
	}
	err(av[0], errno == ENOENT && !strchr(av[0], '/') ? "not found" : strerror(errno));
	_exit(127);
}

/* Parse one simple command in tok[a..b); apply redirections when apply. */
static int simple(int a, int b, char **av, int apply)
{
	int n = 0, fd, t, out, app;
	for (; a < b; a++) {
		out = isop(a, ">");
		app = isop(a, ">>");
		if (out || app || isop(a, "<")) {
			if (++a >= b || !quoted[a]) {
				err("sh", "syntax error");
				return -1;
			}
			if (!apply)
				continue;
			t = out || app;
			fd = open(tok[a], !t ? O_RDONLY : app ? O_WRONLY | O_CREAT | O_APPEND
			      : O_WRONLY | O_CREAT | O_TRUNC, 0666);
			if (fd < 0) {
				err(tok[a], strerror(errno));
				return -1;
			}
			if (fd != t) {
				dup2(fd, t);
				close(fd);
			}
		} else if (!quoted[a]) {
			err("sh", "syntax error");
			return -1;
		} else
			av[n++] = tok[a];
	}
	av[n] = NULL;
	if (!n)
		err("sh", "syntax error");
	return n ? n : -1;
}

static int builtin(char **av)
{
	struct passwd pw;
	int m;
	if (!strcmp(av[0], "cd")) {
		const char *d = av[1];
		if (!d)
			d = getpwuid(getuid(), &pw) ? pw.home : "/";
		status = 0;
		if (chdir(d) < 0)
			err(d, strerror(errno));
	} else if (!strcmp(av[0], "exit"))
		exit(av[1] ? atoi(av[1]) : status);
	else if (!strcmp(av[0], "umask")) {
		status = 0;
		if (av[1] && (m = octal(av[1])) >= 0)
			umask(m);
		else {
			umask(m = umask(0));
			printf("%04o\n", m);
			flush();
		}
	} else if (!strcmp(av[0], "wait")) {
		while (wait(NULL) >= 0)
			;
		status = 0;
	} else if (!strcmp(av[0], "exec") && av[1])
		run(av + 1);
	else
		return 0;
	return 1;
}

static void report(int pid, int st)
{
	int s = st & 0177;
	status = s ? 128 + s : st >> 8 & 0377;
	if (s && s != SIGINT && s != SIGPIPE)
		fprintf(2, "%d: killed by signal %d\n", pid, s);
}

static void pipeline(int a, int b, int bg)
{
	char *av[MAXARG + 1];
	int e, in = -1, p[2], pid = 0, last, st, i, fd;

	for (e = a; e < b && !isop(e, "|"); e++)
		;
	if (e == b && !bg) {
		for (i = a, st = 0; i < b; i++)
			st |= !quoted[i];
		if (!st && simple(a, b, av, 0) > 0 && builtin(av))
			return;
	}
	for (;; a = e + 1) {
		for (e = a; e < b && !isop(e, "|"); e++)
			;
		last = e == b;
		if (!last && pipe(p) < 0) {
			err("pipe", strerror(errno));
			break;
		}
		if ((pid = fork()) < 0) {
			err("fork", strerror(errno));
			if (!last)
				close(p[0]), close(p[1]);
			break;
		}
		if (pid == 0) {
			if (bg) {
				signal(SIGINT, SIG_IGN);
				signal(SIGQUIT, SIG_IGN);
				if (in < 0 && (fd = open("/dev/null", O_RDONLY)) >= 0)
					dup2(fd, 0), close(fd);
			} else if (interactive) {
				signal(SIGINT, SIG_DFL);
				signal(SIGQUIT, SIG_DFL);
			}
			if (in >= 0)
				dup2(in, 0), close(in);
			if (!last)
				dup2(p[1], 1), close(p[0]), close(p[1]);
			if (simple(a, e, av, 1) < 0)
				_exit(1);
			if (builtin(av))
				exit(status);
			run(av);
		}
		if (in >= 0)
			close(in);
		in = -1;
		if (last)
			break;
		in = p[0];
		close(p[1]);
	}
	if (in >= 0)
		close(in);
	if (pid <= 0)
		return;
	if (bg) {
		fprintf(2, "%d\n", pid);
		status = 0;
		return;
	}
	while ((i = wait(&st)) != pid)
		if (i < 0 && errno != EINTR)
			return;
	if (interactive)		/* a killed program may leave raw mode */
		stty(0, ttyflags);
	report(pid, st);
}

static void execute(void)
{
	int a = 0, b, skip = 0;
	while (a < ntok) {
		for (b = a; b < ntok && !isop(b, ";") && !isop(b, "&") && !isop(b, "&&") &&
		     !isop(b, "||"); b++)
			;
		if (a == b) {
			err("sh", "syntax error");
			return;
		}
		if (!skip)
			pipeline(a, b, isop(b, "&"));
		if (isop(b, "&&"))
			skip = status != 0;
		else if (isop(b, "||"))
			skip = status == 0;
		else
			skip = 0;
		a = b + 1;
	}
}

int main(int argc, char **argv)
{
	int fd = 0, n;

	if (argc > 2 && !strcmp(argv[1], "-c")) {
		if (lex(argv[2]) == 0)
			execute();
		return status;
	}
	if (argc > 1) {
		if ((fd = open(argv[1], O_RDONLY)) < 0) {
			perror(argv[1]);
			return 1;
		}
		dup2(fd, 15);		/* out of the way of children */
		close(fd);
		fd = 15;
	} else if ((ttyflags = gtty(0)) >= 0) {
		interactive = 1;
		signal(SIGINT, SIG_IGN);
		signal(SIGQUIT, SIG_IGN);
	}
	for (;;) {
		if (interactive)
			fprintf(2, geteuid() ? "$ " : "# ");
		if ((n = getline(fd, line, sizeof line)) < 0)
			break;
		if (lex(line) == 0)
			execute();
	}
	if (interactive)
		fprintf(2, "logout\n");
	return status;
}
