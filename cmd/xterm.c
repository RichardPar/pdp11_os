/* xterm [-d NODE::n] [-fn font] [-e program arg...] - a shell in a window on another node's X
 * server: an 80 by 24 VT100, as much of one as the programs here use.  The
 * display is also taken from $DISPLAY.  Root only, as the terminals are. */
#include <xlib.h>
#include <signal.h>
#include <poll.h>

#define COLS 80
#define ROWS 24
#define REV 0x80		/* in a cell: reverse video */
#define MARGIN 2

static struct xdisplay d;
static struct xfont font;
static XID win, plain, reverse;
static u8 cell[ROWS][COLS], dirty[ROWS];
static int row, col, saverow, savecol, attr;
static int state, args[4], nargs, private;
static int pty;

static void touch(int r) { dirty[r] = 1; }

static void erase(int r, int from, int to)
{
	memset(cell[r] + from, ' ', to - from);
	touch(r);
}

static void scroll(int up)
{
	int r;
	if (up) {
		memmove(cell[0], cell[1], (ROWS - 1) * COLS);
		erase(ROWS - 1, 0, COLS);
	} else {
		memmove(cell[1], cell[0], (ROWS - 1) * COLS);
		erase(0, 0, COLS);
	}
	for (r = 0; r < ROWS; r++)
		touch(r);
}

static void moveto(int r, int c)
{
	touch(row);
	row = r < 0 ? 0 : r >= ROWS ? ROWS - 1 : r;
	col = c < 0 ? 0 : c >= COLS ? COLS - 1 : c;
	touch(row);
}

static void linefeed(void)
{
	if (row == ROWS - 1)
		scroll(1);
	else
		moveto(row + 1, col);
}

/* ESC [ args c */
static void control(int c)
{
	int n = args[0] ? args[0] : 1, i;

	if (private)		/* modes: none we have */
		return;
	switch (c) {
	case 'A': moveto(row - n, col); break;
	case 'B': moveto(row + n, col); break;
	case 'C': moveto(row, col + n); break;
	case 'D': moveto(row, col - n); break;
	case 'H': case 'f':
		moveto(n - 1, (nargs > 1 && args[1] ? args[1] : 1) - 1);
		break;
	case 'J':
		for (i = 0; i < ROWS; i++)
			if (args[0] == 2 || (args[0] == 0 && i > row) || (args[0] == 1 && i < row))
				erase(i, 0, COLS);
		/* and the cursor's line, as K */
		/* fall through */
	case 'K':
		if (args[0] == 0)
			erase(row, col, COLS);
		else if (args[0] == 1)
			erase(row, 0, col + 1);
		else
			erase(row, 0, COLS);
		break;
	case 'm':
		for (i = 0; i < nargs; i++)
			if (args[i] == 7)
				attr = REV;
			else if (args[i] == 0 || args[i] == 27)
				attr = 0;
		break;
	}
}

static void show(int c)
{
	switch (state) {
	case 1:				/* after ESC */
		state = 0;
		if (c == '[') {
			state = 2;
			memset(args, 0, sizeof args);
			nargs = 1;
			private = 0;
		} else if (c == '(' || c == ')')
			state = 3;
		else if (c == '7')
			saverow = row, savecol = col;
		else if (c == '8')
			moveto(saverow, savecol);
		else if (c == 'D')
			linefeed();
		else if (c == 'M') {
			if (row)
				moveto(row - 1, col);
			else
				scroll(0);
		}
		return;
	case 2:				/* in ESC [ */
		if (c >= '0' && c <= '9') {
			if (args[nargs - 1] < 1000)
				args[nargs - 1] = args[nargs - 1] * 10 + c - '0';
		} else if (c == ';') {
			if (nargs < 4)
				nargs++;
		} else if (c == '?')
			private = 1;
		else {
			state = 0;
			control(c);
		}
		return;
	case 3:				/* the character set named */
		state = 0;
		return;
	}
	switch (c) {
	case 033: state = 1; break;
	case '\r': moveto(row, 0); break;
	case '\n': linefeed(); break;
	case '\b': moveto(row, col - 1); break;
	case '\t': moveto(row, (col / 8 + 1) * 8); break;
	default:
		if (c < ' ' || c == 127)
			break;
		if (col >= COLS) {	/* wrap, now that there is more */
			col = 0;
			linefeed();
		}
		cell[row][col++] = (c > 126 ? '?' : c) | attr;
		touch(row);
	}
}

/* A row, in runs of one video; the cursor's cell the other way about. */
static void drawrow(int r)
{
	char s[COLS];
	int c, from = 0, was = -1, now;

	for (c = 0; c <= COLS; c++) {
		now = -1;
		if (c < COLS) {
			now = cell[r][c] & REV;
			if (r == row && c == (col < COLS ? col : COLS - 1))
				now ^= REV;
		}
		if (now != was && c) {
			xtext(&d, win, was ? reverse : plain, MARGIN + from * font.width,
			      MARGIN + r * font.height + font.ascent, s + from, c - from);
			from = c;
		}
		was = now;
		if (c < COLS)
			s[c] = cell[r][c] & ~REV;
	}
	dirty[r] = 0;
}

static void key(const struct xevent *e)
{
	unsigned k = xkeysym(&d, e->code, e->state);
	const char *s = 0;
	char c;

	switch (k) {
	case 0xff08: s = "\177"; break;
	case 0xff09: case 0xfe20: s = "\t"; break;
	case 0xff0d: case 0xff8d: s = "\r"; break;
	case 0xff1b: s = "\033"; break;
	case 0xffff: s = "\033[3~"; break;
	case 0xff50: s = "\033[H"; break;
	case 0xff51: s = "\033[D"; break;
	case 0xff52: s = "\033[A"; break;
	case 0xff53: s = "\033[C"; break;
	case 0xff54: s = "\033[B"; break;
	case 0xff55: s = "\033[5~"; break;
	case 0xff56: s = "\033[6~"; break;
	case 0xff57: s = "\033[F"; break;
	}
	if (s) {
		write(pty, s, strlen(s));
		return;
	}
	if (k < ' ' || k > 126)
		return;		/* Shift and its like */
	c = k;
	if (e->state & X_Control) {
		if (c == ' ')
			c = 0;
		else if (c >= '@')
			c &= 037;
	}
	write(pty, &c, 1);
}

/* The shell, or the command given, on the other end of a terminal. */
static int shell(char **command)
{
	char *line, *sh = getenv("SHELL"), *av[2];
	int fd, pid;

	if (!sh)
		sh = "/bin/sh";
	if ((pty = posix_openpt(O_RDWR)) < 0 || !(line = ptsname(pty))) {
		perror("xterm: no pseudo-terminal");
		return -1;
	}
	if ((pid = fork()) != 0) {
		if (pid < 0)
			perror("xterm: fork");
		return pid;
	}
	close(pty);
	close(d.fd);
	setsid();			/* so the terminal becomes ours */
	if ((fd = open(line, O_RDWR)) < 0) {
		perror(line);
		_exit(1);
	}
	dup2(fd, 0);
	dup2(fd, 1);
	dup2(fd, 2);
	if (fd > 2)
		close(fd);
	signal(SIGHUP, SIG_DFL);
	signal(SIGINT, SIG_DFL);
	signal(SIGQUIT, SIG_DFL);
	signal(SIGPIPE, SIG_DFL);
	setenv("TERM", "vt100", 1);
	av[0] = "-sh";
	av[1] = 0;
	if (command) {
		execvp(command[0], command);
		sh = command[0];
	} else
		execv(sh, av);
	perror(sh);
	_exit(1);
}

int main(int argc, char **argv)
{
	const char *display = getenv("DISPLAY"), *name = "9x15";
	struct pollfd p[2];
	struct xevent e;
	char **command = 0;
	u8 b[128];
	int i, n, r, got;

	for (i = 1; i + 1 < argc; i += 2)
		if (!strcmp(argv[i], "-d"))
			display = argv[i + 1];
		else if (!strcmp(argv[i], "-fn"))
			name = argv[i + 1];
		else if (!strcmp(argv[i], "-e")) {
			command = argv + i + 1;
			i = argc;
			break;
		} else
			break;
	if (i != argc) {
		fprintf(stderr, "usage: xterm [-d NODE::n] [-fn font] [-e program arg...]\n");
		return 2;
	}
	if (!display) {
		fprintf(stderr, "xterm: give -d NODE::n or set DISPLAY\n");
		return 2;
	}
	if (getuid()) {
		fprintf(stderr, "xterm: only root may open a pseudo-terminal\n");
		return 1;
	}
	signal(SIGHUP, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	xopen(&d, display);
	xfont(&d, &font, name);
	xkeymap(&d);
	if (shell(command) < 0)
		return 1;
	memset(cell, ' ', sizeof cell);
	win = xwindow(&d, COLS * font.width + 2 * MARGIN, ROWS * font.height + 2 * MARGIN,
		      d.white, "xterm (PDP-11)");
	plain = xtextgc(&d, win, d.black, d.white, &font);
	reverse = xtextgc(&d, win, d.white, d.black, &font);
	p[0].fd = d.fd;
	p[1].fd = pty;
	p[0].events = p[1].events = POLLIN;
	for (;;) {
		xflush(&d);
		if (poll(p, 2, -1) < 0 && errno != EINTR)
			break;
		while (xnext(&d, &e, 0)) {
			if (e.type == X_Expose && !e.count)
				for (r = 0; r < ROWS; r++)
					touch(r);
			else if (e.type == X_KeyPress)
				key(&e);
			else if (e.type == X_ClientMessage && e.closed)
				return 0;	/* closing the pty hangs up */
		}
		/* take what output is ready, within reason, then draw */
		for (got = 0; got < 2048 && poll(p + 1, 1, 0) > 0; got += n) {
			if ((n = read(pty, b, sizeof b)) == 0)
				return 0;	/* the shell has gone */
			if (n < 0)
				break;
			for (i = 0; i < n; i++)
				show(b[i]);
		}
		for (r = 0; r < ROWS; r++)
			if (dirty[r])
				drawrow(r);
	}
	return 0;
}
