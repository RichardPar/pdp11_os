/* xviewer [-d NODE::n] file - read a file in a window on another node's X
 * server: text, or hex if it is not text (or on asking).  Keys: arrows,
 * Page Up and Down, Space, Home, End; / finds, n finds again, h hex, q
 * ends.  The display is also taken from $DISPLAY. */
#include <xui.h>
#include <signal.h>

#define W 600
#define H 440
#define TOP 58			/* the first row */
#define ROWH 15
#define ROWS 23
#define COLS 97
#define STATUS (TOP + ROWS * ROWH + 6)
#define EVERY 16		/* lines between two noted places */
#define PLACES 2000
#define LINELEN 400		/* as much of a line as is looked at */

static const char *const button[] = { "Top", "Page up", "Page down", "End", "Find", "Hex", "Close" };

static int fd;
static const char *path;
static long size, place[PLACES], nlines, topline, left;
static int hex, truncated;
static char want[32], message[80];
static int asking;

/* a buffered look at the file */
static char buf[512];
static long bufat = -1;
static int bufn;

static int byte(long at)
{
	if (bufat < 0 || at < bufat || at >= bufat + bufn) {
		bufat = at & ~511L;
		if (lseek(fd, bufat, SEEK_SET) < 0 || (bufn = read(fd, buf, sizeof buf)) < 0)
			bufn = 0;
		if (at >= bufat + bufn)
			return -1;
	}
	return (u8)buf[(int)(at - bufat)];
}

static void count(void)
{
	long at;
	int c, last = '\n';

	nlines = 0;
	place[0] = 0;
	for (at = 0; (c = byte(at)) >= 0; at++) {
		last = c;
		if (c == '\n' && !(++nlines % EVERY)) {
			if (nlines / EVERY == PLACES) {
				truncated = 1;
				return;
			}
			place[nlines / EVERY] = at + 1;
		}
	}
	if (last != '\n')
		nlines++;
}

/* where line n begins */
static long start(long n)
{
	long at = place[n / EVERY], skip = n % EVERY;
	int c;
	while (skip && (c = byte(at)) >= 0) {
		at++;
		if (c == '\n')
			skip--;
	}
	return at;
}

/* the line at *at, tabs opened, into line; *at moves past it */
static int getline_at(long *at, char *line)
{
	int c, n = 0;
	while ((c = byte(*at)) >= 0) {
		++*at;
		if (c == '\n')
			break;
		if (c == '\t')
			do {
				if (n < LINELEN)
					line[n++] = ' ';
			} while (n % 8 && n < LINELEN);
		else if (c != '\r' && n < LINELEN)
			line[n++] = c >= ' ' && c < 127 ? c : '.';
	}
	line[n] = 0;
	return c >= 0 || n;
}

static long total(void) { return hex ? (size + 15) / 16 : nlines; }

static void status(void)
{
	char b[100];
	if (asking)
		snprintf(b, sizeof b, "Find: %s_", want);
	else if (message[0])
		strcpy(b, message);
	else
		snprintf(b, sizeof b, "%s  %ld bytes  %s %ld of %ld%s", path, size, hex ? "row" : "line",
			 total() ? topline + 1 : 0, total(), truncated && !hex ? " (and more)" : "");
	ui_say(message[0] || asking ? C_HOT : C_DIM, C_PANEL, 8, STATUS + 13, 96, b);
}

static void page(void)
{
	static char line[LINELEN + 1];
	long at = 0;
	int r, i, c, n;

	if (!hex && topline < nlines)
		at = start(topline);
	for (r = 0; r < ROWS; r++) {
		line[0] = 0;
		if (hex) {
			long from = (topline + r) * 16;
			if (from < size) {
				n = sprintf(line, "%06lx ", from);
				for (i = 0; i < 16; i++) {
					c = byte(from + i);
					n += c < 0 ? sprintf(line + n, "   ") : sprintf(line + n, " %02x", c);
				}
				n += sprintf(line + n, "  ");
				for (i = 0; i < 16 && (c = byte(from + i)) >= 0; i++)
					line[n++] = c >= ' ' && c < 127 ? c : '.';
				line[n] = 0;
			}
			ui_say(C_TEXT, C_BG, 4, TOP + r * ROWH + 11, COLS, line);
		} else {
			if (topline + r < nlines)
				getline_at(&at, line);
			ui_say(C_TEXT, C_BG, 4, TOP + r * ROWH + 11, COLS,
			       (long)strlen(line) > left ? line + left : "");
		}
	}
	ui_scrollbar(W - 10, TOP, ROWS * ROWH, topline, ROWS, total());
	status();
}

static void everything(void)
{
	ui_fill(C_BG, 0, 0, W, H);
	ui_buttons(button, 7, W);
	ui_say(C_PINK, C_BG, 8, 50, 96, path);
	ui_fill(C_PANEL, 0, STATUS, W, H - STATUS);
	page();
}

static void go(long to)
{
	if (to > total() - ROWS)
		to = total() - ROWS;
	if (to < 0)
		to = 0;
	if (to == topline) {
		status();
		return;
	}
	topline = to;
	page();
}

/* the next line after the top one that has want in it */
static void find(void)
{
	static char line[LINELEN + 1];
	long n = topline + 1, at;

	if (!want[0] || hex) {
		if (hex)
			strcpy(message, "finding is for text");
		status();
		return;
	}
	if (n >= nlines)
		n = 0;
	for (at = start(n); n < nlines && getline_at(&at, line); n++)
		if (strstr(line, want)) {
			topline = n;		/* even near the end */
			left = 0;
			page();
			return;
		}
	snprintf(message, sizeof message, "no more \"%s\"; find again starts from the top", want);
	topline = 0;
	page();
}

static void press(int b)
{
	asking = 0;
	message[0] = 0;
	switch (b) {
	case 0: left = 0; go(0); break;
	case 1: go(topline - ROWS); break;
	case 2: go(topline + ROWS); break;
	case 3: go(total()); break;
	case 4: asking = 1; want[0] = 0; status(); break;
	case 5: hex = !hex; topline = left = 0; page(); break;
	case 6: exit(0);
	}
}

static void key(unsigned k)
{
	int n = strlen(want);

	if (k >= 0xffe1 && k <= 0xffee)		/* Shift and its like */
		return;
	if (asking) {
		if (k == 0xff0d || k == 0xff8d) {
			asking = 0;
			find();
			return;
		}
		if (k == 0xff1b)
			asking = 0;
		else if (k == 0xff08 && n)
			want[n - 1] = 0;
		else if (k >= ' ' && k < 127 && n < (int)sizeof want - 1) {
			want[n] = k;
			want[n + 1] = 0;
		}
		status();
		return;
	}
	message[0] = 0;
	switch (k) {
	case 0xff52: go(topline - 1); break;
	case 0xff54: case 0xff0d: go(topline + 1); break;
	case 0xff55: go(topline - ROWS); break;
	case 0xff56: case ' ': go(topline + ROWS); break;
	case 0xff50: press(0); break;
	case 0xff57: press(3); break;
	case 0xff51: if (left >= 8) { left -= 8; page(); } break;
	case 0xff53: if (!hex && left < LINELEN - 8) { left += 8; page(); } break;
	case '/': press(4); break;
	case 'n': find(); break;
	case 'h': press(5); break;
	case 'q': exit(0);
	}
}

int main(int argc, char **argv)
{
	const char *display = 0;
	struct xevent e;
	struct stat st;
	int i, c, redraw = 0;

	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-d") && i + 1 < argc)
			display = argv[++i];
		else if (argv[i][0] != '-' && !path)
			path = argv[i];
		else
			break;
	if (i != argc || !path) {
		fprintf(stderr, "usage: xviewer [-d NODE::n] file\n");
		return 2;
	}
	if (stat(path, &st) == 0 && (st.st_mode & S_IFMT) != S_IFREG) {
		fprintf(stderr, "xviewer: %s: not an ordinary file\n", path);
		return 1;
	}
	if ((fd = open(path, O_RDONLY)) < 0 || fstat(fd, &st) < 0) {
		perror(path);
		return 1;
	}
	size = st.st_size;
	for (i = 0; i < 512 && (c = byte(i)) >= 0; i++)
		if (!c)
			hex = 1;
	if (!hex)
		count();
	signal(SIGPIPE, SIG_IGN);
	ui_open(display, "viewer (PDP-11)", W, H);
	for (;;) {
		if (!xnext(&ui_d, &e, redraw ? 0 : -1)) {
			if (redraw)
				everything();
			redraw = 0;
			continue;
		}
		if (e.type == X_Expose && !e.count)
			redraw = 1;
		else if (e.type == X_KeyPress) {
			unsigned k = xkeysym(&ui_d, e.code, e.state);
			if (k == 'h' && !asking && hex)
				count();
			key(k);
		} else if (e.type == X_ButtonPress) {
			if (e.code == 4 || e.code == 5)
				go(topline + (e.code == 4 ? -3 : 3));
			else if (e.code == 1) {
				int b = ui_button(e.x, e.y, 7);
				if (b == 5 && hex)
					count();	/* it was not counted */
				if (b >= 0)
					press(b);
				else if (e.x >= W - 12)
					go(topline + (e.y < TOP + ROWS * ROWH / 2 ? -ROWS : ROWS));
			}
		} else if (e.type == X_ClientMessage && e.closed)
			return 0;
	}
}
