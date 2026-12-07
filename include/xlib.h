/**
 * @file xlib.h
 * @brief A very small X11 client library.
 *
 * The protocol is spoken directly, over DECnet, for the few things the
 * programs here draw.  Not Xlib.  Requests are queued and sent by xflush()
 * (which xnext() calls), so draw as much as you like between events.
 */
#ifndef XLIB_H
#define XLIB_H
#include <libc.h>

typedef unsigned long XID;		/* windows, contexts, atoms, pixels */

/** One connection to a server.  Fill it in with xopen(). */
struct xdisplay {
	int fd;				/* the DECnet link */
	XID root, black, white, cmap;
	XID idbase, idnext;		/* ids we may make: base | ++next */
	u16 seq;
	u8 minkey, maxkey;		/* range of keycodes, for xkeymap() */
};

/** A font as xfont() found it.  width is of the widest glyph. */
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

/** What xnext() returns.  Only the fields named for the type are set. */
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

/**
 * @name Connection and drawing
 * These exit with a message if the display is lost, so there is nothing to
 * check on return.
 * @{
 */
/** @brief Connect to display "NODE::n" (object X$Xn on that DECnet node) and do the setup. */
void xopen(struct xdisplay *, const char *display);
/**
 * @brief Allocate a colour, 16 bits a channel.
 * @param fallback  returned if the server's colour map is full
 * @return the pixel value
 */
XID xcolor(struct xdisplay *, unsigned r, unsigned g, unsigned b, XID fallback);
/**
 * @brief Create, title and map a top level window.
 *
 * Asks the window manager to send a ClientMessage rather than kill the
 * connection when it is closed: see struct xevent.closed.
 */
XID xwindow(struct xdisplay *, int w, int h, XID background, const char *title);
/** @brief A graphics context for lines: round ends, given width (0 is the fast thin line). */
XID xgc(struct xdisplay *, XID win, XID foreground, int linewidth);
/** @brief Clear a window to its background. */
void xclear(struct xdisplay *, XID win);
/** @brief Also report the pointer moving in the window, and leaving it. */
void xpointer(struct xdisplay *, XID win);
/** @brief Draw unconnected segments; xy is x1,y1,x2,y2 for each. */
void xlines(struct xdisplay *, XID win, XID gc, const short *xy, int nsegments);
/** @brief Fill a polygon of npoints vertices, xy is x,y for each. */
void xpolygon(struct xdisplay *, XID win, XID gc, const short *xy, int npoints);
/** @brief Send what has been queued. */
void xflush(struct xdisplay *);
/** @brief Change a context's colours. */
void xcolors(struct xdisplay *, XID gc, XID foreground, XID background);
/** @brief A filled rectangle. */
void xfill(struct xdisplay *, XID win, XID gc, int x, int y, int w, int h);
/** @brief A filled circle, x and y being the corner of its bounding box. */
void xdisc(struct xdisplay *, XID win, XID gc, int x, int y, int diameter);
/** @brief The sine of i sixtieths of a turn, 16384 for one.  For clock hands: no FPU needed. */
int xsin60(int i);
/** @brief Open a server font, assumed to be of one width, and measure it. */
void xfont(struct xdisplay *, struct xfont *, const char *name);
/** @brief A context for text in a font, painting its own background. */
XID xtextgc(struct xdisplay *, XID win, XID foreground, XID background, struct xfont *);
/** @brief Draw n (at most 255) characters, y being the baseline. */
void xtext(struct xdisplay *, XID win, XID gc, int x, int y, const char *s, int n);
/**
 * @brief Read the keyboard map.  Do this once, before making windows.
 */
void xkeymap(struct xdisplay *);
/**
 * @brief The keysym of a KeyPress's code, given its state.
 *
 * Latin-1 characters are their own keysyms.
 */
unsigned xkeysym(struct xdisplay *, int code, int state);
/** @} */
/**
 * @brief The next event, waiting at most ms (-1: for ever).
 * @return 1 and *e filled in, or 0 if none came.
 */
int xnext(struct xdisplay *, struct xevent *, int ms);
#endif
