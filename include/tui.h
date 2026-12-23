/* tui: a text-mode windowing toolkit: windows with frames and shadows, a menu
 * bar with pull-down and multi-column menus, message boxes, input fields, lists
 * and a status line, in the manner of the DOS toolkits.  See docs/tui.md.
 *
 *	#include <tui.h>
 *	tui_init(0);
 *	tui_menubar(bar, nbar);
 *	for (;;) { k = tui_event(-1); ... }
 *	tui_end();
 *
 * Link with libtui.a.  The screen is kept in memory and only what changed is
 * sent (tui_refresh); the widgets that wait for a key (tui_popup, tui_msgbox,
 * tui_input, tui_pick, tui_view) refresh for themselves.
 *
 * Characters are the PC's (code page 437): the line, block and arrow
 * characters below are sent as what the terminal can show (see tui_charset).
 * Colours are the PC's 16: an attribute is TUI_ATTR(foreground, background),
 * the foreground 0 to 15 and the background 0 to 7.
 */
#ifndef TUI_H
#define TUI_H

/* ---- colours and characters ---- */
enum { TC_BLACK, TC_BLUE, TC_GREEN, TC_CYAN, TC_RED, TC_MAGENTA, TC_BROWN, TC_GRAY,
       TC_DGRAY, TC_LBLUE, TC_LGREEN, TC_LCYAN, TC_LRED, TC_LMAGENTA, TC_YELLOW, TC_WHITE };
#define TUI_ATTR(fg, bg) ((unsigned char)(((bg) << 4) | (fg)))

#define TCH_SHADE1 0xb0			/* the light, medium and dark hatching */
#define TCH_SHADE2 0xb1
#define TCH_SHADE3 0xb2
#define TCH_BLOCK 0xdb
#define TCH_UP 0x18			/* arrows */
#define TCH_DOWN 0x19
#define TCH_RIGHT 0x1a
#define TCH_LEFT 0x1b
#define TCH_BULLET 0xfe

/* the frames: what the window styles use, for your own drawing too */
#define TUI_FRAME_SINGLE "\332\304\277\263\263\300\304\331"	/* corners and edges: nw n ne w e sw s se */
#define TUI_FRAME_DOUBLE "\311\315\273\272\272\310\315\274"

/* ---- keys ---- */
#define TK_UP 0x101
#define TK_DOWN 0x102
#define TK_RIGHT 0x103
#define TK_LEFT 0x104
#define TK_HOME 0x105
#define TK_END 0x106
#define TK_PGUP 0x107
#define TK_PGDN 0x108
#define TK_INS 0x109
#define TK_DEL 0x10a
#define TK_BTAB 0x10b			/* shift-tab */
#define TK_F(n) (0x110 + (n))		/* F1 to F12 */
#define TK_NONE 0x1ff			/* tui_getkey: the time passed */
#define TK_ALT(c) (0x200 + ((c) & 0xff))	/* alt and a letter (a small one) */
#define TK_CTRL(c) ((c) & 31)
#define TK_ENTER '\n'
#define TK_ESC 033
#define TK_TAB '\t'
#define TK_BKSP 0177			/* and ^H: tui_getkey returns both as this */
#define TK_CMD 0x1000			/* tui_event: a menu command, TK_CMD + its number */

/* ---- the colours of everything ---- */
struct tui_theme {
	unsigned char
	    desktop,			/* the background pattern */
	    bar, barhot, barsel, barselhot,	/* the menu bar: normal, its letter, chosen */
	    menu, menuhot, menusel, menuselhot, menudim, menuhead,	/* pop-up menus */
	    window, frame, title,	/* an ordinary window */
	    text, hot, input, inputsel,	/* its contents; hot: a highlighted word or letter */
	    button, buttonhot, buttonsel,
	    status, statushot,
	    shadow;
};
extern struct tui_theme tui_colors;
void tui_theme_dark(void);		/* the default: black, light text, cyan frames */
void tui_theme_blue(void);		/* as in the old toolkits: blue windows */
void tui_theme_mono(void);		/* for a terminal with no colour, or if you prefer */

/* ---- the screen ---- */
extern int tui_rows, tui_cols;
#define TUI_NOCOLOR 1			/* tui_init: use tui_theme_mono */
int tui_init(int flags);		/* 0; -1 if this is not a terminal */
void tui_end(void);			/* also done by exit() */
void tui_suspend(void), tui_resume(void);	/* the terminal as it was, to run another program, and back */
enum { TUI_ASCII, TUI_437, TUI_UTF8, TUI_ACS };
void tui_charset(int cs);		/* what the terminal shows; the default is TUI_ACS (the DEC line
					   drawing, on a 7-bit link too), or $TUI_CHARS: ascii, 437, utf8, acs */
void tui_desktop(int ch, int attr);	/* the pattern behind the windows */
void tui_refresh(void);			/* send what changed */
void tui_redraw(void);			/* send it all (^L) */
void tui_beep(void);

/* ---- keys ---- */
int tui_getkey(long ms);		/* a key, or TK_NONE after ms; -1 to wait for ever; -2 on end of file */
int tui_event(long ms);			/* as tui_getkey, but a menu command comes back as TK_CMD + number:
					   F10 and alt-letters open the menu bar, and the shortcut keys in
					   it are looked for; refreshes first */
const char *tui_keyname(int key, char *buf);	/* "F3", "^O", "Alt-X" */

/* ---- windows ---- */
typedef struct tui_win tui_win;
#define TW_NONE 0			/* no frame */
#define TW_SINGLE 1
#define TW_DOUBLE 2
#define TW_SHADOW 4			/* a shadow, right and below */
#define TW_NOCLEAR 8
/* The frame is part of the size.  x and y are the top left, from 0.  x < 0 or y < 0: centred. */
tui_win *tui_window(int x, int y, int w, int h, const char *title, int style);
void tui_close(tui_win *);
void tui_raise(tui_win *);		/* to the top */
void tui_move(tui_win *, int x, int y);
void tui_retitle(tui_win *, const char *title);
void tui_setattr(tui_win *, int attr);	/* the attribute that puts and clear use: default tui_colors.text */
int tui_width(tui_win *), tui_height(tui_win *);	/* the inside */
tui_win *tui_top(void);

/* What follows draws inside the frame, x and y from 0; attr -1: the window's own. */
void tui_clear(tui_win *);
void tui_fill(tui_win *, int x, int y, int w, int h, int ch, int attr);
void tui_putc(tui_win *, int x, int y, int ch, int attr);
void tui_puts(tui_win *, int x, int y, const char *s, int attr);
void tui_printf(tui_win *, int x, int y, int attr, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
/* ~x~ in the string is x in the hot colour: "~F~ile".  The width on the screen without the ~ */
int tui_hotputs(tui_win *, int x, int y, const char *s, int attr, int hotattr);
void tui_box(tui_win *, int x, int y, int w, int h, const char *frame, int attr);	/* TUI_FRAME_* */
void tui_hline(tui_win *, int x, int y, int w, int attr);
void tui_vline(tui_win *, int x, int y, int h, int attr);
void tui_progress(tui_win *, int x, int y, int w, int percent);
void tui_cursor(tui_win *, int x, int y);	/* show the cursor there, while this is the top window */
void tui_nocursor(void);

/* ---- menus ---- */
struct tui_item {
	const char *text;		/* "~O~pen"; "-": a line */
	int cmd;			/* what tui_event and tui_popup return; 0 or more */
	int key;			/* a shortcut: TK_F(3), TK_CTRL('o'), TK_ALT('x'); 0: none */
	int flags;
};
#define TI_DISABLED 1			/* shown dim, not chosen */
#define TI_HEAD 2			/* a heading: shown, not chosen */
#define TI_COLUMN 4			/* a new column starts with this item */
#define TI_CHECK 8			/* a mark before it */
#define TI_DEFAULT 16			/* where the highlight starts */
#define TUI_SEP { "-", 0, 0, TI_DISABLED }

struct tui_menu {			/* a title in the bar, and what drops from it */
	const char *title;		/* "~F~ile" */
	const struct tui_item *items;
	int n;
};
void tui_menubar(const struct tui_menu *m, int n);	/* the bar on row 0; 0, 0: none */
void tui_status(const char *s);		/* the line at the bottom: "~F1~ Help  ~F10~ Menu"; 0: none */
void tui_menuenable(int cmd, int on);	/* items in the bar (not in a tui_popup) */
void tui_menucheck(int cmd, int on);
/* A menu of its own, with its top left at x, y (-1: centred): the command, or -1 for Esc.
 * With columns (TI_COLUMN) the arrows go between them, as in a table of choices. */
int tui_popup(int x, int y, const char *title, const struct tui_item *it, int n);

/* ---- the dialogs ---- */
#define TB_OK 1
#define TB_OKCANCEL 2
#define TB_YESNO 3
#define TB_YESNOCANCEL 4
enum { TR_CANCEL, TR_OK, TR_YES, TR_NO };
int tui_msgbox(const char *title, const char *text, int buttons);	/* text: lines with \n */
int tui_input(const char *title, const char *prompt, char *buf, int max);	/* 1; 0 for Esc */
#define TF_HIDE 1			/* stars: a password */
int tui_inputf(const char *title, const char *prompt, char *buf, int max, int flags);
int tui_pick(const char *title, const char *const *items, int n, int sel);	/* its number, or -1 */
void tui_view(const char *title, const char *text);	/* to read: arrows, PgUp, PgDn, Esc */

#endif
