/* Shell: pipelines, < > >> redirection, ; & && ||, quotes, * and ? globs,
 * # comments, scripts, variables ($NAME ${NAME} $? $$, not split into words).
 * Builtins: cd exit exec umask wait export unset set and . (read a file). */
#include <libc.h>

#define MAXARG 120
#define POOL 3000

static char pool[POOL], *tok[MAXARG + 1];
static unsigned char quoted[MAXARG + 1];
static int ntok, pp, status, interactive, ttyflags;

static void err(const char *a, const char *b)
{
	fprintf(2, "%s: %s\n", a, b);
	status = 1;
}

/* Variables: a flag byte (1, or 2 if exported) then NAME=value, end to end. */
static char vars[1500];
static int vlen;
static char *env[100];

static int namelen(const char *s)
{
	int n = 0;
	while ((s[n] >= 'A' && s[n] <= 'Z') || (s[n] >= 'a' && s[n] <= 'z') || s[n] == '_' ||
	       (n && s[n] >= '0' && s[n] <= '9'))
		n++;
	return n;
}
static char *findvar(const char *name, int n)
{
	char *v;
	for (v = vars; v < vars + vlen; v += strlen(v + 1) + 2)
		if (!strncmp(v + 1, name, n) && v[n + 1] == '=')
			return v;
	return NULL;
}
static int delvar(const char *name, int n)	/* returns its flag */
{
	char *v = findvar(name, n), *e;
	int f;
	if (!v)
		return 0;
	f = *v;
	for (e = v + strlen(v + 1) + 2; e < vars + vlen; )
		*v++ = *e++;
	vlen = v - vars;
	return f;
}
static void setvar(const char *s, int flag)	/* s is NAME=value */
{
	int n = strlen(s) + 2, k = namelen(s), f;
	char *v = findvar(s, k);
	if (vlen + n - (v ? (int)strlen(v + 1) + 2 : 0) > (int)sizeof vars) {
		err("sh", "too many variables");
		return;
	}
	f = delvar(s, k);
	vars[vlen] = f > flag ? f : flag;
	strcpy(vars + vlen + 1, s);
	vlen += n;
}
static int assignment(const char *s)
{
	int n = namelen(s);
	return n && s[n] == '=';
}
static void mkenv(void)
{
	char *v;
	int n = 0;
	for (v = vars; v < vars + vlen; v += strlen(v + 1) + 2)
		if (*v == 2 && n < 99)
			env[n++] = v + 1;
	env[n] = NULL;
	environ = env;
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

/* Split one command, up to ; & && || or the end, into tokens.  < > >> and |
 * are unquoted tokens.  Returns 0 at the end of the line, ';', '&', 'A' (&&),
 * 'O' (||) or -1. */
static int lex(char **sp)
{
	char w[256], op[3], *s = *sp, *v;
	int n, q, k, sep = 0, any, brace;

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
			if (op[0] == ';' || op[0] == '&' || op[1] == '|') {
				sep = op[1] ? op[0] == '&' ? 'A' : 'O' : op[0];
				break;
			}
			if (addtok(op, "", 0) < 0)
				goto big;
			continue;
		}
		for (n = q = any = 0; *s && (q || !strchr(" \t|&;<>", *s)); s++) {
			if (n > (int)sizeof w - 8)
				goto big;
			if (q ? *s == q : *s == '\'' || *s == '"')
				q = q ? 0 : *s, any |= 1;
			else if (*s == '\\' && q != '\'' && s[1])
				w[n++] = *++s | 0200;
			else if (*s == '$' && q != '\'' && s[1] == '?')
				n += utoa(w + n, status), s++;
			else if (*s == '$' && q != '\'' && s[1] == '$')
				n += utoa(w + n, getpid()), s++;
			else if (*s == '$' && q != '\'' &&
				 (k = namelen(s + 1 + (brace = s[1] == '{'))) &&
				 (!brace || s[k + 2] == '}')) {
				any |= 2;
				v = findvar(s + 1 + brace, k);
				s += k + 2 * brace;
				if (v)
					for (v += k + 2; *v; v++) {
						if (n > (int)sizeof w - 8)
							goto big;
						w[n++] = q ? *v | 0200 : *v;
					}
			} else
				w[n++] = q ? *s | 0200 : *s;
		}
		if (q) {
			err("sh", "unmatched quote");
			return -1;
		}
		w[n] = 0;
		if (!n && any == 2)	/* unset, unquoted: nothing */
			continue;
		if (glob(w) < 0)
			goto big;
	}
	tok[ntok] = NULL;
	*sp = s;
	return sep;
big:
	err("sh", "line too long");
	return -1;
}

static int isop(int i, const char *s) { return i < ntok && !quoted[i] && !strcmp(tok[i], s); }

static void run(char **av)
{
	static char *shav[MAXARG + 2];
	char path[120], *p, *d;
	int i, e = ENOENT;

	mkenv();
	d = findvar("PATH", 4);
	d = d ? d + 6 : "/bin";
	do {			/* each directory of PATH; empty means here */
		p = path;
		if (strchr(av[0], '/'))
			d = "";
		else {
			while (*d && *d != ':' && p < path + 80)
				*p++ = *d++;
			if (*d && *d != ':') {		/* too long: skip it */
				while (*d && *d != ':')
					d++;
				continue;
			}
			if (p > path)
				*p++ = '/';
		}
		if (strlen(av[0]) > sizeof path - 1 - (p - path))
			continue;
		strcpy(p, av[0]);
		execv(path, av);
		if (errno != ENOENT && errno != ENOTDIR)
			e = errno;
	} while (e != ENOEXEC && *d++);
	errno = e;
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

static char **asg;		/* NAME=value words before the command */
static int nasg;

/* Parse one simple command in tok[a..b); apply redirections when apply. */
static int simple(int a, int b, char **av, int apply)
{
	static char *as[MAXARG];
	int n = 0, fd, t, out, app;
	asg = as;
	nasg = 0;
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
		} else if (!n && assignment(tok[a]))
			as[nasg++] = tok[a];
		else
			av[n++] = tok[a];
	}
	av[n] = NULL;
	if (!n && !nasg) {
		err("sh", "syntax error");
		return -1;
	}
	return n;
}

static void source(int fd, int prompt);

static int builtin(char **av)
{
	struct passwd pw;
	char *v;
	int m, i;
	if (!strcmp(av[0], "cd")) {
		const char *d = av[1];
		if (!d && (v = findvar("HOME", 4)))
			d = v + 6;
		else if (!d)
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
	} else if (!strcmp(av[0], "export") || !strcmp(av[0], "set")) {
		status = 0;
		for (i = 1; av[i]; i++)
			if (assignment(av[i]))
				setvar(av[i], *av[0] == 'e' ? 2 : 1);
			else if (*av[0] == 'e' && (v = findvar(av[i], strlen(av[i]))))
				*v = 2;
			else
				err(av[i], "not a variable");
		if (i == 1)
			for (v = vars; v < vars + vlen; v += strlen(v + 1) + 2)
				if (*v == 2 || *av[0] == 's')
					printf("%s\n", v + 1);
		flush();
	} else if (!strcmp(av[0], "unset")) {
		status = 0;
		for (i = 1; av[i]; i++)
			delvar(av[i], strlen(av[i]));
	} else if (!strcmp(av[0], ".") && av[1]) {
		status = 0;
		if ((m = open(av[1], O_RDONLY)) < 0)
			err(av[1], strerror(errno));
		else {
			source(m, 0);
			close(m);
		}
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
	int e, in = -1, p[2], pid = 0, last, st, i, fd, n;

	for (e = a; e < b && !isop(e, "|"); e++)
		;
	if (e == b && !bg) {
		for (i = a, st = 0; i < b; i++)
			st |= !quoted[i];
		if (!st) {
			if ((n = simple(a, b, av, 0)) < 0)
				return;
			if (n == 0) {
				status = 0;
				for (i = 0; i < nasg; i++)
					setvar(asg[i], 1);
				return;
			}
			if (!nasg && builtin(av))
				return;
		}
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
			if ((n = simple(a, e, av, 1)) < 0)
				_exit(1);
			for (i = 0; i < nasg; i++)
				setvar(asg[i], 2);
			if (!n)
				_exit(0);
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

/* Each command is expanded only when its turn comes: A=1; echo $A */
static void execute(char *s)
{
	int sep, skip = 0;
	do {
		if ((sep = lex(&s)) < 0)
			return;
		if (!ntok) {
			if (sep)
				err("sh", "syntax error");
			return;
		}
		if (!skip)
			pipeline(0, ntok, sep == '&');
		if (sep == 'A')
			skip = status != 0;
		else if (sep == 'O')
			skip = status == 0;
		else
			skip = 0;
	} while (sep);
}

static void source(int fd, int prompt)
{
	char line[512];
	for (;;) {
		if (prompt)
			fprintf(2, geteuid() ? "$ " : "# ");
		if (getline(fd, line, sizeof line) < 0)
			break;
		execute(line);
	}
}

int main(int argc, char **argv)
{
	int fd = 0;
	char **e, *v, path[60];

	for (e = environ; *e; e++)
		if (assignment(*e))
			setvar(*e, 2);
	if (argc > 2 && !strcmp(argv[1], "-c")) {
		execute(argv[2]);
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
	if (argv[0][0] == '-' && (v = findvar("HOME", 4)) && strlen(v + 6) < 48) {
		strcat(strcpy(path, v + 6), "/.profile");	/* login shell */
		if ((fd = open(path, O_RDONLY)) >= 0) {
			source(fd, 0);
			close(fd);
		}
		fd = 0;
	}
	source(fd, interactive);
	if (interactive)
		fprintf(2, "logout\n");
	return status;
}
