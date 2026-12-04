/* What xfilemanager, xviewer and xedit share: one window, its colours and
 * 6 by 13 text, a row of buttons and a scroll bar. */
#ifndef XUI_H
#define XUI_H
#include <xlib.h>

enum { C_BG, C_PANEL, C_SEL, C_PINK, C_TEXT, C_DIM, C_HOT, C_PAPER, C_STRIPE, NCOLOR };

#define UI_CW 6			/* a character */
#define UI_TOOL 34		/* the height of the buttons' strip */
#define UI_BW 82		/* a button */
#define UI_COLS 100		/* the most ui_say pads to */

extern struct xdisplay ui_d;
extern XID ui_win;

/* display, or $DISPLAY if 0.  Exits with a message if it cannot. */
void ui_open(const char *display, const char *title, int w, int h);
void ui_fill(int colour, int x, int y, int w, int h);
/* text at baseline y, padded with spaces to width characters */
void ui_say(int fg, int bg, int x, int y, int width, const char *s);
void ui_buttons(const char *const *names, int n, int width);
int ui_button(int x, int y, int n);	/* which was clicked, or -1 */
/* a bar showing page of all, from first */
void ui_scrollbar(int x, int y, int h, long first, int page, long all);
#endif
