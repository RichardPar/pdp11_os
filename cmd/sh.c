/* Shell: pipelines, < > >> redirection, ; & && ||, quotes, * and ? globs,
 * # comments, scripts, variables ($NAME ${NAME} $? $$ $0-$9 $# $* $@), command
 * substitution (`...` and $(...)), if, while, until, for, case.  Unquoted
 * expansions are split into words, except in NAME=value.
 * Builtins: cd exit exec umask wait export unset set . read shift break
 * continue true false : */
#include <libc.h>

#define MAXARG 120
#define POOL 4000

static char pool[POOL], *tok[MAXARG + 1];
static unsigned char quoted[MAXARG + 1];
static int ntok, pp, status, interactive, ttyflags;
static char **pos, *name0 = "sh";	/* $1..., $0 */
static int npos;
static int leaving, cont;			/* loops left to break, or continue */
static volatile int intr;		/* ^C at an interactive shell */

static void err(const char *a, const char *b)
{
	fdprintf(2, "%s: %s\n", a, b);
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
static int noglob;			/* keep the word whole, marks and all */

static int glob(char *w)
{
	char dir[64], name[DIRSIZ + 1], *base = w, *p;
	struct dirent de;
	int fd, first = ntok, i, j, wild = 0;

	if (noglob)
		return addtok(w, "", 1);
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

static char text[6000];			/* constructs being run, nested by . */
static int tlen;
static char w[600];			/* word being built */
static int wn;
static int substat;			/* status of the last substitution, or -1 */

/* Add a character to the word.  split: white space ends it. */
static int put(int c, int split, int q)
{
	if (split && (c == ' ' || c == '\t' || c == '\n')) {
		w[wn] = 0;
		c = wn ? glob(w) : 0;
		wn = 0;
		return c;
	}
	if (wn > (int)sizeof w - 8)
		return -1;
	w[wn++] = q ? c | 0200 : c;
	return 0;
}
static int puts_(const char *v, int split, int q)
{
	for (; *v; v++)
		if (put(*v, split, q) < 0)
			return -1;
	return 0;
}

/* s is at ` or $( : the closing character, or NULL. */
static char *subend(char *s)
{
	int depth = 0, q = 0;
	if (*s == '`') {
		for (s++; *s && *s != '\n' && *s != '`'; s++)
			if (*s == '\\' && s[1])
				s++;
		return *s == '`' ? s : NULL;
	}
	for (s++; *s && *s != '\n'; s++) {
		if (*s == '\\' && q != '\'' && s[1])
			s++;
		else if (q != '\'' && (*s == '`' || (*s == '$' && s[1] == '('))) {
			if (!(s = subend(s)))
				return NULL;
		} else if (q) {
			if (*s == q)
				q = 0;
		} else if (*s == '\'' || *s == '"')
			q = *s;
		else if (*s == '(')
			depth++;
		else if (*s == ')' && !--depth)
			return s;
	}
	return NULL;
}

static void execute(char *);
static void report(int, int);

/* A forked child of the shell: not interactive, ^C kills it. */
static void child(void)
{
	if (interactive) {
		signal(SIGINT, SIG_DFL);
		signal(SIGQUIT, SIG_DFL);
	}
	interactive = leaving = 0;
}

/* Run s..e and add its output, without the last newlines, to the word. */
static int subst(char *s, char *e, int split, int q)
{
	char b[128], *t = text + tlen;
	int p[2], pid, st, i, n, nl = 0, r = 0, old = status, tick = *s == '`';

	if (pipe(p) < 0) {
		err("pipe", strerror(errno));
		return 0;
	}
	if ((pid = fork()) < 0) {
		err("fork", strerror(errno));
		close(p[0]);
		close(p[1]);
		return 0;
	}
	if (pid == 0) {
		child();
		noglob = 0;
		dup2(p[1], 1);
		close(p[0]);
		close(p[1]);
		for (s += tick ? 1 : 2; s < e && t < text + sizeof text - 2; s++) {
			if (tick && *s == '\\' && strchr("`\\$", s[1]))
				s++;
			*t++ = *s;
		}
		*t++ = 0;
		s = text + tlen;
		tlen = t - text;
		execute(s);
		exit(status);
	}
	close(p[1]);
	while ((n = read(p[0], b, sizeof b)) > 0 || (n < 0 && errno == EINTR))
		for (i = 0; i < n && !r; i++)
			if (b[i] == '\n')
				nl++;
			else if (b[i]) {
				for (; nl && !r; nl--)
					r = put('\n', split, q);
				if (!r)
					r = put(b[i], split, q);
			}
	close(p[0]);
	while ((i = wait(&st)) != pid)
		if (i < 0 && errno != EINTR)
			return r;
	report(pid, st);
	substat = status;
	status = old;
	return r;
}

static int assignment(const char *);

/* Split one command, up to ; & && || or the end, into tokens.  < > >> and |
 * are unquoted tokens.  Returns 0 at the end of the text, ';', '&', 'A' (&&),
 * 'O' (||), 'N' (newline, or ;; which is left) or -1. */
static int lex(char **sp)
{
	char op[3], *s = *sp, *v;
	int n, q, k, sep = 0, any, brace, sp1;

	ntok = pp = 0;
	substat = -1;
	for (;;) {
		while (*s == ' ' || *s == '\t')
			s++;
		if (*s == '#')
			while (*s && *s != '\n')
				s++;
		if (!*s)
			break;
		if (*s == '\n' || (*s == ';' && s[1] == ';')) {
			s += *s == '\n';
			sep = 'N';
			break;
		}
		if (*s == '$' || (*s == '"' && s[1] == '$')) {	/* all arguments */
			k = *s == '"';
			if ((s[k + 1] == '@' || (s[k + 1] == '*' && !k)) &&
			    (k ? s[3] == '"' : 1) && strchr(" \t\n|&;<>", s[2 + 2 * k])) {
				for (n = 0; n < npos; n++)
					if (addtok(pos[n], "", 1) < 0)
						goto big;
				s += 2 + 2 * k;
				continue;
			}
		}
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
		for (wn = q = any = 0; *s && *s != '\n' && (q || !strchr(" \t|&;<>", *s)); s++) {
			if (wn > (int)sizeof w - 8)
				goto big;
			if (q ? *s == q : *s == '\'' || *s == '"') {
				q = q ? 0 : *s, any |= 1;
				continue;
			}
			if (*s == '\\' && q != '\'' && s[1] && s[1] != '\n' &&
			    (!q || strchr("$`\"\\", s[1]))) {
				w[wn++] = *++s | 0200;
				continue;
			}
			if (q == '\'' || (*s != '$' && *s != '`')) {
				w[wn++] = q ? *s | 0200 : *s;
				continue;
			}
			w[wn] = 0;
			sp1 = !q && !noglob && !assignment(w);
			if (*s == '`' || s[1] == '(') {
				if (!(v = subend(s))) {
					q = 1;
					break;
				}
				any |= 2;
				if (subst(s, v, sp1, q) < 0)
					goto big;
				s = v;
			} else if (s[1] == '?')
				wn += utoa(w + wn, status), s++;
			else if (s[1] == '$')
				wn += utoa(w + wn, getpid()), s++;
			else if (s[1] == '#')
				wn += utoa(w + wn, npos), s++;
			else if (s[1] == '*' || s[1] == '@') {
				any |= 2;
				s++;
				for (k = 0; k < npos; k++)
					if ((k && put(' ', sp1, q) < 0) || puts_(pos[k], sp1, q) < 0)
						goto big;
			} else if (s[1] >= '0' && s[1] <= '9') {
				any |= 2;
				k = *++s - '0';
				if (k <= npos && puts_(k ? pos[k - 1] : name0, sp1, q) < 0)
					goto big;
			} else if ((k = namelen(s + 1 + (brace = s[1] == '{'))) &&
				   (!brace || s[k + 2] == '}')) {
				any |= 2;
				v = findvar(s + 1 + brace, k);
				s += k + 2 * brace;
				if (v && puts_(v + k + 2, sp1, q) < 0)
					goto big;
			} else
				w[wn++] = q ? *s | 0200 : *s;
		}
		if (q) {
			err("sh", "unmatched quote");
			return -1;
		}
		w[wn] = 0;
		if (!wn && any == 2)	/* empty and unquoted: nothing */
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

static int hasnul(const char *b, int n)	/* a null byte? */
{
	while (n--)
		if (!*b++)
			return 1;
	return 0;
}

static void run(char **av)
{
	char b[64];
	int n;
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
	if (errno == ENOEXEC && (e = open(path, O_RDONLY)) >= 0) {
		n = read(e, b, sizeof b);	/* never run a binary as a script */
		close(e);
		if (n > 0 && hasnul(b, n)) {
			err(av[0], "cannot execute binary file");
			_exit(126);
		}
		errno = ENOEXEC;
	}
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

static int bare;			/* redirections alone are enough */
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
	if (!n && !nasg && !bare) {
		err("sh", "syntax error");
		return -1;
	}
	return n;
}

static void source(int fd, int prompt);

/* read NAME...: one line of input; the last name takes the rest. */
static void readvars(char **av)
{
	char b[300], v[340], *p = b, *e;
	int i;
	status = fdgetline(0, b, sizeof b) < 0;
	if (status)
		b[0] = 0;
	for (i = 0; av[i]; i++) {
		while (*p == ' ' || *p == '\t')
			p++;
		for (e = p; *e && (!av[i + 1] ? 1 : *e != ' ' && *e != '\t'); e++)
			;
		if (*e)
			*e++ = 0;
		if (strlen(av[i]) > 30 || namelen(av[i]) != (int)strlen(av[i]) || !*av[i]) {
			err(av[i], "bad name");
			return;
		}
		strcat(strcat(strcpy(v, av[i]), "="), p);
		setvar(v, 1);
		p = e;
	}
}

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
	} else if (!strcmp(av[0], ":") || !strcmp(av[0], "true"))
		status = 0;
	else if (!strcmp(av[0], "false"))
		status = 1;
	else if (!strcmp(av[0], "break") || !strcmp(av[0], "continue")) {
		status = 0;
		leaving = av[1] ? atoi(av[1]) : 1;
		if (leaving < 1)
			leaving = 1;
		cont = *av[0] == 'c';
	} else if (!strcmp(av[0], "shift")) {
		status = !npos;
		if (npos)
			npos--, pos++;
	} else if (!strcmp(av[0], "read") && av[1])
		readvars(av + 1);
	else if (!strcmp(av[0], "unset")) {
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
	if (s == SIGINT && interactive)
		intr = 1;
	if (s && s != SIGINT && s != SIGPIPE)
		fdprintf(2, "%d: killed by signal %d\n", pid, s);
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
				status = substat > 0 ? substat : 0;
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
			leaving = 0;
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
			interactive = 0;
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
		fdprintf(2, "%d\n", pid);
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

/* ---- control flow ----
 * Text is interpreted in place.  list() and the functions below take the text
 * and return where they stopped; with run 0 they only check it.  Each command
 * is expanded when its turn comes: A=1; echo $A */

static int bad;				/* 1 syntax error, 2 more lines needed */

static const char *const kw[] = { "then", "elif", "else", "fi", "do", "done", "esac",
	"if", "while", "until", "for", "case" };
enum { THEN, ELIF, ELSE, FI, DO, DONE, ESAC, IF, WHILE, UNTIL, FOR, CASE, NONE };

static char *blanks(char *s, int lines)
{
	for (;; s++)
		if (*s == '#')
			while (s[1] && s[1] != '\n')
				s++;
		else if (*s != ' ' && *s != '\t' && !(lines && *s == '\n'))
			return s;
}
static int keyword(const char *s)
{
	int i, n;
	for (i = 0; i < NONE; i++) {
		n = strlen(kw[i]);
		if (!strncmp(s, kw[i], n) && strchr(" \t\n;&|<>", s[n]))
			break;
	}
	return i;
}
static char *fail(char *s, int why)
{
	if (!bad)
		bad = why;
	return s + strlen(s);
}
static char *expect(char *s, int k)
{
	if (bad)
		return s;
	if (!*s)
		return fail(s, 2);
	return keyword(s) == k ? s + strlen(kw[k]) : fail(s, 1);
}

static char *cmdend;			/* where skipcmd found the separator */

/* Step over one command, up to a separator as lex returns it or '|', without
 * running it.  words: something came before. */
static char *skipcmd(char *s, int *sep, int words)
{
	int q = 0, start = 1;
	for (*sep = 0; *s; s++) {
		cmdend = s;
		if (*s == '\n' && !q) {
			*sep = 'N';
			return s + 1;
		}
		if (*s == '\n')
			break;
		if (q != '\'' && (*s == '`' || (*s == '$' && s[1] == '('))) {
			if (!(s = subend(s))) {
				q = 1;
				break;
			}
			words = 1;
			start = 0;
			continue;
		}
		if (q) {
			if (*s == q)
				q = 0;
			else if (*s == '\\' && q == '"' && s[1] && s[1] != '\n')
				s++;
			continue;
		}
		if (*s == '#' && start) {
			while (s[1] && s[1] != '\n')
				s++;
			continue;
		}
		if (*s == ';' || *s == '&' || *s == '|') {
			if (!words)
				return fail(s, 1);
			if (*s == ';' && s[1] == ';') {
				*sep = 'N';
				return s;
			}
			*sep = *s;
			if (s[1] == *s) {
				*sep = *s == '&' ? 'A' : 'O';
				s++;
			}
			return s + 1;
		}
		start = *s == ' ' || *s == '\t';
		words |= !start;
		if (*s == '\'' || *s == '"')
			q = *s;
		else if (*s == '\\' && s[1] && s[1] != '\n')
			s++;
	}
	if (q) {
		err("sh", "unmatched quote");
		return fail(s ? s : "", 3);
	}
	cmdend = s;
	if (!words)
		return fail(s, 1);
	return s;
}

static char *list(char *s, int run);

static char *doif(char *s, int run)
{
	int done = 0, k, st = 0;
	for (;;) {
		s = expect(list(s, run && !done), THEN);
		k = run && !done && !status;
		s = list(s, k);
		if (k)
			st = status;
		done |= k;
		if (bad || (k = keyword(s)) != ELIF)
			break;
		s += 4;
	}
	if (!bad && k == ELSE) {
		s = list(s + 4, run && !done);
		if (run && !done)
			st = status;
	}
	if (run && !leaving)
		status = st;
	return expect(s, FI);
}

/* After a loop body: 1 if the loop must end. */
static int leave(void)
{
	if (intr)
		return 1;
	if (!leaving)
		return 0;
	if (--leaving)
		return 1;		/* for an outer loop */
	return !cont;
}

static char *dowhile(char *s, int run, int until)
{
	char *top = s;
	int ok, st = 0;
	do {
		s = expect(list(top, run), DO);
		ok = run && !bad && !leaving && !intr && !status == !until;
		s = expect(list(s, ok), DONE);
		if (ok)
			st = status;
	} while (ok && !bad && !leave());
	if (run && !intr)
		status = st;
	return s;
}

static char *dofor(char *s, int run)
{
	char *top, *name = s = blanks(s, 0), v[300];
	int n = namelen(s), sep, i, c = 0, old = tlen, p;

	if (!n || n > 30)
		return fail(s, *s ? 1 : 2);
	s = blanks(s + n, 0);
	if (!strncmp(s, "in", 2) && strchr(" \t\n;", s[2])) {
		s += 2;
		if (run) {		/* keep the words: lex reuses its pool */
			if ((sep = lex(&s)) < 0)
				return fail(s, 3);
			for (i = 0; i < ntok; i++) {
				if (!quoted[i])
					return fail(s, 1);
				if (tlen + strlen(tok[i]) + 1 > sizeof text) {
					err("sh", "for: list too long");
					return fail(s, 3);
				}
				strcpy(text + tlen, tok[i]);
				tlen += strlen(tok[i]) + 1;
				c++;
			}
		} else {
			s = skipcmd(s, &sep, 1);
		}
		if (!bad && sep != ';' && sep != 'N')
			return fail(s, sep ? 1 : 2);
	} else {
		if (*s == ';')
			s++;
		if (run)
			for (i = 0; i < npos; i++) {
				if (tlen + strlen(pos[i]) + 1 > sizeof text) {
					err("sh", "for: list too long");
					return fail(s, 3);
				}
				strcpy(text + tlen, pos[i]);
				tlen += strlen(pos[i]) + 1;
				c++;
			}
	}
	top = s = expect(blanks(s, 1), DO);
	if (run)
		status = 0;
	for (i = 0, p = old; i < c && !bad; i++, p += strlen(text + p) + 1) {
		if (strlen(text + p) + n + 2 > sizeof v) {
			err("sh", "for: word too long");
			break;
		}
		memcpy(v, name, n);
		v[n] = '=';
		strcpy(v + n + 1, text + p);
		setvar(v, 1);
		s = list(top, 1);
		if (leave())
			break;
	}
	tlen = old;
	return expect(list(top, 0), DONE);
}

/* End of one word: quotes and substitutions are stepped over. */
static char *wordend(char *s, const char *stop)
{
	int q = 0;
	for (; *s && *s != '\n' && (q || !strchr(stop, *s)); s++)
		if (q != '\'' && (*s == '`' || (*s == '$' && s[1] == '('))) {
			if (!(s = subend(s)))
				return NULL;
		} else if (q ? *s == q : *s == '\'' || *s == '"')
			q = q ? 0 : *s;
		else if (*s == '\\' && q != '\'' && s[1])
			s++;
	return q ? NULL : s;
}

/* Expand s..e to one word, kept in text.  Quoted characters stay marked. */
static char *expand(char *s, char *e)
{
	char *t = text + tlen, *p = t;
	int r;
	if (e - s + 2 > (int)sizeof text - tlen)
		return NULL;
	memcpy(t, s, e - s);
	t[e - s] = 0;
	tlen += e - s + 1;
	noglob = 1;
	r = lex(&p);
	noglob = 0;
	tlen = t - text;
	if (r < 0 || (ntok && strlen(tok[0]) + 2 > sizeof text - tlen))
		return NULL;
	strcpy(t, ntok ? tok[0] : "");
	tlen += strlen(t) + 1;
	return t;
}

static char *docase(char *s, int run)
{
	char *e, *word = NULL, *p;
	int old = tlen, done = 0, hit, mark;

	s = blanks(s, 0);
	if (!(e = wordend(s, " \t;&|<>")) || e == s)
		return fail(s, 1);
	if (run) {
		if (!(word = expand(s, e)))
			return fail(s, 3);
		for (p = word; *p; p++)
			*p &= 0177;
		status = 0;
	}
	s = blanks(e, 1);
	if (!*s)
		return fail(s, 2);
	if (strncmp(s, "in", 2) || !strchr(" \t\n", s[2]))
		return fail(s, 1);
	s += 2;
	while (!bad) {
		s = blanks(s, 1);
		if (!*s)
			return fail(s, 2);
		if (keyword(s) == ESAC)
			break;
		if (*s == '(')
			s++;
		for (hit = 0;; s++) {		/* pattern | pattern ) */
			s = blanks(s, 0);
			if (!(e = wordend(s, " \t;&|<>()")) || e == s)
				return fail(s, 1);
			if (run && !done && !hit) {
				mark = tlen;
				if (!(p = expand(s, e)))
					return fail(s, 3);
				hit = match(p, word);
				tlen = mark;
			}
			s = blanks(e, 0);
			if (*s != '|')
				break;
		}
		if (*s++ != ')')
			return fail(s - 1, 1);
		s = list(s, run && hit);
		done |= hit;
		if (!bad && s[0] == ';' && s[1] == ';')
			s += 2;
		else
			break;
	}
	tlen = old;
	return expect(s, ESAC);
}

static char *compound(char *s, int k, int run)
{
	s += strlen(kw[k]);
	return k == IF ? doif(s, run) : k == FOR ? dofor(s, run) :
	       k == CASE ? docase(s, run) : dowhile(s, run, k == UNTIL);
}

/* Step over a pipeline.  *cx: 0 only simple commands; 1 one compound command
 * alone; 2 a compound command with pipes or redirections. */
static char *skippipe(char *s, int *sep, int *cx)
{
	int k, stages = 0, comp = 0, redir = 0;
	for (;;) {
		s = blanks(s, 0);
		k = keyword(s);
		if (k < IF)
			return fail(s, 1);
		if (k != NONE) {
			comp = 1;
			s = blanks(compound(s, k, 0), 0);
			if (bad)
				return s;
			if (*s == '<' || *s == '>')
				redir = 1;
			else if (*s && !strchr("\n;&|", *s))
				return fail(s, 1);
		}
		s = skipcmd(s, sep, k != NONE);
		stages++;
		if (bad || *sep != '|')
			break;
	}
	*cx = !comp ? 0 : stages > 1 || redir ? 2 : 1;
	return s;
}

/* Run a pipeline with compound commands in it, each stage in a child. */
static void bigpipe(char *s, int bg)
{
	char *av[MAXARG + 1], *e, *end;
	int k, sep, in = -1, p[2], pid, st, i, fd;

	do {
		s = blanks(s, 0);
		k = keyword(s);
		e = k == NONE ? s : compound(s, k, 0);
		i = skipcmd(e, &sep, 1) - s;
		end = cmdend;
		if (sep == '|' && pipe(p) < 0) {
			err("pipe", strerror(errno));
			pid = -1;
			break;
		}
		if ((pid = fork()) < 0) {
			err("fork", strerror(errno));
			if (sep == '|')
				close(p[0]), close(p[1]);
			break;
		}
		if (pid == 0) {
			child();
			if (bg) {
				signal(SIGINT, SIG_IGN);
				signal(SIGQUIT, SIG_IGN);
				if (in < 0 && (fd = open("/dev/null", O_RDONLY)) >= 0)
					dup2(fd, 0), close(fd);
			}
			if (in >= 0)
				dup2(in, 0), close(in);
			if (sep == '|')
				dup2(p[1], 1), close(p[0]), close(p[1]);
			*end = 0;
			if (k == NONE)
				execute(s);
			else {
				if (lex(&e) < 0)
					_exit(1);
				bare = 1;
				i = simple(0, ntok, av, 1);
				bare = 0;
				if (i || nasg) {
					if (i >= 0)
						err("sh", "syntax error");
					_exit(1);
				}
				compound(s, k, 1);
			}
			exit(status);
		}
		if (in >= 0)
			close(in);
		in = -1;
		if (sep == '|') {
			in = p[0];
			close(p[1]);
		}
		s += i;
	} while (sep == '|');
	if (in >= 0)
		close(in);
	if (pid <= 0)
		return;
	if (bg) {
		fdprintf(2, "%d\n", pid);
		status = 0;
		return;
	}
	while ((i = wait(&st)) != pid)
		if (i < 0 && errno != EINTR)
			return;
	if (interactive)
		stty(0, ttyflags);
	report(pid, st);
}

/* Commands up to a closing keyword, ;; or the end. */
static char *list(char *s, int run)
{
	char *e;
	int sep, skip = 0, k, cx = 0;

	for (;;) {
		s = blanks(s, 1);
		if (bad || !*s || (k = keyword(s)) < IF || (*s == ';' && s[1] == ';'))
			return s;
		if (leaving || intr)
			run = 0;
		e = skippipe(s, &sep, &cx);
		if (bad)
			return e;
		if (run && !skip) {
			if (cx == 2 || (cx && sep == '&'))
				bigpipe(s, sep == '&');
			else if (cx)
				compound(s, k, 1);
			else {
				if ((sep = lex(&s)) < 0)
					return fail(s, 3);
				if (ntok)
					pipeline(0, ntok, sep == '&');
				else
					status = substat > 0 ? substat : 0;
			}
			if (bad)
				return e;
		}
		s = e;
		if (sep == 'A')
			skip = status != 0;
		else if (sep == 'O')
			skip = status == 0;
		else
			skip = 0;
	}
}

/* Check text without running it: 0, or a value of bad. */
static int check(char *s)
{
	bad = 0;
	s = list(s, 0);
	if (!bad && *s)
		bad = 1;		/* a closing keyword on its own */
	return bad;
}

static void execute(char *s)
{
	if (check(s)) {
		if (bad < 3)
			err("sh", bad == 2 ? "unexpected end" : "syntax error");
		status = 1;
		return;
	}
	list(s, 1);
	if (bad == 1)
		err("sh", "syntax error");
	if (bad)
		status = 1;
	bad = leaving = 0;
}

/* ---- line editing at an interactive prompt ----
 * The terminal is raw while a line is typed: Backspace/Delete, ^U, ^K, left
 * and right (also ^B, ^F), Home/End (also ^A, ^E), up and down for history
 * (also ^P, ^N), Tab to complete a command or file name, ^C to start
 * again, ^D at the start of an empty line for end of file.  Only backspace is used to move left, so any terminal will do. */

#define NHIST 16
#define HLEN 128
static char hist[NHIST][HLEN];	/* the last lines typed, oldest overwritten */
static int nhist;

static void out(const char *p, int n) { if (n > 0) write(2, p, n); }
static void left(int n) { while (n-- > 0) write(2, "\b", 1); }

/* Replace what is shown from the cursor on: b[at..len), where old chars
 * were there before; leave the cursor at at. */
static void redraw(const char *b, int at, int len, int old)
{
	int i;
	out(b + at, len - at);
	for (i = len; i < old; i++)
		write(2, " ", 1);
	left((old > len ? old : len) - at);
}

/* Put n characters in at the cursor and show them. */
static void insert(char *b, int *len, int *at, int max, const char *t, int n)
{
	if (*len + n > max - 1)
		n = max - 1 - *len;
	if (n <= 0)
		return;
	memmove(b + *at + n, b + *at, *len - *at);
	memcpy(b + *at, t, n);
	*len += n;
	out(b + *at, *len - *at);
	*at += n;
	left(*len - *at);
}

/* ---- Tab: complete the word before the cursor ---- */

#define NCAND 64
static char cand[NCAND][DIRSIZ + 1];
static int ncand;

static void addcand(const char *name, int n)
{
	int i;
	for (i = 0; i < ncand; i++)
		if (!strcmp(cand[i], name))
			return;
	if (ncand < NCAND) {
		strncpy(cand[ncand], name, DIRSIZ);
		cand[ncand++][DIRSIZ] = 0;
	}
	(void)n;
}

/* Names in directory d starting with the n characters of w. */
static void fromdir(const char *d, const char *w, int n)
{
	struct dirent de;
	char name[DIRSIZ + 1];
	int fd = open(*d ? d : ".", O_RDONLY);
	if (fd < 0)
		return;
	while (read(fd, &de, sizeof de) == sizeof de) {
		if (!de.d_ino)
			continue;
		memcpy(name, de.d_name, DIRSIZ);
		name[DIRSIZ] = 0;
		if ((name[0] == '.' && (!n || w[0] != '.')) || !strcmp(name, ".") || !strcmp(name, ".."))
			continue;
		if (!strncmp(name, w, n))
			addcand(name, n);
	}
	close(fd);
}

static int isdir(const char *dir, int dn, const char *name)
{
	char p[128];
	struct stat st;
	if (dn + strlen(name) + 2 > sizeof p)
		return 0;
	memcpy(p, dir, dn);
	strcpy(p + dn, name);
	return stat(*p ? p : ".", &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR;
}

/* Complete b[ws..at).  The first word of a command is a program from PATH
 * or a builtin; any other, or one with a /, a file.  One match is filled
 * in whole; several, as far as they agree, or listed if that is no further. */
__attribute__((noinline)) static void complete(const char *pr, char *b, int *len, int *at, int max)
{
	static const char *const bi[] = { "break", "cd", "continue", "exec", "exit",
		"export", "false", "read", "set", "shift", "true", "umask", "unset", "wait", 0 };
	char dir[128];
	const char *w, *d, *p;
	int ws = *at, i, k, n, dn = 0, cmd, col;

	while (ws > 0 && !strchr(" \t;|&()<>`'\"", b[ws - 1]))
		ws--;
	for (i = ws; i > 0 && b[i - 1] == ' '; i--)
		;
	cmd = i == 0 || strchr(";|&(`", b[i - 1]);
	w = b + ws;
	n = *at - ws;
	ncand = 0;
	for (i = n; i > 0 && w[i - 1] != '/'; i--)
		;
	if (i) {			/* a directory part: w[0..i) */
		if (i >= (int)sizeof dir)
			return;
		memcpy(dir, w, i);
		dir[dn = i] = 0;
		fromdir(dir, w + i, n - i);
		w += i;
		n -= i;
		cmd = 0;
	} else if (cmd) {
		for (k = 0; bi[k]; k++)
			if (!strncmp(bi[k], w, n))
				addcand(bi[k], n);
		d = findvar("PATH", 4);
		d = d ? d + 6 : "/bin";
		for (;;) {
			for (p = d; *d && *d != ':'; d++)
				;
			if (d - p < (int)sizeof dir) {
				memcpy(dir, p, d - p);
				dir[d - p] = 0;
				fromdir(dir, w, n);
			}
			if (!*d++)
				break;
		}
	} else
		fromdir("", w, n);
	dir[dn] = 0;
	if (!ncand) {
		write(2, "\a", 1);
		return;
	}
	for (k = strlen(cand[0]); ; k--) {	/* how far they all agree */
		for (i = 1; i < ncand && !strncmp(cand[i], cand[0], k); i++)
			;
		if (i == ncand)
			break;
	}
	if (k > n) {
		insert(b, len, at, max, cand[0] + n, k - n);
		if (ncand > 1)
			return;
	}
	if (ncand == 1) {
		insert(b, len, at, max, !cmd && isdir(dir, dn, cand[0]) ? "/" : " ", 1);
		return;
	}
	if (k > n)
		return;
	for (i = 1; i < ncand; i++)	/* in order: insertion sort */
		for (k = i; k > 0 && strcmp(cand[k - 1], cand[k]) > 0; k--) {
			memcpy(dir, cand[k], DIRSIZ + 1);
			memcpy(cand[k], cand[k - 1], DIRSIZ + 1);
			memcpy(cand[k - 1], dir, DIRSIZ + 1);
		}
	for (i = col = 0; i < ncand; i++)	/* list them in columns, as ls does */
		if ((k = strlen(cand[i])) > col)
			col = k;
	col += 2;
	n = 78 / col ? 78 / col : 1;		/* columns */
	n = (ncand + n - 1) / n;		/* rows */
	for (i = 0; i < n; i++) {
		out("\r\n", 2);
		for (k = i; k < ncand; k += n) {
			out(cand[k], strlen(cand[k]));
			if (k + n < ncand)
				out("                ", col - strlen(cand[k]));
		}
	}
	out("\r\n", 2);
	out(pr, strlen(pr));
	out(b, *len);
	left(*len - *at);
}

/* The next key, or -1.  Not inlined: gcc (LRA) for the PDP-11 has put a
 * byte whose address is taken in a stack word it also spills to. */
__attribute__((noinline)) static int key(int fd)
{
	unsigned char c;
	return read(fd, &c, 1) == 1 ? c : -1;
}

static int edline(int fd, const char *pr, char *b, int max)
{
	int f = gtty(fd), len = 0, at = 0, h = nhist, n, old, c, e0, e1;
	char keep[HLEN];		/* the unfinished line, while in history */

	keep[0] = 0;
	stty(fd, (f & ~(T_ECHO | T_CRMOD)) | T_RAW);
	for (;;) {
		if ((c = key(fd)) < 0) {
			len = -1;
			break;
		}
		if (c == 033) {		/* ESC [ x, ESC O x, ESC [ n ~ */
			if ((e0 = key(fd)) < 0 || (e0 != '[' && e0 != 'O') || (e1 = key(fd)) < 0)
				continue;
			c = e1;
			if (c >= '0' && c <= '9') {
				while ((e0 = key(fd)) >= 0 && e0 != '~')
					;
				c = c == '3' ? 4 : c == '1' || c == '7' ? 1 : c == '4' || c == '8' ? 5 : 0;
			} else
				c = c == 'A' ? 020 : c == 'B' ? 016 : c == 'C' ? 6 : c == 'D' ? 2 :
				    c == 'H' ? 1 : c == 'F' ? 5 : 0;
			if (c == 4 && at < len) {	/* Delete: the character here */
				memmove(b + at, b + at + 1, len - at - 1);
				len--;
				redraw(b, at, len, len + 1);
				continue;
			}
			if (c == 4)
				continue;
		}
		switch (c) {
		case '\r':
		case '\n':
			goto done;
		case 3:			/* ^C */
			out(b + at, len - at);
			out("^C", 2);
			len = 0;
			intr = 1;
			goto done;
		case 4:			/* ^D */
			if (len == 0) {
				len = -1;
				goto done;
			}
			continue;
		case '\b':
		case 0177:
			if (!at)
				continue;
			memmove(b + at - 1, b + at, len - at);
			left(1);
			at--;
			len--;
			redraw(b, at, len, len + 1);
			continue;
		case 025:		/* ^U: all before the cursor */
			left(at);
			memmove(b, b + at, len - at);
			old = len;
			len -= at;
			redraw(b, at = 0, len, old);
			continue;
		case 013:		/* ^K: all after it */
			redraw(b, at, at, len);
			len = at;
			continue;
		case 1:			/* ^A, Home */
			left(at);
			at = 0;
			continue;
		case 5:			/* ^E, End */
			out(b + at, len - at);
			at = len;
			continue;
		case 2:			/* ^B, left */
			if (at)
				left(1), at--;
			continue;
		case 6:			/* ^F, right */
			if (at < len)
				out(b + at++, 1);
			continue;
		case 020:		/* ^P, up: an older line */
		case 016:		/* ^N, down: a newer one */
			n = c == 020 ? h - 1 : h + 1;
			if (n < 0 || n < nhist - NHIST || n > nhist)
				continue;
			if (h == nhist) {	/* leaving the line being typed */
				n = len < HLEN - 1 ? len : HLEN - 1;
				memcpy(keep, b, n);
				keep[n] = 0;
			}
			h = c == 020 ? h - 1 : h + 1;
			left(at);
			old = len;
			strcpy(b, h == nhist ? keep : hist[h % NHIST]);
			len = at = strlen(b);
			redraw(b, 0, len, old);
			out(b, len);
			continue;
		case '\t':
			complete(pr, b, &len, &at, max);
			continue;
		case 014:		/* ^L: show the line again */
			out("\r\n", 2);
			out(b, len);
			left(len - at);
			continue;
		}
		if (c < ' ')
			continue;
		{
			static char ch;		/* not on the stack: see key() */
			ch = c;
			insert(b, &len, &at, max, &ch, 1);
		}
	}
done:
	out("\r\n", 2);
	stty(fd, f);
	if (len >= 0) {
		b[len] = 0;
		if (len && len < HLEN && !intr && (!nhist || strcmp(b, hist[(nhist - 1) % NHIST])))
			strcpy(hist[nhist++ % NHIST], b);
	}
	return len;
}

static void source(int fd, int prompt)
{
	int old = tlen, n, more = 0;
	char *s = text + old;
	const char *pr;

	for (;;) {
		pr = more ? "> " : geteuid() ? "$ " : "# ";
		if (prompt)
			fdprintf(2, "%s", pr);
		n = sizeof text - tlen;
		if (n < 514) {
			err("sh", "too much text in one construct");
			break;
		}
		n = prompt && gtty(fd) >= 0 ? edline(fd, pr, text + tlen, 512) : fdgetline(fd, text + tlen, 512);
		if (prompt && intr) {		/* ^C: start again */
			intr = 0;
			tlen = old;
			more = 0;
			continue;
		}
		if (n < 0) {
			if (more)
				err("sh", "unexpected end");
			break;
		}
		tlen += n;
		text[tlen++] = '\n';
		text[tlen] = 0;
		if ((more = check(s) == 2))
			continue;
		tlen++;
		execute(s);
		tlen = old;
		if (prompt)
			intr = 0;
		else if (intr)
			break;
	}
	tlen = old;
}

static void onintr(int sig)
{
	(void)sig;
	intr = 1;
}

int main(int argc, char **argv)
{
	int fd = 0;
	char **e, *v, path[60];

	for (e = environ; *e; e++)
		if (assignment(*e))
			setvar(*e, 2);
	if (argc > 2 && !strcmp(argv[1], "-c")) {
		name0 = argc > 3 ? argv[3] : "sh";
		if (argc > 4)
			pos = argv + 4, npos = argc - 4;
		execute(argv[2]);
		return status;
	}
	if (argc > 1) {
		if ((fd = open(argv[1], O_RDONLY)) < 0) {
			perror(argv[1]);
			return 1;
		}
		name0 = argv[1];
		pos = argv + 2;
		npos = argc - 2;
		dup2(fd, 15);		/* out of the way of children */
		close(fd);
		fd = 15;
	} else if ((ttyflags = gtty(0)) >= 0) {
		interactive = 1;
		signal(SIGINT, onintr);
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
		fdprintf(2, "logout\n");
	return status;
}
