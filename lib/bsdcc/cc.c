/* cc: compile and link C on pdp11_os.
 *
 *	cc [-c] [-S] [-E] [-O] [-v] [-o out] [-Dname[=v]] [-Uname] [-Idir] file ...
 *
 * file.c goes through cpp, c0, c1 and as; file.s through as; file.o and
 * file.a to ld.  -O puts c2, the optimiser, between c1 and as.  A program of
 * more than 64 KB of code is divided into overlays by ld (-A), by object file,
 * unless -Z and -Y say where they go. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#define MAXARG 250	/* files and options: a program of many files */

static char *cppflags[MAXARG], *objs[MAXARG], *made[MAXARG];
static int ncppflags, nobjs, nmade, verbose;
static char tmp[5][24];		/* .i, c0's two files, .s, c1's before c2 */

static void clean(void)
{
	int i;

	for (i = 0; i < 5; i++)
		unlink(tmp[i]);
}

static void fail(const char *s, const char *a)
{
	if (s)
		fprintf(stderr, "cc: %s%s%s\n", s, a ? ": " : "", a ? a : "");
	clean();
	exit(1);
}

static void add(char **v, int *n, char *s)
{
	if (*n >= MAXARG)
		fail("too many arguments", 0);
	v[(*n)++] = s;
}

static void run(const char *path, char **argv)
{
	int pid, status, w, i;

	if (verbose) {
		fprintf(stderr, "%s", path);
		for (i = 1; argv[i]; i++)
			fprintf(stderr, " %s", argv[i]);
		fputc('\n', stderr);
	}
	if ((pid = fork()) < 0)
		fail("cannot fork", 0);
	if (!pid) {
		execv(path, argv);
		perror(path);
		_exit(127);
	}
	while ((w = wait(&status)) != pid)
		if (w < 0)
			fail("wait failed", 0);
	if (WIFSIGNALED(status))
		fail("a pass was killed", path);
	if (status)
		fail(0, 0);		/* it has said why */
}

/* name.c -> name.x, without any directories */
static char *other(const char *name, int x)
{
	const char *s = strrchr(name, '/');
	char *r;

	s = s ? s + 1 : name;
	if (!(r = malloc(strlen(s) + 1)))
		fail("out of memory", 0);
	strcpy(r, s);
	r[strlen(r) - 1] = x;
	return r;
}

int main(int argc, char **argv)
{
	static char *a[MAXARG + 10];
	char *out = 0;
	int cflag = 0, Sflag = 0, Eflag = 0, Oflag = 0, nsrc = 0, i, j, n, explicit = 0;

	for (i = 0; i < 5; i++)
		sprintf(tmp[i], "/tmp/cc%d.%c", getpid(), "i12so"[i]);
	for (i = 1; i < argc; i++) {
		char *s = argv[i];
		if (s[0] != '-') {
			nsrc++;
			continue;
		}
		switch (s[1]) {
		case 'c': cflag = 1; break;
		case 'S': Sflag = 1; break;
		case 'E': Eflag = 1; break;
		case 'v': verbose = 1; break;
		case 'O': Oflag = 1; break;
		case 'D': case 'U': case 'I': add(cppflags, &ncppflags, s); break;
		case 'l': break;	/* -lname: /lib/libname.a, in its place */
		case 'Z': case 'Y': explicit = 1; break;	/* ld's overlays, in their places */
		case 'o':
			if (++i >= argc)
				fail("-o needs a name", 0);
			out = argv[i];
			break;
		default:
			fail("unknown option", s);
		}
	}
	if (!nsrc) {
		fprintf(stderr, "usage: cc [-cSEOv] [-o out] [-Dx] [-Ux] [-Idir] file ... [-Z file ... [-Y file ...]] [-lname]\n");
		return 1;
	}
	if (out && (cflag || Sflag) && nsrc > 1)
		fail("-o with several outputs", 0);

	for (i = 1; i < argc; i++) {
		char *s = argv[i], *src, *obj;
		int kind;

		if (!strcmp(s, "-o")) {
			i++;
			continue;
		}
		if (s[0] == '-' && (s[1] == 'Z' || s[1] == 'Y') && !s[2]) {
			add(objs, &nobjs, s);
			continue;
		}
		if (s[0] == '-' && s[1] == 'l') {
			char *lib = malloc(strlen(s) + 10);
			if (!lib)
				fail("out of memory", 0);
			sprintf(lib, "/lib/lib%s.a", s + 2);
			add(objs, &nobjs, lib);
			continue;
		}
		if (s[0] == '-')
			continue;
		n = strlen(s);
		kind = n > 2 && s[n - 2] == '.' ? s[n - 1] : 0;
		if (kind != 'c' && kind != 's') {
			add(objs, &nobjs, s);
			continue;
		}
		src = s;
		if (kind == 'c') {
			n = 0;
			a[n++] = "cpp";
			for (j = 0; j < ncppflags; j++)
				a[n++] = cppflags[j];
			a[n++] = s;
			if (!Eflag)
				a[n++] = tmp[0];
			a[n] = 0;
			run("/lib/cpp", a);
			if (Eflag)
				continue;
			a[0] = "c0", a[1] = tmp[0], a[2] = tmp[1], a[3] = tmp[2], a[4] = 0;
			run("/lib/c0", a);
			src = Sflag ? (out ? out : other(s, 's')) : tmp[3];
			a[0] = "c1", a[1] = tmp[1], a[2] = tmp[2];
			a[3] = Oflag ? tmp[4] : src, a[4] = 0;
			run("/lib/c1", a);
			if (Oflag) {
				a[0] = "c2", a[1] = tmp[4], a[2] = src, a[3] = 0;
				run("/lib/c2", a);
			}
		}
		if (Eflag || Sflag)
			continue;
		obj = cflag && out ? out : other(s, 'o');
		a[0] = "as", a[1] = "-o", a[2] = obj, a[3] = src, a[4] = 0;
		run("/bin/as", a);
		add(objs, &nobjs, obj);
		if (kind == 'c')
			add(made, &nmade, obj);
	}

	if (!cflag && !Sflag && !Eflag && nobjs) {
		n = 0;
		a[n++] = "ld";
		if (!explicit)
			a[n++] = "-A";	/* overlays, if the program needs them */
		a[n++] = "-o";
		a[n++] = out ? out : "a.out";
		a[n++] = "/lib/crt0.o";
		for (j = 0; j < nobjs; j++)
			a[n++] = objs[j];
		a[n++] = "/lib/libc.a";
		a[n++] = "/lib/libcc.a";
		a[n++] = "/lib/libgcc.a";
		a[n] = 0;
		run("/bin/ld", a);
		/* one source compiled and linked: its object was only a step */
		if (nmade == 1 && nsrc == 1)
			unlink(made[0]);
	}
	clean();
	return 0;
}
