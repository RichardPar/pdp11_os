/* tui: the text viewer. */
#include <libc.h>
#include <tui.h>

extern void tui_sbar(tui_win *, int, int, int, int, int);

/* ---- text ---- */

void tui_view(const char *title, const char *text)
{
	tui_win *win;
	const char **ln;
	int n = 1, i, k, first = 0, vis, w, h, x;
	const char *p;

	for (p = text; *p; p++)
		n += *p == '\n';
	if (!(ln = malloc(n * sizeof *ln)))
		return;
	ln[0] = text;
	for (i = 1, p = text; *p; p++)
		if (*p == '\n' && p[1])
			ln[i++] = p + 1;
	n = i;
	w = tui_cols - 4;
	h = tui_rows - 4;
	if (!(win = tui_window(-1, -1, w, h, title, TW_DOUBLE | TW_SHADOW))) {
		free(ln);
		return;
	}
	vis = tui_height(win);
	for (;;) {
		tui_clear(win);
		for (i = 0; i < vis && first + i < n; i++)
			for (p = ln[first + i], x = 0; *p && *p != '\n' && x < tui_width(win) - 2; p++, x++)
				tui_putc(win, x, i, (unsigned char)*p >= ' ' ? (unsigned char)*p : ' ', -1);
		tui_sbar(win, tui_width(win) - 1, vis, first, vis, n);
		tui_refresh();
		k = tui_getkey(-1);
		if (k < 0 || k == TK_ESC || k == 'q' || k == 'Q' || k == '\n')
			break;
		if (k == TK_UP && first)
			first--;
		else if (k == TK_DOWN && first + vis < n)
			first++;
		else if (k == TK_PGUP)
			first = first > vis ? first - vis : 0;
		else if (k == TK_PGDN || k == ' ')
			first = first + 2 * vis <= n ? first + vis : n > vis ? n - vis : 0;
		else if (k == TK_HOME)
			first = 0;
		else if (k == TK_END)
			first = n > vis ? n - vis : 0;
	}
	tui_close(win);
	free(ln);
}
