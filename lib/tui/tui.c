/* tui: the screen, the windows, the keys and the menus.  See include/tui.h. */
#include <libc.h>
#include <stdarg.h>
#include <tui.h>

struct cell { unsigned char ch, at; };

struct tui_win {
	tui_win *above, *below;
	int x, y, w, h;
	unsigned char style, at, off;	/* off: 1 if there is a frame */
	char title[40];
	struct cell *buf;
	int cx, cy, curs;
};

struct tui_theme tui_colors;
int tui_rows = 24, tui_cols = 80;

static struct cell *front, *back;
static tui_win *bottom, *topw;
static int saved = -1, charset = TUI_ACS, susp;
static int desk_ch = ' ', desk_at = -1;	/* a blank desktop is the cheapest to send */
static const struct tui_menu *mbar;
static int nbar, bar_act = -1;
static const char *statline;
static int px[16];			/* where the bar's titles start */

/* ---- the colours ---- */

void tui_theme_blue(void)
{
	struct tui_theme *t = &tui_colors;
	t->desktop = TUI_ATTR(TC_LBLUE, TC_BLUE);
	t->bar = TUI_ATTR(TC_BLACK, TC_GRAY), t->barhot = TUI_ATTR(TC_RED, TC_GRAY);
	t->barsel = TUI_ATTR(TC_WHITE, TC_GREEN), t->barselhot = TUI_ATTR(TC_YELLOW, TC_GREEN);
	t->menu = TUI_ATTR(TC_WHITE, TC_BLUE), t->menuhot = TUI_ATTR(TC_YELLOW, TC_BLUE);
	t->menusel = TUI_ATTR(TC_WHITE, TC_MAGENTA), t->menuselhot = TUI_ATTR(TC_YELLOW, TC_MAGENTA);
	t->menudim = TUI_ATTR(TC_CYAN, TC_BLUE), t->menuhead = TUI_ATTR(TC_LCYAN, TC_BLUE);
	t->window = TUI_ATTR(TC_WHITE, TC_BLUE), t->frame = TUI_ATTR(TC_LCYAN, TC_BLUE);
	t->title = TUI_ATTR(TC_YELLOW, TC_BLUE);
	t->text = TUI_ATTR(TC_WHITE, TC_BLUE), t->hot = TUI_ATTR(TC_YELLOW, TC_BLUE);
	t->input = TUI_ATTR(TC_BLACK, TC_CYAN), t->inputsel = TUI_ATTR(TC_WHITE, TC_CYAN);
	t->button = TUI_ATTR(TC_BLACK, TC_GRAY), t->buttonhot = TUI_ATTR(TC_RED, TC_GRAY);
	t->buttonsel = TUI_ATTR(TC_WHITE, TC_GREEN);
	t->status = TUI_ATTR(TC_BLACK, TC_GRAY), t->statushot = TUI_ATTR(TC_RED, TC_GRAY);
	t->shadow = TUI_ATTR(TC_DGRAY, TC_BLACK);
}

void tui_theme_dark(void)
{
	struct tui_theme *t = &tui_colors;
	t->desktop = TUI_ATTR(TC_DGRAY, TC_BLACK);
	t->bar = TUI_ATTR(TC_BLACK, TC_GRAY), t->barhot = TUI_ATTR(TC_RED, TC_GRAY);
	t->barsel = TUI_ATTR(TC_BLACK, TC_CYAN), t->barselhot = TUI_ATTR(TC_RED, TC_CYAN);
	t->menu = TUI_ATTR(TC_GRAY, TC_BLACK), t->menuhot = TUI_ATTR(TC_YELLOW, TC_BLACK);
	t->menusel = TUI_ATTR(TC_BLACK, TC_CYAN), t->menuselhot = TUI_ATTR(TC_RED, TC_CYAN);
	t->menudim = TUI_ATTR(TC_DGRAY, TC_BLACK), t->menuhead = TUI_ATTR(TC_LCYAN, TC_BLACK);
	t->window = TUI_ATTR(TC_GRAY, TC_BLACK), t->frame = TUI_ATTR(TC_CYAN, TC_BLACK);
	t->title = TUI_ATTR(TC_YELLOW, TC_BLACK);
	t->text = TUI_ATTR(TC_GRAY, TC_BLACK), t->hot = TUI_ATTR(TC_YELLOW, TC_BLACK);
	t->input = TUI_ATTR(TC_BLACK, TC_GRAY), t->inputsel = t->input;
	t->button = TUI_ATTR(TC_BLACK, TC_GRAY), t->buttonhot = TUI_ATTR(TC_RED, TC_GRAY);
	t->buttonsel = TUI_ATTR(TC_BLACK, TC_CYAN);
	t->status = TUI_ATTR(TC_BLACK, TC_GRAY), t->statushot = TUI_ATTR(TC_RED, TC_GRAY);
	t->shadow = TUI_ATTR(TC_DGRAY, TC_BLACK);
}

void tui_theme_mono(void)
{
	struct tui_theme *t = &tui_colors;
	t->desktop = TUI_ATTR(TC_GRAY, TC_BLACK);
	t->bar = TUI_ATTR(TC_BLACK, TC_GRAY), t->barhot = t->bar;
	t->barsel = TUI_ATTR(TC_WHITE, TC_BLACK), t->barselhot = t->barsel;
	t->menu = TUI_ATTR(TC_GRAY, TC_BLACK), t->menuhot = TUI_ATTR(TC_WHITE, TC_BLACK);
	t->menusel = TUI_ATTR(TC_BLACK, TC_GRAY), t->menuselhot = t->menusel;
	t->menudim = TUI_ATTR(TC_DGRAY, TC_BLACK), t->menuhead = TUI_ATTR(TC_WHITE, TC_BLACK);
	t->window = TUI_ATTR(TC_GRAY, TC_BLACK), t->frame = TUI_ATTR(TC_WHITE, TC_BLACK);
	t->title = TUI_ATTR(TC_WHITE, TC_BLACK);
	t->text = TUI_ATTR(TC_GRAY, TC_BLACK), t->hot = TUI_ATTR(TC_WHITE, TC_BLACK);
	t->input = TUI_ATTR(TC_BLACK, TC_GRAY), t->inputsel = t->input;
	t->button = TUI_ATTR(TC_GRAY, TC_BLACK), t->buttonhot = TUI_ATTR(TC_WHITE, TC_BLACK);
	t->buttonsel = TUI_ATTR(TC_BLACK, TC_GRAY);
	t->status = TUI_ATTR(TC_BLACK, TC_GRAY), t->statushot = t->status;
	t->shadow = TUI_ATTR(TC_DGRAY, TC_BLACK);
}

/* ---- output to the terminal ---- */

static char ob[512];
static int on;

static void oflush(void)
{
	int k = 0, r;
	while (k < on && (r = write(1, ob + k, on - k)) > 0)
		k += r;
	on = 0;
}
static void oc(int c)
{
	if (on == sizeof ob)
		oflush();
	ob[on++] = c;
}
static void os(const char *s)
{
	while (*s)
		oc(*s++);
}
static void on_n(int n)			/* a number */
{
	char b[8];
	int k = 0;
	do
		b[k++] = '0' + n % 10, n /= 10;
	while (n);
	while (k)
		oc(b[--k]);
}

static const char ansi[] = "04261537";	/* PC colour to ANSI colour */
static int curat = -1, curx = -1, cury = -1, acs_on, curshown = -1;

static void sgr(int at)
{
	if (at == curat)
		return;
	curat = at;
	os("\033[0;");
	if ((at & 15) >= 8)
		os("1;");
	oc('3'), oc(ansi[at & 7]), os(";4"), oc(ansi[(at >> 4) & 7]), oc('m');
}
/* The unicode of the PC's characters 0xb0 to 0xdf */
static const unsigned short uni[48] = {
	0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255d, 0x255c, 0x255b, 0x2510,
	0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f, 0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567,
	0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580};
/* the DEC line drawing's letter for the same; a blank: none */
static const char acs[] = "aaaxuuukkuxkjjjkmvwtqnttmlvwtqnvvwwmmllnnjla    ";
/* and plain ASCII */
static const char plain[] = ".:#|++++++|+++++" "++++-++++++++=++" "+++++++++++#_[]\"";

static void acsmode(int on_)
{
	if (on_ == acs_on)
		return;
	os(on_ ? "\033(0" : "\033(B");
	acs_on = on_;
}

static void glyph(int ch)
{
	char c = 0;
	int u;
	if (ch >= 0x20 && ch < 0x7f) {
		acsmode(0);
		oc(ch);
		return;
	}
	switch (charset) {
	case TUI_437:
		acsmode(0);
		oc(ch >= 0x20 && ch != 0x7f ? ch : ' ');
		return;
	case TUI_UTF8:
		acsmode(0);
		u = ch >= 0xb0 && ch <= 0xdf ? uni[ch - 0xb0] : 0;
		switch (ch) {
		case TCH_UP: u = 0x2191; break;
		case TCH_DOWN: u = 0x2193; break;
		case TCH_RIGHT: u = 0x2192; break;
		case TCH_LEFT: u = 0x2190; break;
		case 0x10: u = 0x25ba; break;
		case 0x11: u = 0x25c4; break;
		case TCH_BULLET: u = 0x25a0; break;
		case 0xfb: u = 0x221a; break;
		case 0xf9: u = 0xb7; break;
		}
		if (!u)
			oc(ch < 0x80 ? ' ' : '?');
		else if (u < 0x80)
			oc(u);
		else if (u < 0x800)
			oc(0xc0 | u >> 6), oc(0x80 | (u & 63));
		else
			oc(0xe0 | u >> 12), oc(0x80 | ((u >> 6) & 63)), oc(0x80 | (u & 63));
		return;
	case TUI_ACS:
		if (ch >= 0xb0 && ch <= 0xdf && (c = acs[ch - 0xb0]) != ' ') {
			acsmode(1);
			oc(c);
			return;
		}
		switch (ch) {
		case TCH_UP: c = '-'; break;	/* the arrows are in the line drawing's set */
		case TCH_DOWN: c = '.'; break;
		case TCH_RIGHT: c = '+'; break;
		case TCH_LEFT: c = ','; break;
		case TCH_BULLET: c = '~'; break;
		}
		if (c) {
			acsmode(1);
			oc(c);
			return;
		}
		break;
	}
	acsmode(0);
	if (ch >= 0xb0 && ch <= 0xdf)
		c = plain[ch - 0xb0];
	else
		switch (ch) {
		case TCH_UP: c = '^'; break;
		case TCH_DOWN: c = 'v'; break;
		case TCH_RIGHT: case 0x10: c = '>'; break;
		case TCH_LEFT: case 0x11: c = '<'; break;
		case TCH_BULLET: c = '*'; break;
		case 0xfb: c = 'v'; break;
		case 0xf9: c = '.'; break;
		default: c = ch < 0x80 ? ' ' : '?';
		}
	oc(c);
}

void tui_charset(int cs)
{
	charset = cs;
	if (front)
		tui_redraw();
}

/* ---- the screen in memory ---- */

static void blank(struct cell *c, int n, int ch, int at)
{
	while (n--)
		c->ch = ch, (c++)->at = at;
}

void tui_desktop(int ch, int attr)
{
	desk_ch = ch ? ch : ' ';
	desk_at = attr;
}

static void cellput(int x, int y, int ch, int at)
{
	if (x >= 0 && x < tui_cols && y >= 0 && y < tui_rows) {
		back[y * tui_cols + x].ch = ch;
		back[y * tui_cols + x].at = at;
	}
}

static int hotlen(const char *s)	/* the width of "~F~ile" */
{
	int n = 0;
	for (; *s; s++)
		n += *s != '~';
	return n;
}
static int hotof(const char *s)		/* the letter between ~ ~, in small letters; 0: none */
{
	const char *p = strchr(s, '~');
	int c;
	if (!p || !p[1])
		return 0;
	c = p[1] & 0xff;
	return c >= 'A' && c <= 'Z' ? c | 040 : c;
}
static void hotrow(int x, int y, const char *s, int at, int hot)
{
	int h = 0;
	for (; *s; s++)
		if (*s == '~')
			h = !h;
		else
			cellput(x++, y, (unsigned char)*s, h ? hot : at);
}

/* The bar's titles, left to right. */
static void barlayout(void)
{
	int i, x = 1;
	for (i = 0; i < nbar && i < 16; i++) {
		px[i] = x;
		x += hotlen(mbar[i].title) + 2;
	}
}

static void compose(void)
{
	tui_win *w;
	int x, y, i;
	struct tui_theme *t = &tui_colors;

	blank(back, tui_rows * tui_cols, desk_ch, desk_at < 0 ? t->desktop : desk_at);
	for (w = bottom; w; w = w->above) {
		for (y = 0; y < w->h; y++)
			for (x = 0; x < w->w; x++)
				cellput(w->x + x, w->y + y, w->buf[y * w->w + x].ch, w->buf[y * w->w + x].at);
		if (w->style & TW_SHADOW) {
			for (y = 1; y <= w->h; y++)
				for (x = w->w; x < w->w + 2; x++)
					if (w->x + x < tui_cols && w->y + y < tui_rows && w->x + x >= 0 && w->y + y >= 0)
						back[(w->y + y) * tui_cols + w->x + x].at = t->shadow;
			for (x = 2; x < w->w + 2; x++)
				if (w->x + x < tui_cols && w->y + w->h < tui_rows && w->x + x >= 0 && w->y + w->h >= 0)
					back[(w->y + w->h) * tui_cols + w->x + x].at = t->shadow;
		}
	}
	if (mbar) {
		blank(back, tui_cols, ' ', t->bar);
		for (i = 0; i < nbar && i < 16; i++) {
			int a = i == bar_act;
			x = px[i];
			cellput(x - 1 + 0, 0, ' ', a ? t->barsel : t->bar);
			hotrow(x, 0, mbar[i].title, a ? t->barsel : t->bar, a ? t->barselhot : t->barhot);
			cellput(x + hotlen(mbar[i].title), 0, ' ', a ? t->barsel : t->bar);
		}
	}
	if (statline) {
		blank(back + (tui_rows - 1) * tui_cols, tui_cols, ' ', t->status);
		hotrow(1, tui_rows - 1, statline, t->status, t->statushot);
	}
}

static int cell_eq(int i)
{
	return front[i].ch == back[i].ch && front[i].at == back[i].at;
}

void tui_refresh(void)
{
	int x, y, i, run, k, cur = 0;
	tui_win *w = topw;

	if (!back)
		return;
	compose();
	for (y = 0; y < tui_rows; y++) {
		run = 0;
		for (x = 0; x < tui_cols; x++) {
			i = y * tui_cols + x;
			if (cell_eq(i)) {
				if (!run)
					continue;
				for (k = 1; k < 4 && x + k < tui_cols && cell_eq(i + k); k++)
					;
				if (k == 4 || x + k >= tui_cols) {
					run = 0;
					continue;
				}
			}
			if (!run || curx != x || cury != y) {
				os("\033["), on_n(y + 1), oc(';'), on_n(x + 1), oc('H');
				curx = x, cury = y;
			}
			run = 1;
			sgr(back[i].at);
			glyph(back[i].ch);
			front[i] = back[i];
			curx++;
			if (curx >= tui_cols)
				curx = -1;
		}
	}
	acsmode(0);
	if (w && w->curs) {
		int cx = w->x + w->off + w->cx, cy = w->y + w->off + w->cy;
		if (cx >= 0 && cx < tui_cols && cy >= 0 && cy < tui_rows) {
			os("\033["), on_n(cy + 1), oc(';'), on_n(cx + 1), oc('H');
			curx = cx, cury = cy;
			cur = 1;
		}
	}
	if (cur != curshown) {
		os(cur ? "\033[?25h" : "\033[?25l");
		curshown = cur;
	}
	oflush();
}

void tui_redraw(void)
{
	int i;
	if (!front)
		return;
	for (i = 0; i < tui_rows * tui_cols; i++)
		front[i].ch = 0;
	curat = curx = cury = -1;
	acs_on = 0;
	os("\033(B\033[0m\033[2J");
	tui_refresh();
}

void tui_beep(void)
{
	oc(7);
	oflush();
}

/* ---- starting and stopping ---- */

static int rawc(long ms);

static void probe(void)
{
	int c, n = 0, r = 0, cl = 0, in = 0;
	const char *e;

	os("\033[s\033[999;999H\033[6n\033[u");
	oflush();
	while (n++ < 24 && (c = rawc(400)) >= 0) {
		if (c >= '0' && c <= '9')
			in = in * 10 + c - '0';
		else if (c == ';')
			r = in, in = 0;
		else if (c == 'R') {
			cl = in;
			break;
		}
	}
	if (r < 5 || cl < 20) {
		r = (e = getenv("LINES")) ? atoi(e) : 24;
		cl = (e = getenv("COLUMNS")) ? atoi(e) : 80;
	}
	/* the screen is used from the top left: a bigger terminal than the data space has room for
	 * (three copies of the cells) gets the part that fits */
	tui_rows = r < 8 ? 24 : r > 50 ? 50 : r;
	tui_cols = cl < 30 ? 80 : cl > 132 ? 132 : cl;
	if (tui_rows * tui_cols > 3000 && tui_rows > 24)	/* a program has 64 KB of data: 3 copies of 2 bytes */
		tui_rows = 3000 / tui_cols < 24 ? 24 : 3000 / tui_cols;
}

int tui_init(int flags)
{
	const char *e;
	if (saved >= 0)
		return 0;
	if ((saved = gtty(0)) < 0)
		return -1;
	stty(0, T_RAW);
	probe();
	front = calloc(tui_rows * tui_cols, sizeof *front);
	back = calloc(tui_rows * tui_cols, sizeof *back);
	if ((!front || !back) && (tui_rows > 24 || tui_cols > 80)) {	/* no room: the old size */
		free(front), free(back);
		tui_rows = 24, tui_cols = 80;
		front = calloc(tui_rows * tui_cols, sizeof *front);
		back = calloc(tui_rows * tui_cols, sizeof *back);
	}
	if (!front || !back) {
		stty(0, saved);
		saved = -1;
		return -1;
	}
	if (flags & TUI_NOCOLOR)
		tui_theme_mono();
	else
		tui_theme_dark();
	if ((e = getenv("TUI_CHARS"))) {
		if (!strcmp(e, "ascii"))
			charset = TUI_ASCII;
		else if (!strcmp(e, "437"))
			charset = TUI_437;
		else if (!strcmp(e, "utf8"))
			charset = TUI_UTF8;
		else if (!strcmp(e, "acs"))
			charset = TUI_ACS;
	}
	atexit(tui_end);
	tui_redraw();
	return 0;
}

void tui_suspend(void)			/* the terminal as it was, to run another program */
{
	if (saved < 0 || susp)
		return;
	acsmode(0);
	os("\033[0m\033[?25h\033[2J\033[H");
	oflush();
	stty(0, saved);
	susp = 1;
	curat = curx = cury = -1;
	curshown = -1;
}

void tui_resume(void)
{
	if (saved < 0 || !susp)
		return;
	susp = 0;
	stty(0, T_RAW);
	tui_redraw();
}

void tui_end(void)
{
	if (saved < 0)
		return;
	if (susp) {
		saved = -1;
		return;
	}
	acsmode(0);
	os("\033[0m\033[?25h\033["), on_n(tui_rows), os(";1H\r\n");
	oflush();
	stty(0, saved);
	saved = -1;
}

/* ---- keys ---- */

static int rawc(long ms)		/* -1: nothing in time; -2: the end */
{
	struct pollfd p;
	unsigned char c;
	p.fd = 0, p.events = POLLIN, p.revents = 0;
	if (kpoll(&p, 1, ms) <= 0 || !(p.revents & POLLIN))
		return p.revents & (POLLHUP | POLLERR) ? -2 : -1;
	return read(0, &c, 1) == 1 ? c : -2;
}

int tui_getkey(long ms)
{
	static int cr;
	int c, n, p, num;

	for (;;) {
		c = rawc(ms);
		if (c == -1)
			return TK_NONE;
		if (c == -2)
			return -2;
		n = cr;
		cr = c == '\r';
		if (c == 0 || (c == '\n' && n))		/* telnet: CR NUL or CR LF */
			continue;
		if (c == '\r')
			return '\n';
		if (c == 8)
			return TK_BKSP;
		if (c != 033)
			return c;
		if ((c = rawc(80)) < 0)
			return 033;
		if (c == 033)
			return 033;
		if (c == 'O') {
			c = rawc(80);
			switch (c) {
			case 'P': case 'Q': case 'R': case 'S': return TK_F(1 + c - 'P');
			case 'A': return TK_UP;
			case 'B': return TK_DOWN;
			case 'C': return TK_RIGHT;
			case 'D': return TK_LEFT;
			case 'H': return TK_HOME;
			case 'F': return TK_END;
			}
			continue;
		}
		if (c != '[') {
			if (c >= 'A' && c <= 'Z')
				c |= 040;
			return TK_ALT(c);
		}
		num = p = 0;
		for (;;) {
			if ((c = rawc(80)) < 0)
				break;
			if (c >= '0' && c <= '9')
				num = num * 10 + c - '0', p = 1;
			else if (c == ';')
				num = 0;
			else
				break;
		}
		switch (c) {
		case 'A': return TK_UP;
		case 'B': return TK_DOWN;
		case 'C': return TK_RIGHT;
		case 'D': return TK_LEFT;
		case 'H': return TK_HOME;
		case 'F': return TK_END;
		case 'Z': return TK_BTAB;
		case '[':
			c = rawc(80);
			if (c >= 'A' && c <= 'E')
				return TK_F(1 + c - 'A');
			break;
		case '~':
			if (!p)
				break;
			switch (num) {
			case 1: case 7: return TK_HOME;
			case 2: return TK_INS;
			case 3: return TK_DEL;
			case 4: case 8: return TK_END;
			case 5: return TK_PGUP;
			case 6: return TK_PGDN;
			case 11: case 12: case 13: case 14: case 15: return TK_F(num - 10);
			case 17: case 18: case 19: case 20: case 21: return TK_F(num - 11);
			case 23: case 24: return TK_F(num - 12);
			}
			break;
		}
	}
}

const char *tui_keyname(int k, char *b)
{
	if (k >= TK_F(1) && k <= TK_F(12))
		sprintf(b, "F%d", k - 0x110);
	else if (k >= 0x200 && k < 0x300)
		sprintf(b, "Alt-%c", (k & 0xff) >= 'a' && (k & 0xff) <= 'z' ? (k & 0xff) - 040 : k & 0xff);
	else if (k > 0 && k < 32 && k != '\n' && k != 033 && k != '\t')
		sprintf(b, "^%c", k + 64);
	else
		switch (k) {
		case TK_UP: strcpy(b, "Up"); break;
		case TK_DOWN: strcpy(b, "Down"); break;
		case TK_LEFT: strcpy(b, "Left"); break;
		case TK_RIGHT: strcpy(b, "Right"); break;
		case TK_HOME: strcpy(b, "Home"); break;
		case TK_END: strcpy(b, "End"); break;
		case TK_PGUP: strcpy(b, "PgUp"); break;
		case TK_PGDN: strcpy(b, "PgDn"); break;
		case TK_INS: strcpy(b, "Ins"); break;
		case TK_DEL: strcpy(b, "Del"); break;
		case TK_ENTER: strcpy(b, "Enter"); break;
		case TK_ESC: strcpy(b, "Esc"); break;
		case TK_TAB: strcpy(b, "Tab"); break;
		case TK_BKSP: strcpy(b, "Bksp"); break;
		default: sprintf(b, "%c", k & 0x7f);
		}
	return b;
}

/* ---- windows ---- */

static void frame(tui_win *w)
{
	const char *f = (w->style & 3) == TW_DOUBLE ? TUI_FRAME_DOUBLE : TUI_FRAME_SINGLE;
	int x, y, fa = tui_colors.frame, n;
	struct cell *b = w->buf;
	if (!w->off)
		return;
	for (x = 0; x < w->w; x++)
		b[x].ch = f[1], b[x].at = fa, b[(w->h - 1) * w->w + x].ch = f[6], b[(w->h - 1) * w->w + x].at = fa;
	for (y = 0; y < w->h; y++)
		b[y * w->w].ch = f[3], b[y * w->w].at = fa,
		b[y * w->w + w->w - 1].ch = f[4], b[y * w->w + w->w - 1].at = fa;
	b[0].ch = f[0], b[w->w - 1].ch = f[2];
	b[(w->h - 1) * w->w].ch = f[5], b[(w->h - 1) * w->w + w->w - 1].ch = f[7];
	if (w->title[0] && (n = strlen(w->title)) + 4 <= w->w) {
		x = (w->w - n - 2) / 2;
		b[x].ch = ' ', b[x].at = fa;
		for (y = 0; y < n; y++)
			b[x + 1 + y].ch = (unsigned char)w->title[y], b[x + 1 + y].at = tui_colors.title;
		b[x + n + 1].ch = ' ', b[x + n + 1].at = fa;
	}
}

tui_win *tui_window(int x, int y, int w, int h, const char *title, int style)
{
	tui_win *n = calloc(1, sizeof *n);
	if (!n)
		return 0;
	if (w > tui_cols)
		w = tui_cols;
	if (h > tui_rows)
		h = tui_rows;
	if (w < 3)
		w = 3;
	if (h < 3)
		h = 3;
	n->buf = calloc(w * h, sizeof(struct cell));
	if (!n->buf) {
		free(n);
		return 0;
	}
	n->w = w, n->h = h;
	n->x = x < 0 ? (tui_cols - w) / 2 : x;
	n->y = y < 0 ? (tui_rows - h) / 2 : y;
	n->style = style;
	n->off = (style & 3) != TW_NONE;
	n->at = tui_colors.window;
	if (title)
		strncpy(n->title, title, sizeof n->title - 1);
	blank(n->buf, w * h, ' ', n->at);
	frame(n);
	n->below = topw;
	if (topw)
		topw->above = n;
	else
		bottom = n;
	topw = n;
	return n;
}

static void unlinkw(tui_win *w)
{
	if (w->below)
		w->below->above = w->above;
	else
		bottom = w->above;
	if (w->above)
		w->above->below = w->below;
	else
		topw = w->below;
	w->above = w->below = 0;
}

void tui_close(tui_win *w)
{
	if (!w)
		return;
	unlinkw(w);
	free(w->buf);
	free(w);
}

void tui_raise(tui_win *w)
{
	if (w == topw)
		return;
	unlinkw(w);
	w->below = topw;
	if (topw)
		topw->above = w;
	else
		bottom = w;
	topw = w;
}

void tui_move(tui_win *w, int x, int y)
{
	w->x = x, w->y = y;
}
void tui_retitle(tui_win *w, const char *t)
{
	strncpy(w->title, t, sizeof w->title - 1);
	w->title[sizeof w->title - 1] = 0;
	frame(w);
}
void tui_setattr(tui_win *w, int at)
{
	w->at = at;
}
int tui_width(tui_win *w)
{
	return w->w - 2 * w->off;
}
int tui_height(tui_win *w)
{
	return w->h - 2 * w->off;
}
tui_win *tui_top(void)
{
	return topw;
}

static void wput(tui_win *w, int x, int y, int ch, int at)
{
	if (x < 0 || y < 0 || x >= w->w - 2 * w->off || y >= w->h - 2 * w->off)
		return;
	x += w->off, y += w->off;
	w->buf[y * w->w + x].ch = ch ? ch : ' ';
	w->buf[y * w->w + x].at = at < 0 ? w->at : at;
}

void tui_putc(tui_win *w, int x, int y, int ch, int at)
{
	wput(w, x, y, ch, at);
}

void tui_fill(tui_win *w, int x, int y, int cw, int ch_, int ch, int at)
{
	int i, j;
	for (j = 0; j < ch_; j++)
		for (i = 0; i < cw; i++)
			wput(w, x + i, y + j, ch, at);
}

void tui_clear(tui_win *w)
{
	tui_fill(w, 0, 0, w->w, w->h, ' ', -1);
}

void tui_puts(tui_win *w, int x, int y, const char *s, int at)
{
	for (; *s; s++)
		wput(w, x++, y, (unsigned char)*s, at);
}

void tui_printf(tui_win *w, int x, int y, int at, const char *fmt, ...)
{
	char b[160];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	tui_puts(w, x, y, b, at);
}

int tui_hotputs(tui_win *w, int x, int y, const char *s, int at, int hot)
{
	int h = 0, n = 0;
	for (; *s; s++)
		if (*s == '~')
			h = !h;
		else
			wput(w, x + n++, y, (unsigned char)*s, h ? hot : at);
	return n;
}

void tui_box(tui_win *w, int x, int y, int bw, int bh, const char *f, int at)
{
	int i;
	for (i = 1; i < bw - 1; i++)
		wput(w, x + i, y, f[1], at), wput(w, x + i, y + bh - 1, f[6], at);
	for (i = 1; i < bh - 1; i++)
		wput(w, x, y + i, f[3], at), wput(w, x + bw - 1, y + i, f[4], at);
	wput(w, x, y, f[0], at), wput(w, x + bw - 1, y, f[2], at);
	wput(w, x, y + bh - 1, f[5], at), wput(w, x + bw - 1, y + bh - 1, f[7], at);
}

void tui_hline(tui_win *w, int x, int y, int n, int at)
{
	tui_fill(w, x, y, n, 1, 0xc4, at);
}
void tui_vline(tui_win *w, int x, int y, int n, int at)
{
	tui_fill(w, x, y, 1, n, 0xb3, at);
}

void tui_progress(tui_win *w, int x, int y, int n, int pct)
{
	int k = pct <= 0 ? 0 : pct >= 100 ? n : n * pct / 100;
	tui_fill(w, x, y, k, 1, TCH_BLOCK, tui_colors.hot);
	tui_fill(w, x + k, y, n - k, 1, TCH_SHADE1, -1);
}

void tui_cursor(tui_win *w, int x, int y)
{
	w->cx = x, w->cy = y, w->curs = 1;
}
void tui_nocursor(void)
{
	tui_win *w;
	for (w = bottom; w; w = w->above)
		w->curs = 0;
}

/* ---- menus ---- */

static struct { int cmd; unsigned char set, clr; } ov[24];

static void ovset(int cmd, int flag, int on_)
{
	int i, f = -1;
	for (i = 0; i < 24; i++)
		if (ov[i].cmd == cmd && (ov[i].set | ov[i].clr))
			break;
		else if (!ov[i].cmd && !ov[i].set && !ov[i].clr && f < 0)
			f = i;
	if (i == 24 && (i = f) < 0)
		return;
	ov[i].cmd = cmd;
	if (on_)
		ov[i].set |= flag, ov[i].clr &= ~flag;
	else
		ov[i].clr |= flag, ov[i].set &= ~flag;
}
void tui_menuenable(int cmd, int on_)
{
	ovset(cmd, TI_DISABLED, !on_);
}
void tui_menucheck(int cmd, int on_)
{
	ovset(cmd, TI_CHECK, on_);
}
static int iflags(const struct tui_item *it)
{
	int i, f = it->flags;
	for (i = 0; i < 24; i++)
		if (ov[i].cmd == it->cmd && (ov[i].set | ov[i].clr))
			f = (f | ov[i].set) & ~ov[i].clr;
	return f;
}
static int sep(const struct tui_item *it)
{
	return it->text[0] == '-' && !it->text[1];
}
static int choosable(const struct tui_item *it)
{
	return !sep(it) && !(iflags(it) & (TI_DISABLED | TI_HEAD));
}

void tui_menubar(const struct tui_menu *m, int n)
{
	mbar = n ? m : 0;
	nbar = n;
	bar_act = -1;
	barlayout();
}
void tui_status(const char *s)
{
	statline = s;
}

#define MAXCOL 4
struct pm {
	const struct tui_item *it;
	int n, ncol, cs[MAXCOL + 1], colx[MAXCOL], colw[MAXCOL], chk;
};

static void pmlayout(struct pm *p)
{
	int i, c = 0, k, wd;
	char b[16];
	p->cs[0] = 0;
	p->ncol = 1;
	for (i = 0; i < p->n; i++) {
		if (iflags(&p->it[i]) & TI_CHECK)
			p->chk = 1;
		if (i && (p->it[i].flags & TI_COLUMN) && p->ncol < MAXCOL)
			p->cs[p->ncol++] = i;
	}
	p->cs[p->ncol] = p->n;
	for (c = 0, k = 0; c < p->ncol; c++) {
		int mw = 0;
		for (i = p->cs[c]; i < p->cs[c + 1]; i++) {
			wd = sep(&p->it[i]) ? 0 : hotlen(p->it[i].text) + (p->chk ? 2 : 0);
			if (iflags(&p->it[i]) & TI_HEAD)
				wd += 4;
			if (p->it[i].key)
				wd += 3 + strlen(tui_keyname(p->it[i].key, b));
			if (wd > mw)
				mw = wd;
		}
		p->colw[c] = mw + 2;
		p->colx[c] = k;
		k += p->colw[c];
	}
}

static void pmdraw(tui_win *w, struct pm *p, int sel)
{
	struct tui_theme *t = &tui_colors;
	int c, i, r, at, hot, x, f;
	char b[16];
	tui_clear(w);
	for (c = 0; c < p->ncol; c++)
		for (i = p->cs[c], r = 0; i < p->cs[c + 1]; i++, r++) {
			const struct tui_item *it = &p->it[i];
			x = p->colx[c];
			f = iflags(it);
			if (sep(it)) {
				tui_hline(w, x, r, p->colw[c], t->frame);
				continue;
			}
			if (f & TI_HEAD) {
				tui_fill(w, x, r, p->colw[c], 1, 0xc4, t->menuhead);
				tui_putc(w, x, r, 0xc4, t->menuhead);
				tui_hotputs(w, x + 2, r, it->text, t->menuhead, t->menuhead);
				tui_putc(w, x + 1, r, ' ', t->menuhead);
				tui_putc(w, x + 2 + hotlen(it->text), r, ' ', t->menuhead);
				continue;
			}
			at = i == sel ? t->menusel : (f & TI_DISABLED) ? t->menudim : t->menu;
			hot = i == sel ? t->menuselhot : (f & TI_DISABLED) ? t->menudim : t->menuhot;
			tui_fill(w, x, r, p->colw[c], 1, ' ', at);
			if (f & TI_CHECK)
				tui_putc(w, x + 1, r, 0xfb, at);
			tui_hotputs(w, x + 1 + (p->chk ? 2 : 0), r, it->text, at, hot);
			if (it->key) {
				tui_keyname(it->key, b);
				tui_puts(w, x + p->colw[c] - 1 - (int)strlen(b), r, b, at);
			}
		}
}

static int pmnext(struct pm *p, int c, int from, int dir)	/* the next choosable in column c; -1: none */
{
	int i;
	for (i = from + dir; i >= p->cs[c] && i < p->cs[c + 1]; i += dir)
		if (choosable(&p->it[i]))
			return i;
	return -1;
}

/* nav: arrows past the edge are for the bar.  -1: Esc; -2, -3: to the left, to the right. */
static int pmrun(int x, int y, const char *title, const struct tui_item *it, int n, int nav)
{
	struct pm p;
	tui_win *w;
	int c, i, k, sel = -1, rows_ = 0, wd, r;

	memset(&p, 0, sizeof p);
	p.it = it, p.n = n;
	pmlayout(&p);
	for (c = 0; c < p.ncol; c++)
		if (p.cs[c + 1] - p.cs[c] > rows_)
			rows_ = p.cs[c + 1] - p.cs[c];
	wd = 0;
	for (c = 0; c < p.ncol; c++)
		wd += p.colw[c];
	if (title && (int)strlen(title) + 4 > wd)
		wd = strlen(title) + 4;
	if (x >= 0 && x + wd + 2 > tui_cols)
		x = tui_cols - wd - 2;
	if (y >= 0 && y + rows_ + 2 > tui_rows - 1)
		y = tui_rows - rows_ - 3;
	if (!(w = tui_window(x, y, wd + 2, rows_ + 2, title, TW_SINGLE | TW_SHADOW)))
		return -1;
	w->at = tui_colors.menu;
	for (i = 0; i < n; i++)
		if (choosable(&it[i]) && (sel < 0 || (iflags(&it[i]) & TI_DEFAULT)))
			sel = i;
	for (;;) {
		pmdraw(w, &p, sel);
		tui_refresh();
		k = tui_getkey(-1);
		for (c = 0; c < p.ncol && !(sel >= p.cs[c] && sel < p.cs[c + 1]); c++)
			;
		if (k < 0 || k == TK_ESC) {
			r = -1;
			break;
		}
		if (k == '\n' && sel >= 0) {
			r = it[sel].cmd;
			break;
		}
		if (k == TK_UP && sel >= 0 && (i = pmnext(&p, c, sel, -1)) >= 0)
			sel = i;
		else if (k == TK_DOWN && sel >= 0 && (i = pmnext(&p, c, sel, 1)) >= 0)
			sel = i;
		else if (k == TK_UP || k == TK_DOWN) {	/* round the column */
			i = k == TK_UP ? p.cs[c + 1] : p.cs[c] - 1;
			if ((i = pmnext(&p, c, i, k == TK_UP ? -1 : 1)) >= 0)
				sel = i;
		} else if (k == TK_HOME && (i = pmnext(&p, c, p.cs[c] - 1, 1)) >= 0)
			sel = i;
		else if (k == TK_END && (i = pmnext(&p, c, p.cs[c + 1], -1)) >= 0)
			sel = i;
		else if (k == TK_LEFT || k == TK_RIGHT) {
			int d = k == TK_LEFT ? -1 : 1, rw = sel - p.cs[c];
			if (c + d < 0 || c + d >= p.ncol) {
				if (nav) {
					r = d < 0 ? -2 : -3;
					break;
				}
				continue;
			}
			i = p.cs[c + d] + rw;
			if (i >= p.cs[c + d + 1])
				i = p.cs[c + d + 1] - 1;
			if (!choosable(&it[i]) && (i = pmnext(&p, c + d, i, 1)) < 0 &&
			    (i = pmnext(&p, c + d, p.cs[c + d + 1], -1)) < 0)
				continue;
			sel = i;
		} else if (k > ' ' && k < 0x7f) {
			if (k >= 'A' && k <= 'Z')
				k |= 040;
			for (i = 0; i < n; i++)
				if (choosable(&it[i]) && hotof(it[i].text) == k)
					break;
			if (i < n) {
				sel = i;
				pmdraw(w, &p, sel);
				tui_refresh();
				r = it[i].cmd;
				break;
			}
		}
	}
	tui_close(w);
	return r;
}

int tui_popup(int x, int y, const char *title, const struct tui_item *it, int n)
{
	return pmrun(x, y, title, it, n, 0);
}

static int barrun(int i)
{
	int r;
	for (;;) {
		bar_act = i;
		r = pmrun(px[i] - 1, 1, 0, mbar[i].items, mbar[i].n, 1);
		if (r == -2)
			i = (i + nbar - 1) % nbar;
		else if (r == -3)
			i = (i + 1) % nbar;
		else
			break;
	}
	bar_act = -1;
	return r;
}

int tui_event(long ms)
{
	int k, i, j, r;
	for (;;) {
		tui_refresh();
		k = tui_getkey(ms);
		if (k == TK_CTRL('l')) {
			tui_redraw();
			continue;
		}
		if (!mbar || k < 0)
			return k;
		if (k == TK_F(10)) {
			r = barrun(0);
			return r >= 0 ? TK_CMD + r : TK_NONE;
		}
		if (k >= 0x200 && k < 0x300)
			for (i = 0; i < nbar && i < 16; i++)
				if (hotof(mbar[i].title) == (k & 0xff)) {
					r = barrun(i);
					return r >= 0 ? TK_CMD + r : TK_NONE;
				}
		for (i = 0; i < nbar; i++)
			for (j = 0; j < mbar[i].n; j++)
				if (mbar[i].items[j].key == k && choosable(&mbar[i].items[j]))
					return TK_CMD + mbar[i].items[j].cmd;
		return k;
	}
}

/* ---- a scroll bar ---- */

void tui_sbar(tui_win *win, int x, int h, int first, int page, int all)
{
	int t, th;
	tui_putc(win, x, 0, TCH_UP, tui_colors.frame);
	tui_putc(win, x, h - 1, TCH_DOWN, tui_colors.frame);
	tui_fill(win, x, 1, 1, h - 2, TCH_SHADE1, tui_colors.frame);
	if (all <= page || h < 4)
		return;
	th = (h - 2) * page / all;
	if (th < 1)
		th = 1;
	t = (h - 2 - th) * first / (all - page);
	tui_fill(win, x, 1 + t, 1, th, TCH_BLOCK, tui_colors.frame);
}

