/* tui: the dialogs: message box, input field, list, text viewer.  See include/tui.h. */
#include <libc.h>
#include <tui.h>

static int clampw(int w)
{
	return w > tui_cols - 4 ? tui_cols - 4 : w;
}

/* ---- message box ---- */

int tui_msgbox(const char *title, const char *text, int buttons)
{
	static const char *const lab[] = {"", "~O~K", "~C~ancel", "~Y~es", "~N~o"};
	int set[3], nb, i, k, lines = 0, maxw = 0, bw = 0, w, h, sel = 0, r;
	const char *p, *e;
	tui_win *win;
	int cx;

	switch (buttons) {
	case TB_OKCANCEL: set[0] = 1, set[1] = 2, nb = 2; break;
	case TB_YESNO: set[0] = 3, set[1] = 4, nb = 2; break;
	case TB_YESNOCANCEL: set[0] = 3, set[1] = 4, set[2] = 2, nb = 3; break;
	default: set[0] = 1, nb = 1;
	}
	for (p = text; *p; p = *e ? e + 1 : e) {
		e = strchr(p, '\n');
		if (!e)
			e = p + strlen(p);
		if (e - p > maxw)
			maxw = e - p;
		lines++;
	}
	for (i = 0; i < nb; i++)
		bw += strlen(lab[set[i]]) - 2 + 4 + (i ? 2 : 0);
	w = clampw((maxw > bw ? maxw : bw) + 6);
	if (title && (int)strlen(title) + 8 > w)
		w = clampw(strlen(title) + 8);
	h = lines + 6;
	win = tui_window(-1, -1, w, h, title, TW_DOUBLE | TW_SHADOW);
	if (!win)
		return TR_CANCEL;
	for (;;) {
		tui_clear(win);
		for (i = 0, p = text; *p; i++, p = *e ? e + 1 : e) {
			char b[100];
			int n;
			e = strchr(p, '\n');
			if (!e)
				e = p + strlen(p);
			n = e - p > (int)sizeof b - 1 ? (int)sizeof b - 1 : e - p;
			memcpy(b, p, n);
			b[n] = 0;
			tui_puts(win, (tui_width(win) - n) / 2, 1 + i, b, -1);
		}
		cx = (tui_width(win) - bw) / 2;
		for (i = 0; i < nb; i++) {
			int a = i == sel ? tui_colors.buttonsel : tui_colors.button;
			int hx = i == sel ? tui_colors.buttonsel : tui_colors.buttonhot;
			int lw = strlen(lab[set[i]]) - 2 + 4;
			tui_fill(win, cx, lines + 2, lw, 1, ' ', a);
			tui_hotputs(win, cx + 2, lines + 2, lab[set[i]], a, hx);
			cx += lw + 2;
		}
		tui_refresh();
		k = tui_getkey(-1);
		if (k < 0) {
			r = TR_CANCEL;
			break;
		}
		if (k == TK_LEFT || k == TK_BTAB)
			sel = (sel + nb - 1) % nb;
		else if (k == TK_RIGHT || k == '\t')
			sel = (sel + 1) % nb;
		else if (k == '\n') {
			r = set[sel] == 1 ? TR_OK : set[sel] == 2 ? TR_CANCEL : set[sel] == 3 ? TR_YES : TR_NO;
			break;
		} else if (k == TK_ESC) {
			r = buttons == TB_YESNO ? TR_NO : buttons == TB_OK ? TR_OK : TR_CANCEL;
			break;
		} else if (k < 0x100) {
			if (k >= 'A' && k <= 'Z')
				k |= 040;
			r = -1;
			for (i = 0; i < nb; i++)
				if ((lab[set[i]][1] | 040) == k)
					r = set[i];
			if (r >= 0) {
				r = r == 1 ? TR_OK : r == 2 ? TR_CANCEL : r == 3 ? TR_YES : TR_NO;
				break;
			}
		}
	}
	tui_close(win);
	return r;
}

/* ---- input ---- */

int tui_input(const char *title, const char *prompt, char *buf, int max)
{
	return tui_inputf(title, prompt, buf, max, 0);
}

int tui_inputf(const char *title, const char *prompt, char *buf, int max, int flags)
{
	tui_win *win;
	int w, fw, len = strlen(buf), at = len, off = 0, k, r;

	w = clampw((int)strlen(prompt) + 6 > 44 ? (int)strlen(prompt) + 6 : 44);
	if (title && (int)strlen(title) + 8 > w)
		w = clampw(strlen(title) + 8);
	if (!(win = tui_window(-1, -1, w, 6, title, TW_DOUBLE | TW_SHADOW)))
		return 0;
	fw = tui_width(win) - 2;
	if (fw > max - 1)
		fw = max - 1;
	for (;;) {
		if (at < off)
			off = at;
		if (at >= off + fw)
			off = at - fw + 1;
		tui_clear(win);
		tui_puts(win, 1, 0, prompt, tui_colors.hot);
		tui_fill(win, 1, 1, fw, 1, ' ', tui_colors.input);
		for (k = 0; k < fw && off + k < len; k++)
			tui_putc(win, 1 + k, 1, flags & TF_HIDE ? '*' : (unsigned char)buf[off + k], tui_colors.input);
		tui_puts(win, 1, 2, "Enter accepts   Esc cancels", tui_colors.menudim);
		tui_cursor(win, 1 + at - off, 1);
		tui_refresh();
		k = tui_getkey(-1);
		if (k < 0 || k == TK_ESC) {
			r = 0;
			break;
		}
		if (k == '\n') {
			r = 1;
			break;
		}
		if (k == TK_LEFT && at)
			at--;
		else if (k == TK_RIGHT && at < len)
			at++;
		else if (k == TK_HOME || k == TK_CTRL('a'))
			at = 0;
		else if (k == TK_END || k == TK_CTRL('e'))
			at = len;
		else if (k == TK_BKSP && at) {
			memmove(buf + at - 1, buf + at, len - at + 1);
			at--, len--;
		} else if ((k == TK_DEL || k == TK_CTRL('d')) && at < len) {
			memmove(buf + at, buf + at + 1, len - at);
			len--;
		} else if (k == TK_CTRL('u'))
			buf[0] = 0, len = at = 0;
		else if (k >= ' ' && k < 0x7f && len < max - 1) {
			memmove(buf + at + 1, buf + at, len - at + 1);
			buf[at++] = k;
			len++;
		}
	}
	tui_nocursor();
	tui_close(win);
	return r;
}

/* ---- a scroll bar ---- */

static void sbar(tui_win *win, int x, int h, int first, int page, int all)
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

/* ---- list ---- */

int tui_pick(const char *title, const char *const *items, int n, int sel)
{
	tui_win *win;
	int w = 0, h, vis, first = 0, i, k, r, len;

	if (n <= 0)
		return -1;
	for (i = 0; i < n; i++)
		if ((len = strlen(items[i])) > w)
			w = len;
	if (title && (int)strlen(title) > w)
		w = strlen(title);
	vis = n > tui_rows - 6 ? tui_rows - 6 : n;
	w = clampw(w + 6);
	h = vis + 2;
	if (sel < 0 || sel >= n)
		sel = 0;
	if (!(win = tui_window(-1, -1, w, h, title, TW_SINGLE | TW_SHADOW)))
		return -1;
	for (;;) {
		if (sel < first)
			first = sel;
		if (sel >= first + vis)
			first = sel - vis + 1;
		tui_clear(win);
		for (i = 0; i < vis; i++) {
			int at = first + i == sel ? tui_colors.menusel : tui_colors.menu;
			tui_fill(win, 0, i, tui_width(win) - 1, 1, ' ', at);
			tui_puts(win, 1, i, items[first + i], at);
		}
		if (n > vis)
			sbar(win, tui_width(win) - 1, vis, first, vis, n);
		tui_refresh();
		k = tui_getkey(-1);
		if (k < 0 || k == TK_ESC) {
			r = -1;
			break;
		}
		if (k == '\n') {
			r = sel;
			break;
		}
		if (k == TK_UP && sel)
			sel--;
		else if (k == TK_DOWN && sel < n - 1)
			sel++;
		else if (k == TK_HOME)
			sel = 0;
		else if (k == TK_END)
			sel = n - 1;
		else if (k == TK_PGUP)
			sel = sel > vis ? sel - vis : 0;
		else if (k == TK_PGDN)
			sel = sel + vis < n ? sel + vis : n - 1;
		else if (k > ' ' && k < 0x7f) {	/* the next that starts with it */
			for (i = 1; i <= n; i++) {
				const char *s = items[(sel + i) % n];
				if ((*s | 040) == (k | 040)) {
					sel = (sel + i) % n;
					break;
				}
			}
		}
	}
	tui_close(win);
	return r;
}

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
		sbar(win, tui_width(win) - 1, vis, first, vis, n);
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
