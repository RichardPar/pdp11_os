/* A very small X11 client library: the protocol spoken directly, over
 * DECnet, for the few things the programs here draw.  Not Xlib. */
#ifndef XLIB_H
#define XLIB_H
#include <libc.h>

typedef unsigned long XID;		/* windows, contexts, atoms, pixels */

struct xdisplay {
	int fd;
	XID root, black, white, cmap;
	XID idbase, idnext;
	u16 seq;
	u8 minkey, maxkey;
};

struct xfont {
	XID id;
	int width, ascent, height;
};

/* event types */
#define X_KeyPress 2
#define X_ButtonPress 4
#define X_MotionNotify 6
#define X_LeaveNotify 8
#define X_Expose 12
#define X_ConfigureNotify 22
#define X_ClientMessage 33

#define X_Shift 1
#define X_Lock 2
#define X_Control 4

struct xevent {
	int type;
	int width, height;	/* ConfigureNotify */
	int count;		/* Expose: how many more follow */
	int code;		/* KeyPress, ButtonPress: which */
	int state;		/* KeyPress: modifiers, X_Shift etc. */
	int x, y;		/* ButtonPress, MotionNotify: where */
	unsigned long time;	/* ButtonPress: the server's, in ms */
	int closed;		/* ClientMessage: the window is to be closed */
};

/* display: "NODE::n".  These exit with a message if the display is lost. */
void xopen(struct xdisplay *, const char *display);
XID xcolor(struct xdisplay *, unsigned r, unsigned g, unsigned b, XID fallback);
XID xwindow(struct xdisplay *, int w, int h, XID background, const char *title);
XID xgc(struct xdisplay *, XID win, XID foreground, int linewidth);
void xclear(struct xdisplay *, XID win);
/* Also report the pointer moving in the window, and leaving it. */
void xpointer(struct xdisplay *, XID win);
void xlines(struct xdisplay *, XID win, XID gc, const short *xy, int nsegments);
void xpolygon(struct xdisplay *, XID win, XID gc, const short *xy, int npoints);
void xflush(struct xdisplay *);
/* Change a context's colours; filled rectangles and circles. */
void xcolors(struct xdisplay *, XID gc, XID foreground, XID background);
void xfill(struct xdisplay *, XID win, XID gc, int x, int y, int w, int h);
void xdisc(struct xdisplay *, XID win, XID gc, int x, int y, int diameter);
/* The sine of i sixtieths of a turn, 16384 for one. */
int xsin60(int i);
/* A server font, assumed to be of one width, and text in it. */
void xfont(struct xdisplay *, struct xfont *, const char *name);
XID xtextgc(struct xdisplay *, XID win, XID foreground, XID background, struct xfont *);
void xtext(struct xdisplay *, XID win, XID gc, int x, int y, const char *s, int n);
/* The keyboard: read its map once, before making windows; then the keysym
 * of a KeyPress.  Latin-1 characters are their own keysyms. */
void xkeymap(struct xdisplay *);
unsigned xkeysym(struct xdisplay *, int code, int state);
/* The next event, waiting at most ms (-1: for ever).  0 if none came. */
int xnext(struct xdisplay *, struct xevent *, int ms);
#endif
