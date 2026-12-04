/* xedit [-d NODE::n] [file] - a text editor in a window on another node's X
 * server.  Click to place the cursor.  Keys: arrows, Home, End, Page Up and
 * Down; ^S save, ^F find, ^G find again, ^K cut a line (again to take
 * more), ^V or ^U paste, ^Q quit.  The display is also taken from $DISPLAY. */
#include <xui.h>
#include <signal.h>

#define W 600
#define H 440
#define TOP 40			/* the first row */
#define ROWH 15
#define ROWS 24
#define COLS 97
#define STATUS (TOP + ROWS * ROWH + 6)
#define MAXTEXT 30000
#define MAXCLIP 4000

enum { B_SAVE, B_FIND, B_CUT, B_PASTE, B_QUIT, NB };
static const char *const button[NB] = { "Save", "Find", "Cut line", "Paste", "Quit" };

static char text[MAXTEXT + 1], clip[MAXCLIP];
static int len, cursor, top, left, cliplen;
static int goal = -1;		/* the column up and down aim for */
static char path[200], answer[100], message[100];
static char want[32];
static int asking;		/* 0, 'f' a thing to find, 's' a file name */
static int dirty, sure, cutting;

/* what is on the screen, so that only changed rows are sent */
static char shown[ROWS][COLS + 1];
static signed char shownat[ROWS];

static int bol(int at)
{
	while (at && text[at - 1] != '\n')
		at--;
	return at;
}

static int eol(int at)
{
	while (at < len && text[at] != '\n')
		at++;
	return at;
}

static int column(int at)
{
	int i, c = 0;
	for (i = bol(at); i < at; i++)
		c = text[i] == '\t' ? (c | 7) + 1 : c + 1;
	return c;
}

/* the place in the line at from that is nearest column col */
static int atcolumn(int from, int col)
{
	int i, c = 0;
	for (i = from; i < len && text[i] != '\n'; i++) {
		int next = text[i] == '\t' ? (c | 7) + 1 : c + 1;
		if (next > col)
			break;
		c = next;
	}
	return i;
}

static int lineof(int at)
{
	int i, n = 0;
	for (i = 0; i < at; i++)
		if (text[i] == '\n')
			n++;
	return n;
}

static int startof(int line)
{
	int i = 0;
	while (line > 0 && i < len)
		if (text[i++] == '\n')
			line--;
	return i;
}

static void status(void)
{
	char b[120];
	if (asking)
		snprintf(b, sizeof b, "%s: %s_", asking == 'f' ? "Find" : "Save as", answer);
	else if (message[0])
		strcpy(b, message);
	else
		snprintf(b, sizeof b, "%s%s  line %d, column %d  %d of %d bytes",
			 path[0] ? path : "(no name)", dirty ? " *" : "",
			 lineof(cursor) + 1, column(cursor) + 1, len, MAXTEXT);
	ui_say(message[0] || asking ? C_HOT : C_DIM, C_PANEL, 8, STATUS + 13, 97, b);
}

static void paint(void)
{
	char s[COLS + 1];
	int at = startof(top), r, n, c, cur;

	for (r = 0; r < ROWS; r++) {
		memset(s, ' ', COLS);
		s[COLS] = 0;
		cur = -1;
		if (r == 0 || (at && text[at - 1] == '\n')) {
			for (c = 0; at < len && text[at] != '\n'; at++) {
				if (at == cursor)
					cur = c - left;
				n = text[at] == '\t' ? (c | 7) + 1 : c + 1;
				if (text[at] != '\t' && c >= left && c - left < COLS)
					s[c - left] = text[at] >= ' ' && text[at] < 127 ? text[at] : '?';
				c = n;
			}
			if (at == cursor)
				cur = c - left;
			if (at < len)
				at++;
		}
		if (cur < 0 || cur >= COLS)
			cur = -1;
		if (cur == shownat[r] && !memcmp(s, shown[r], COLS))
			continue;
		memcpy(shown[r], s, COLS + 1);
		shownat[r] = cur;
		ui_say(C_TEXT, C_BG, 4, TOP + r * ROWH + 11, COLS, s);
		if (cur >= 0) {
			char under[2] = { s[cur], 0 };
			ui_say(C_BG, C_PINK, 4 + cur * UI_CW, TOP + r * ROWH + 11, 1, under);
		}
	}
	ui_scrollbar(W - 10, TOP, ROWS * ROWH, top, ROWS, lineof(len) + 1);
	status();
}

/* bring the cursor into view */
static void follow(void)
{
	int line = lineof(cursor), col = column(cursor);
	if (line < top)
		top = line;
	if (line >= top + ROWS)
		top = line - ROWS + 1;
	if (col < left)
		left = col & ~7;
	if (col >= left + COLS)
		left = (col - COLS + 9) & ~7;
}

static void everything(void)
{
	ui_fill(C_BG, 0, 0, W, H);
	ui_buttons(button, NB, W);
	ui_fill(C_PANEL, 0, STATUS, W, H - STATUS);
	memset(shownat, -2, sizeof shownat);
	paint();
}

static void insert(const char *s, int n)
{
	if (len + n > MAXTEXT) {
		strcpy(message, "the file would be too big for xedit");
		return;
	}
	memmove(text + cursor + n, text + cursor, len - cursor);
	memcpy(text + cursor, s, n);
	cursor += n;
	len += n;
	dirty = 1;
}

static void delete(int from, int n)
{
	memmove(text + from, text + from + n, len - from - n);
	len -= n;
	cursor = from;
	dirty = 1;
}

static int save(void)
{
	int fd, n, done;

	if (!path[0]) {
		asking = 's';
		answer[0] = 0;
		return -1;
	}
	if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
		goto bad;
	for (done = 0; done < len; done += n)
		if ((n = write(fd, text + done, len - done)) <= 0) {
			close(fd);
			goto bad;
		}
	if (close(fd) < 0)
		goto bad;
	dirty = 0;
	snprintf(message, sizeof message, "saved %s, %d bytes", path, len);
	return 0;
bad:
	snprintf(message, sizeof message, "NOT saved: %s: %s", path, strerror(errno));
	return -1;
}

/* Only a whole text file is taken, so that saving cannot spoil another. */
static int load(void)
{
	struct stat st;
	int fd, n, i;

	if (stat(path, &st) < 0) {
		if (errno == ENOENT)
			return 0;	/* a new file */
		perror(path);
		return -1;
	}
	if ((st.st_mode & S_IFMT) != S_IFREG || st.st_size > MAXTEXT) {
		fprintf(stderr, "xedit: %s: %s\n", path,
			(st.st_mode & S_IFMT) != S_IFREG ? "not an ordinary file" : "too big for xedit");
		return -1;
	}
	if ((fd = open(path, O_RDONLY)) < 0) {
		perror(path);
		return -1;
	}
	for (len = 0; len < MAXTEXT && (n = read(fd, text + len, MAXTEXT - len)) > 0; len += n)
		;
	close(fd);
	if (n < 0 || (long)len != (long)st.st_size) {
		fprintf(stderr, "xedit: %s: could not be read\n", path);
		return -1;
	}
	for (i = 0; i < len; i++)
		if (!text[i]) {
			fprintf(stderr, "xedit: %s: not a text file\n", path);
			return -1;
		}
	return 0;
}

static void find(void)
{
	char *p;
	if (!want[0])
		return;
	text[len] = 0;
	p = cursor < len ? strstr(text + cursor + 1, want) : 0;
	if (!p) {
		p = strstr(text, want);
		if (p)
			strcpy(message, "from the top again");
	}
	if (p)
		cursor = p - text;
	else
		snprintf(message, sizeof message, "no \"%s\"", want);
}

static void cut(void)
{
	int from = bol(cursor), to = eol(cursor);
	if (to < len)
		to++;
	if (!cutting)
		cliplen = 0;
	if (cliplen + to - from > MAXCLIP) {
		strcpy(message, "too much to cut at once");
		return;
	}
	memcpy(clip + cliplen, text + from, to - from);
	cliplen += to - from;
	if (to > from)
		delete(from, to - from);
	cutting = 2;
}

static void quit(void)
{
	if (!dirty || sure)
		exit(0);
	sure = 2;
	strcpy(message, "not saved: Quit again to lose the changes, or Save");
}

static void press(int b)
{
	asking = 0;
	switch (b) {
	case B_SAVE: save(); break;
	case B_FIND: asking = 'f'; answer[0] = 0; break;
	case B_CUT: cut(); break;
	case B_PASTE: insert(clip, cliplen); break;
	case B_QUIT: quit(); break;
	}
}

static void answered(void)
{
	int what = asking;
	struct stat st;

	asking = 0;
	if (!answer[0])
		return;
	if (what == 'f') {
		strncpy(want, answer, sizeof want - 1);
		find();
	} else if (stat(answer, &st) == 0)
		snprintf(message, sizeof message, "%s is there already", answer);
	else {
		strcpy(path, answer);
		if (save() < 0)
			path[0] = 0;
	}
}

static void move_lines(int by)
{
	int line = lineof(cursor) + by, last = lineof(len);
	if (goal < 0)
		goal = column(cursor);
	line = line < 0 ? 0 : line > last ? last : line;
	cursor = atcolumn(startof(line), goal);
}

static void key(unsigned k, int state)
{
	int n = strlen(answer), vertical = 0;
	char c;

	if (k >= 0xffe1 && k <= 0xffee)		/* Shift and its like */
		return;
	if (asking) {
		if (k == 0xff0d || k == 0xff8d)
			answered();
		else if (k == 0xff1b)
			asking = 0;
		else if (k == 0xff08 && n)
			answer[n - 1] = 0;
		else if (k >= ' ' && k < 127 && n < (int)sizeof answer - 1) {
			answer[n] = k;
			answer[n + 1] = 0;
		}
		return;
	}
	if (state & X_Control) {
		switch (k | 040) {
		case 's': press(B_SAVE); break;
		case 'f': press(B_FIND); break;
		case 'g': find(); break;
		case 'k': press(B_CUT); break;
		case 'v': case 'u': press(B_PASTE); break;
		case 'q': press(B_QUIT); break;
		}
		goal = -1;
		return;
	}
	switch (k) {
	case 0xff51: if (cursor) cursor--; break;
	case 0xff53: if (cursor < len) cursor++; break;
	case 0xff52: move_lines(-1); vertical = 1; break;
	case 0xff54: move_lines(1); vertical = 1; break;
	case 0xff55: move_lines(-ROWS); vertical = 1; break;
	case 0xff56: move_lines(ROWS); vertical = 1; break;
	case 0xff50: cursor = bol(cursor); break;
	case 0xff57: cursor = eol(cursor); break;
	case 0xff08: if (cursor) delete(cursor - 1, 1); break;
	case 0xffff: if (cursor < len) delete(cursor, 1); break;
	case 0xff0d: case 0xff8d: insert("\n", 1); break;
	case 0xff09: insert("\t", 1); break;
	default:
		if (k >= ' ' && k < 127) {
			c = k;
			insert(&c, 1);
		}
	}
	if (!vertical)
		goal = -1;
}

static void click(const struct xevent *e)
{
	int b, line, last = lineof(len);

	if (e->code == 4 || e->code == 5) {	/* the wheel: the view only */
		top += e->code == 4 ? -3 : 3;
		if (top > last - ROWS + 1)
			top = last - ROWS + 1;
		if (top < 0)
			top = 0;
		return;
	}
	if (e->code != 1)
		return;
	if ((b = ui_button(e->x, e->y, NB)) >= 0) {
		press(b);
		follow();
	} else if (e->y >= TOP && e->y < TOP + ROWS * ROWH) {
		line = top + (e->y - TOP) / ROWH;
		if (e->x >= W - 12) {
			top += e->y < TOP + ROWS * ROWH / 2 ? -ROWS : ROWS;
			if (top > last)
				top = last;
			if (top < 0)
				top = 0;
			return;
		}
		cursor = atcolumn(startof(line > last ? last : line), left + (e->x - 4) / UI_CW);
		goal = -1;
	}
}

int main(int argc, char **argv)
{
	const char *display = 0;
	struct xevent e;
	int i, redraw = 0, changed = 0;

	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-d") && i + 1 < argc)
			display = argv[++i];
		else if (argv[i][0] != '-' && !path[0] && strlen(argv[i]) < sizeof path)
			strcpy(path, argv[i]);
		else
			break;
	if (i != argc) {
		fprintf(stderr, "usage: xedit [-d NODE::n] [file]\n");
		return 2;
	}
	if (path[0] && load() < 0)
		return 1;
	signal(SIGPIPE, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
	ui_open(display, "editor (PDP-11)", W, H);
	for (;;) {
		/* take all that has arrived, then draw once */
		if (!xnext(&ui_d, &e, redraw || changed ? 0 : -1)) {
			if (redraw)
				everything();
			else if (changed)
				paint();
			redraw = changed = 0;
			continue;
		}
		if (e.type == X_Expose && !e.count)
			redraw = 1;
		else if (e.type == X_KeyPress || e.type == X_ButtonPress) {
			if (e.type == X_KeyPress) {
				unsigned k = xkeysym(&ui_d, e.code, e.state);
				if (k >= 0xffe1 && k <= 0xffee)
					continue;
				message[0] = 0;
				key(k, e.state);
				follow();
			} else {
				message[0] = 0;
				click(&e);
			}
			/* "again" means straight away */
			if (sure)
				sure--;
			if (cutting)
				cutting--;
			changed = 1;
		} else if (e.type == X_ClientMessage && e.closed) {
			quit();
			if (sure)
				sure = 1;
			changed = 1;
		}
	}
}
