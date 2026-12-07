/**
 * @file xui.c
 * @brief A few widgets on top of xlib, for the programs that want buttons
 *        and a scrollbar.  See <xui.h>.
 */
#include <xui.h>

struct xdisplay ui_d;
XID ui_win;
static struct xfont font;
static XID col[NCOLOR], gc, textgc;

static const unsigned rgb[NCOLOR][3] = {
	{ 0x16, 0x10, 0x17 }, { 0x4a, 0x13, 0x39 }, { 0x7a, 0x1f, 0x5c }, { 0xe3, 0x9b, 0xc4 },
	{ 0xf4, 0xf0, 0xea }, { 0x9d, 0x8a, 0x9c }, { 0xff, 0x6a, 0x3d }, { 0xc8, 0xbc, 0xc8 },
	{ 0x21, 0x18, 0x24 },
};

/**
 * @brief Open the display and the one window, with the palette and a 6x13 font.
 * @param display  "NODE::n", or 0 for $DISPLAY; exits with a message if neither
 */
void ui_open(const char *display, const char *title, int w, int h)
{
	int i;

	if (!display && !(display = getenv("DISPLAY"))) {
		fprintf(stderr, "give -d NODE::n or set DISPLAY\n");
		exit(2);
	}
	xopen(&ui_d, display);
	xfont(&ui_d, &font, "6x13");
	xkeymap(&ui_d);
	for (i = 0; i < NCOLOR; i++)
		col[i] = xcolor(&ui_d, rgb[i][0] * 257, rgb[i][1] * 257, rgb[i][2] * 257,
				i == C_TEXT || i == C_PINK || i == C_HOT || i == C_PAPER ?
				ui_d.white : ui_d.black);
	ui_win = xwindow(&ui_d, w, h, col[C_BG], title);
	gc = xgc(&ui_d, ui_win, col[C_TEXT], 0);
	textgc = xtextgc(&ui_d, ui_win, col[C_TEXT], col[C_BG], &font);
}

void ui_fill(int c, int x, int y, int w, int h)
{
	xcolors(&ui_d, gc, col[c], col[C_BG]);
	xfill(&ui_d, ui_win, gc, x, y, w, h);
}

/**
 * @brief Draw s in a field exactly width characters wide.
 *
 * Padded with blanks, cut if too long, and anything unprintable shown as ?,
 * so a field always repaints what was there before.
 */
void ui_say(int fg, int bg, int x, int y, int width, const char *s)
{
	char b[UI_COLS];
	int i, n = strlen(s);

	if (width > UI_COLS)
		width = UI_COLS;
	if (width <= 0)
		return;
	if (n > width)
		n = width;
	for (i = 0; i < n; i++)
		b[i] = s[i] >= ' ' && s[i] < 127 ? s[i] : '?';
	memset(b + n, ' ', width - n);
	xcolors(&ui_d, textgc, col[fg], col[bg]);
	xtext(&ui_d, ui_win, textgc, x, y, b, width);
}

#define BX(i) (6 + (i) * (UI_BW + 3))

/** @brief Draw the toolbar: a row of n buttons, each labelled and centred. */
void ui_buttons(const char *const *names, int n, int width)
{
	int i;

	ui_fill(C_PANEL, 0, 0, width, UI_TOOL);
	for (i = 0; i < n; i++) {
		ui_fill(C_SEL, BX(i), 6, UI_BW, 22);
		ui_fill(C_PINK, BX(i), 6, UI_BW, 2);
		ui_say(C_TEXT, C_SEL, BX(i) + (UI_BW - (int)strlen(names[i]) * UI_CW) / 2, 22,
		       strlen(names[i]), names[i]);
	}
}

/** @brief Which toolbar button, if any, is under a click at x,y.  -1 for none. */
int ui_button(int x, int y, int n)
{
	int i;

	if (y < 6 || y >= 28)
		return -1;
	for (i = 0; i < n; i++)
		if (x >= BX(i) && x < BX(i) + UI_BW)
			return i;
	return -1;
}

/**
 * @brief Draw a vertical scrollbar.
 * @param first  index of the top line shown
 * @param page   lines that fit
 * @param all    lines there are
 *
 * The thumb is never shorter than 12 pixels so it can still be grabbed.
 */
void ui_scrollbar(int x, int y, int h, long first, int page, long all)
{
	int at = 0, len = h;

	if (all > page) {
		len = (int)((long)h * page / all);
		if (len < 12)
			len = 12;
		at = (int)((h - len) * first / (all - page));
		if (at > h - len)
			at = h - len;
	}
	ui_fill(C_STRIPE, x, y, 10, h);
	ui_fill(C_SEL, x + 1, y + at, 8, len);
}
