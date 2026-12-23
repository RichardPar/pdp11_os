/* basic [-s] [file]: BASIC in the style of DEC's BASIC-PLUS.  With a file, run
 * it and leave; without, take commands at "Ready".  -s: do the arithmetic in
 * software even on a machine with an FP11. */
#include "../lib/basic/basic.h"

#define MAXTEXT 256

/* the lines grow with the program, as far as memory goes */
struct line *prog;
static int linecap;
int nlines;
jmp_buf failed;
static const char *message;
static int dirty = 1;
static int ready = 1;	/* print "Ready" before the next line */		/* the code is not the program's */
static char progname[32] = "NONAME.bas";

void fail(int code, const char *msg)
{
	errcode = code;
	message = msg;
	longjmp(failed, 1);
	__builtin_unreachable();
}

void numfail(const char *msg)
{
	fail(!strcmp(msg, "Division by 0") ? 61 : 52, msg);
}

void *alloc(unsigned n)
{
	void *p = malloc(n);
	if (!p)
		fail(11, "Maximum memory exceeded");
	return p;
}

static void report(void)
{
	if (column)
		putchar('\n'), column = 0;
	if (errcode == 28)
		printf("Stop");
	else
		printf("?%s", message);
	if (errline)
		printf(" at line %u", errline);
	putchar('\n');
}

static void onint(int sig)
{
	interrupted = 1;
	signal(sig, onint);
}

/* ---- the program ---- */
static void clear(void)
{
	int i;
	for (i = 0; i < nlines; i++)
		free(prog[i].text);
	nlines = 0;
	dirty = 1;
}

static int find(unsigned num)	/* its index, or where it would go */
{
	int lo = 0, hi = nlines;
	while (lo < hi) {
		int mid = (lo + hi) / 2;
		if (prog[mid].num < num)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

static void delete(int i, int n)
{
	int k;
	for (k = 0; k < n; k++)
		free(prog[i + k].text);
	memmove(&prog[i], &prog[i + n], (nlines - i - n) * sizeof *prog);
	nlines -= n;
	dirty = 1;
}

/* "100 PRINT": store it, or with nothing after the number delete it */
static void enter(const char *s)
{
	char *end, *text;
	unsigned long num = strtoul(s, &end, 10);
	int i;

	if (!num || num > 32767)
		fail(8, "Illegal line number");
	while (*end == ' ' || *end == '\t')
		end++;
	i = find(num);
	if (i < nlines && prog[i].num == num)
		delete(i, 1);
	if (!*end)
		return;
	text = strdup(end);
	if (!text)
		fail(11, "Maximum memory exceeded");
	if (nlines == linecap) {
		struct line *p = realloc(prog, (linecap + 64) * sizeof *prog);
		if (!p) {
			free(text);
			fail(11, "Maximum memory exceeded");
		}
		prog = p;
		linecap += 64;
	}
	memmove(&prog[i + 1], &prog[i], (nlines - i) * sizeof *prog);
	prog[i].num = num;
	prog[i].text = text;
	nlines++;
	dirty = 1;
}

static int readline(FILE *f, char *b)
{
	int n;
	if (!fgets(b, MAXTEXT, f))
		return 0;
	n = strlen(b);
	if (n && b[n - 1] == '\n')
		b[--n] = 0;
	else if (n == MAXTEXT - 1)
		fail(2, "Line too long");
	return 1;
}

/* A line ending in & goes on in the next one, which has no number */
static void joinlines(FILE *f, char *b)
{
	char c[MAXTEXT], *p;
	int n;
	for (;;) {
		n = strlen(b);
		while (n && (b[n - 1] == ' ' || b[n - 1] == '\t'))
			b[--n] = 0;
		if (!n || b[n - 1] != '&' || !readline(f, c))
			return;
		b[n - 1] = 0;
		for (p = c; *p == ' ' || *p == '\t'; p++)
			;
		if (n + strlen(p) >= MAXTEXT)
			fail(2, "Line too long");
		strcat(b, p);
	}
}

static void setname(const char *name)
{
	const char *base = strrchr(name, '/');
	snprintf(progname, sizeof progname, "%s%s", name,
		 strchr(base ? base : name, '.') ? "" : ".bas");
}

static void load(const char *name)
{
	char b[MAXTEXT];
	FILE *f = fopen(name, "r");

	if (!f) {
		setname(name);
		f = fopen(progname, "r");
	} else
		setname(name);
	if (!f)
		fail(5, "Can't find file or account");
	clear();
	while (readline(f, b)) {
		joinlines(f, b);
		if (isdigit(b[0]))
			enter(b);
		else if (b[0] && b[0] != '#') {
			fclose(f);
			fail(1, "A line without a number");
		}
	}
	fclose(f);
}

static void save(const char *name, int replace)
{
	FILE *f;
	int i;

	if (*name)
		setname(name);
	if (!replace && !access(progname, F_OK))
		fail(16, "File exists: use REPLACE");
	if (!(f = fopen(progname, "w")))
		fail(10, "Protection violation");
	for (i = 0; i < nlines; i++)
		fprintf(f, "%u %s\n", prog[i].num, prog[i].text);
	if (fclose(f) < 0)
		fail(12, "Device hung or write locked");
}

/* "10", "10-50", "-50", "10-" */
static void range(const char *s, int *from, int *to)
{
	char *e;
	unsigned lo = 0, hi = 32767;
	if (isdigit(*s)) {
		lo = hi = strtoul(s, &e, 10);
		s = e;
	}
	while (*s == ' ')
		s++;
	if (*s == '-' || *s == ',') {
		s++;
		while (*s == ' ')
			s++;
		hi = isdigit(*s) ? strtoul(s, &e, 10) : 32767;
	}
	*from = find(lo);
	*to = find(hi + 1);
}

static void build(void)
{
	if (!dirty)
		return;
	run_reset();
	compile_program();
	dirty = 0;
}

static void run(void)
{
	dirty = 1;		/* RUN starts afresh */
	build();
	run_from(1);
}

/* is the line this command?  sets *arg to what follows */
static int command(const char *s, const char *name, const char **arg)
{
	size_t n = strlen(name);
	if (strncasecmp(s, name, n) || isalnum(s[n]) || s[n] == '=' || s[n] == '$' || s[n] == '%')
		return 0;
	s += n;
	while (*s == ' ' || *s == '\t')
		s++;
	*arg = s;
	return 1;
}

/* returns 0 for a line that wants no "Ready" after it */
static int obey(const char *s)
{
	const char *arg;
	int i, from, to;

	while (*s == ' ' || *s == '\t')
		s++;
	if (!*s)
		return 0;
	if (isdigit(*s)) {
		enter(s);
		return 0;
	}
	errline = 0;
	if (command(s, "RUN", &arg) || command(s, "RUNNH", &arg)) {
		if (*arg)
			load(arg);
		run();
	} else if (command(s, "LIST", &arg) || command(s, "LISTNH", &arg)) {
		range(arg, &from, &to);
		for (i = from; i < to; i++)
			printf("%u %s\n", prog[i].num, prog[i].text);
	} else if (command(s, "DELETE", &arg)) {
		if (!*arg)
			fail(1, "Syntax error");
		range(arg, &from, &to);
		delete(from, to - from);
	} else if (command(s, "NEW", &arg) || command(s, "SCRATCH", &arg)) {
		clear();
		setname(*arg ? arg : "NONAME");
	} else if (command(s, "OLD", &arg))
		load(arg);
	else if (command(s, "SAVE", &arg))
		save(arg, 0);
	else if (command(s, "REPLACE", &arg))
		save(arg, 1);
	else if (command(s, "CONT", &arg)) {
		if (dirty || !can_continue())
			fail(104, "Can't continue");
		run_continue();
	} else if (command(s, "BYE", &arg)) {
		run_reset();
		exit(0);
	} else {
		build();	/* so that it can use the program's variables and lines */
		run_immediate(compile_immediate(s));
	}
	return 1;
}

int main(int argc, char **argv)
{
	struct machinfo m;
	char b[MAXTEXT];
	static const char *file;
	int interactive;

	usefpu = machinfo(&m) == 0 && m.fpu;
	if (argc > 1 && !strcmp(argv[1], "-s")) {
		usefpu = 0;
		argc--, argv++;
	}
	if (argc > 2) {
		fprintf(stderr, "usage: basic [-s] [file]\n");
		return 2;
	}
	signal(SIGINT, onint);
	if (argc == 2) {
		file = argv[1];
		if (setjmp(failed)) {
			report();
			fflush(stdout);
			return 1;
		}
		load(file);
		run();
		run_reset();
		return 0;
	}
	interactive = isatty(0);
	if (setjmp(failed)) {
		report();
		ready = 1;
	}
	for (;;) {
		if (ready && interactive)
			printf("\nReady\n\n");
		fflush(stdout);
		interrupted = 0;
		if (!fgets(b, sizeof b, stdin)) {
			if (interrupted) {	/* ^C at the prompt */
				clearerr(stdin);
				putchar('\n');
				ready = 1;
				continue;
			}
			break;
		}
		b[strcspn(b, "\n")] = 0;
		column = 0;
		ready = 0;		/* an error sets it */
		ready = obey(b);
		if (column)
			putchar('\n'), column = 0;
	}
	run_reset();
	return 0;
}
