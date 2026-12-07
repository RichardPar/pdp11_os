/**
 * @file xlib.c
 * @brief The X11 protocol, as much of it as <xlib.h> offers.
 *
 * We ask for the least significant byte first, but a long here is two
 * words, high word first, so every field is stored and fetched a byte at
 * a time (p16, p32, g16, g32).
 */
#include <xlib.h>
#include <poll.h>
#include <sys/socket.h>
#include <netdnet/dn.h>

static u8 out[2048];		/* a second's drawing, in few messages */
static int nout;
#define EVENTS 0x28005L		/* key, button, exposure, structure */

static XID wm_protocols, wm_delete;
static u16 keys[256][2];		/* unshifted and shifted, low 16 bits */

/* Say why and give up: a lost display cannot be recovered. */
static void die(const char *why)
{
	fprintf(stderr, "X: %s\n", why);
	exit(1);
}

static void p16(u8 *p, unsigned v) { p[0] = v; p[1] = v >> 8; }
static void p32(u8 *p, XID v) { p16(p, (unsigned)v); p16(p + 2, (unsigned)(v >> 16)); }
static unsigned g16(const u8 *p) { return p[0] | (unsigned)p[1] << 8; }
static XID g32(const u8 *p) { return g16(p) | (XID)g16(p + 2) << 16; }

/* The 2 KB buffer is written whole; a short write carries on. */
void xflush(struct xdisplay *d)
{
	int off = 0, n;
	while (off < nout) {
		if ((n = write(d->fd, out + off, nout - off)) <= 0)
			die(n ? strerror(errno) : "the link was closed");
		off += n;
	}
	nout = 0;
}

/* Room for a request of len bytes (a multiple of 4), zeroed, with the opcode
 * and length filled in; the caller adds the rest.  Counts the sequence number
 * the server will give its errors. */
static u8 *request(struct xdisplay *d, int opcode, int data, int len)
{
	u8 *p;
	if (len > (int)sizeof out)
		die("request too long");
	if (nout + len > (int)sizeof out)
		xflush(d);
	p = out + nout;
	nout += len;
	memset(p, 0, len);
	p[0] = opcode;
	p[1] = data;
	p16(p + 2, len / 4);
	d->seq++;
	return p;
}

/* Read exactly len bytes. */
static void get(struct xdisplay *d, u8 *buf, int len)
{
	int n;
	while (len > 0) {
		if ((n = read(d->fd, buf, len)) <= 0)
			die(n ? strerror(errno) : "the server closed the link");
		buf += n;
		len -= n;
	}
}

/* Read and drop len bytes. */
static void skip(struct xdisplay *d, XID len)
{
	u8 junk[64];
	while (len) {
		int n = len > sizeof junk ? (int)sizeof junk : (int)len;
		get(d, junk, n);
		len -= n;
	}
}

static void xerror(const u8 *p)
{
	fprintf(stderr, "X: error %d from request %d\n", p[1], p[10]);
	exit(1);
}

/* The reply to the request just made; events before it are dropped (there
 * are none to lose: replies are only waited for before windows exist). */
static void reply_start(struct xdisplay *d, u8 *r)
{
	xflush(d);
	for (;;) {
		get(d, r, 32);
		if (r[0] == 0)
			xerror(r);
		if (r[0] == 1)
			break;
	}
}

/* A reply of which the first 32 bytes are enough. */
static void reply(struct xdisplay *d, u8 *r)
{
	reply_start(d, r);
	skip(d, g32(r + 4) * 4);
}

/*
 * The setup reply is long and mostly of no use here: take the resource id
 * base, the keycode range and the root's colours from it and skip the rest
 * (vendor string, pixmap formats, other screens).
 */
void xopen(struct xdisplay *d, const char *display)
{
	char node[64], object[8];
	const char *c = strstr(display, "::");
	u8 b[40];
	XID len, vendor, formats;
	int n;

	if (!c || c == display || c - display >= (int)sizeof node)
		die("the display is written NODE::n");
	memcpy(node, display, c - display);
	node[c - display] = 0;
	n = atoi(c + 2);
	if (n < 0 || n > 99)
		die("bad display number");
	snprintf(object, sizeof object, "X$X%d", n);
	memset(d, 0, sizeof *d);
	if ((d->fd = dnet_conn(node, object, SOCK_STREAM, 0, 0, 0, 0)) < 0) {
		fprintf(stderr, "X: %s: %s\n", display,
			dnet_lastreason() ? dnet_reason(dnet_lastreason()) : strerror(errno));
		exit(1);
	}
	/* the setup: byte order, protocol 11.0, no login of our own */
	memset(out, 0, 12);
	out[0] = 'l';
	p16(out + 2, 11);
	nout = 12;
	xflush(d);
	get(d, b, 8);
	len = (XID)g16(b + 6) * 4;
	if (b[0] != 1) {
		char why[64];
		n = b[1] < sizeof why - 1 ? b[1] : sizeof why - 1;
		get(d, (u8 *)why, n);
		why[n] = 0;
		die(why);
	}
	get(d, b, 32);
	d->idbase = g32(b + 4);
	d->minkey = b[26];
	d->maxkey = b[27];
	vendor = (g16(b + 16) + 3) & ~3;
	formats = (XID)b[21] * 8;
	skip(d, vendor + formats);
	get(d, b + 0, 40);		/* the first screen */
	d->root = g32(b);
	d->cmap = g32(b + 4);
	d->white = g32(b + 8);
	d->black = g32(b + 12);
	skip(d, len - 32 - vendor - formats - 40);
}

static XID newid(struct xdisplay *d)
{
	return d->idbase | ++d->idnext;
}

XID xcolor(struct xdisplay *d, unsigned r, unsigned g, unsigned b, XID fallback)
{
	u8 *p = request(d, 84, 0, 16), a[32];
	p32(p + 4, d->cmap);
	p16(p + 8, r);
	p16(p + 10, g);
	p16(p + 12, b);
	reply(d, a);
	return a[0] ? g32(a + 16) : fallback;
}

/* InternAtom; this one waits for the reply. */
static XID atom(struct xdisplay *d, const char *name)
{
	int n = strlen(name);
	u8 *p = request(d, 16, 0, 8 + ((n + 3) & ~3)), a[32];
	p16(p + 4, n);
	memcpy(p + 8, name, n);
	reply(d, a);
	return g32(a + 8);
}

static void property(struct xdisplay *d, XID win, XID name, XID type, int format,
		     const void *data, int bytes)
{
	u8 *p = request(d, 18, 0, 24 + ((bytes + 3) & ~3));	/* replace */
	p32(p + 4, win);
	p32(p + 8, name);
	p32(p + 12, type);
	p[16] = format;
	p32(p + 20, bytes / (format / 8));
	memcpy(p + 24, data, bytes);
}

XID xwindow(struct xdisplay *d, int w, int h, XID background, const char *title)
{
	XID win = newid(d);
	u8 *p, del[4];

	wm_protocols = atom(d, "WM_PROTOCOLS");
	wm_delete = atom(d, "WM_DELETE_WINDOW");
	p = request(d, 1, 0, 40);		/* CreateWindow, depth the parent's */
	p32(p + 4, win);
	p32(p + 8, d->root);
	p16(p + 16, w);
	p16(p + 18, h);
	p16(p + 22, 1);				/* InputOutput */
	p32(p + 28, 0x802);			/* background pixel, event mask */
	p32(p + 32, background);
	p32(p + 36, EVENTS);
	property(d, win, 39, 31, 8, title, strlen(title));	/* WM_NAME, STRING */
	p32(del, wm_delete);
	property(d, win, wm_protocols, 4, 32, del, 4);		/* ATOM */
	p = request(d, 8, 0, 8);		/* MapWindow */
	p32(p + 4, win);
	return win;
}

XID xgc(struct xdisplay *d, XID win, XID foreground, int linewidth)
{
	XID gc = newid(d);
	u8 *p = request(d, 55, 0, 28);
	p32(p + 4, gc);
	p32(p + 8, win);
	p32(p + 12, 0x54);			/* foreground, line width, cap style */
	p32(p + 16, foreground);
	p32(p + 20, linewidth);
	p32(p + 24, 2);				/* round ends */
	return gc;
}

void xclear(struct xdisplay *d, XID win)
{
	u8 *p = request(d, 61, 0, 16);
	p32(p + 4, win);
}

void xlines(struct xdisplay *d, XID win, XID gc, const short *xy, int nseg)
{
	while (nseg > 0) {
		int n = nseg > 60 ? 60 : nseg, i;
		u8 *p = request(d, 66, 0, 12 + n * 8);
		p32(p + 4, win);
		p32(p + 8, gc);
		for (i = 0; i < n * 4; i++)
			p16(p + 12 + i * 2, xy[i]);
		xy += n * 4;
		nseg -= n;
	}
}

void xpolygon(struct xdisplay *d, XID win, XID gc, const short *xy, int npoints)
{
	u8 *p = request(d, 69, 0, 16 + npoints * 4);
	int i;
	p32(p + 4, win);
	p32(p + 8, gc);
	p[13] = 0;				/* any shape, from the origin */
	for (i = 0; i < npoints * 2; i++)
		p16(p + 16 + i * 2, xy[i]);
}

/*
 * Events are 32 bytes.  Anything but a reply is for us; a reply with data
 * after it (there should not be one by now) is skipped over.
 */
int xnext(struct xdisplay *d, struct xevent *e, int ms)
{
	struct pollfd pf;
	u8 b[32];

	xflush(d);
	pf.fd = d->fd;
	pf.events = POLLIN;
	if (poll(&pf, 1, ms) <= 0)
		return 0;
	get(d, b, 32);
	if (b[0] == 0)
		xerror(b);
	if (b[0] == 1) {
		skip(d, g32(b + 4) * 4);
		return 0;
	}
	memset(e, 0, sizeof *e);
	e->type = b[0] & 0x7f;
	if (e->type == X_Expose)
		e->count = g16(b + 16);
	else if (e->type == X_ConfigureNotify) {
		e->width = g16(b + 20);
		e->height = g16(b + 22);
	} else if (e->type == X_KeyPress || e->type == X_ButtonPress) {
		e->code = b[1];
		e->state = g16(b + 28);
		e->x = (short)g16(b + 24);
		e->y = (short)g16(b + 26);
		e->time = g32(b + 4);
	} else if (e->type == X_MotionNotify) {
		e->x = (short)g16(b + 24);
		e->y = (short)g16(b + 26);
	}
	else if (e->type == X_ClientMessage)
		e->closed = g32(b + 8) == wm_protocols && g32(b + 12) == wm_delete;
	return 1;
}

void xfont(struct xdisplay *d, struct xfont *f, const char *name)
{
	int n = strlen(name);
	u8 *p, r[32], x[24];

	f->id = newid(d);
	p = request(d, 45, 0, 12 + ((n + 3) & ~3));	/* OpenFont */
	p32(p + 4, f->id);
	p16(p + 8, n);
	memcpy(p + 12, name, n);
	p = request(d, 47, 0, 8);		/* QueryFont; fails if it did */
	p32(p + 4, f->id);
	reply_start(d, r);
	get(d, x, sizeof x);
	skip(d, g32(r + 4) * 4 - sizeof x);
	f->width = g16(r + 28);			/* of the widest character */
	f->ascent = g16(x + 20);
	f->height = f->ascent + g16(x + 22);
}

XID xtextgc(struct xdisplay *d, XID win, XID foreground, XID background, struct xfont *f)
{
	XID gc = newid(d);
	u8 *p = request(d, 55, 0, 28);
	p32(p + 4, gc);
	p32(p + 8, win);
	p32(p + 12, 0x400c);			/* foreground, background, font */
	p32(p + 16, foreground);
	p32(p + 20, background);
	p32(p + 24, f->id);
	return gc;
}

void xtext(struct xdisplay *d, XID win, XID gc, int x, int y, const char *s, int n)
{
	u8 *p;
	if (n <= 0 || n > 255)
		return;
	p = request(d, 76, n, 16 + ((n + 3) & ~3));	/* ImageText8 */
	p32(p + 4, win);
	p32(p + 8, gc);
	p16(p + 12, x);
	p16(p + 14, y);
	memcpy(p + 16, s, n);
}

/* Only the first two keysyms of each key are kept: unshifted and shifted. */
void xkeymap(struct xdisplay *d)
{
	int count = d->maxkey - d->minkey + 1, per, k, i;
	u8 *p = request(d, 101, 0, 8), r[32], sym[4];

	p[4] = d->minkey;
	p[5] = count;
	reply_start(d, r);
	per = r[1];
	for (k = 0; k < count; k++)
		for (i = 0; i < per; i++) {
			get(d, sym, 4);
			if (i < 2)
				keys[d->minkey + k][i] = g16(sym);
		}
}

unsigned xkeysym(struct xdisplay *d, int code, int state)
{
	u16 *k = keys[code & 255];
	unsigned s = k[state & X_Shift && k[1] ? 1 : 0];

	(void)d;
	/* a letter listed once stands for both cases */
	if (s >= 'a' && s <= 'z' && state & (X_Shift | X_Lock))
		s -= 'a' - 'A';
	return s;
}

void xcolors(struct xdisplay *d, XID gc, XID foreground, XID background)
{
	u8 *p = request(d, 56, 0, 20);		/* ChangeGC */
	p32(p + 4, gc);
	p32(p + 8, 0xc);
	p32(p + 12, foreground);
	p32(p + 16, background);
}

void xfill(struct xdisplay *d, XID win, XID gc, int x, int y, int w, int h)
{
	u8 *p;
	if (w <= 0 || h <= 0)
		return;
	p = request(d, 70, 0, 20);		/* PolyFillRectangle */
	p32(p + 4, win);
	p32(p + 8, gc);
	p16(p + 12, x);
	p16(p + 14, y);
	p16(p + 16, w);
	p16(p + 18, h);
}

void xdisc(struct xdisplay *d, XID win, XID gc, int x, int y, int diameter)
{
	u8 *p = request(d, 71, 0, 24);		/* PolyFillArc */
	p32(p + 4, win);
	p32(p + 8, gc);
	p16(p + 12, x);
	p16(p + 14, y);
	p16(p + 16, diameter);
	p16(p + 18, diameter);
	p16(p + 22, 360 * 64);
}

/* A quarter turn is 15 steps; the table is that quarter, and the rest is
 * mirrored and negated. */
int xsin60(int i)
{
	static const short sine[16] = {
		0, 1713, 3406, 5063, 6664, 8192, 9630, 10963, 12176, 13255,
		14189, 14968, 15582, 16026, 16294, 16384
	};
	i %= 60;
	if (i >= 30)
		return -xsin60(i - 30);
	return sine[i > 15 ? 30 - i : i];
}

void xpointer(struct xdisplay *d, XID win)
{
	u8 *p = request(d, 2, 0, 16);		/* ChangeWindowAttributes */
	p32(p + 4, win);
	p32(p + 8, 0x800);			/* the event mask */
	p32(p + 12, EVENTS | 0x60);		/* motion, leave */
}
