/* xclock [-d NODE::n] - an analogue clock in a window on another node's X
 * server.  The display is also taken from $DISPLAY.  Close the window, or
 * ^C, to end it.  No floating point: a table of sines, 16384 for one. */
#include <xlib.h>
#include <time.h>

static const short sine[16] = {
	0, 1713, 3406, 5063, 6664, 8192, 9630, 10963, 12176, 13255,
	14189, 14968, 15582, 16026, 16294, 16384
};

/* the sine of i sixtieths of a turn */
static int sin60(int i)
{
	i %= 60;
	if (i >= 30)
		return -sin60(i - 30);
	return sine[i > 15 ? 30 - i : i];
}

static struct xdisplay d;
static XID win, face, hands, second, erase, paper;
static int width = 200, height = 200;

/* the point r/100 of the radius out, at i sixtieths from twelve */
static void point(short *p, int i, int r)
{
	int radius = (width < height ? width : height) / 2 - 4;
	long len = (long)(radius < 10 ? 10 : radius) * r / 100;
	p[0] = width / 2 + (int)(len * sin60(i) / 16384);
	p[1] = height / 2 - (int)(len * sin60(i + 15) / 16384);
}

static void hand(XID gc, int at, int length, int half)
{
	short p[8];
	point(p, at, length);
	point(p + 2, at + 15, half);
	point(p + 4, at + 30, 12);
	point(p + 6, at + 45, half);
	xpolygon(&d, win, gc, p, 4);
}

static void secondhand(XID gc, int s)
{
	short p[4];
	point(p, s + 30, 18);
	point(p + 2, s, 86);
	xlines(&d, win, gc, p, 1);
}

static void draw(const struct tm *t)
{
	short ticks[4];
	int i;
	xclear(&d, win);
	for (i = 0; i < 60; i++) {
		point(ticks, i, i % 5 ? 95 : 87);
		point(ticks + 2, i, 100);
		xlines(&d, win, face, ticks, 1);
	}
	hand(hands, t->tm_hour % 12 * 5 + t->tm_min / 12, 55, 5);
	hand(hands, t->tm_min, 82, 4);
	secondhand(second, t->tm_sec);
}

int main(int argc, char **argv)
{
	const char *display = getenv("DISPLAY");
	struct xevent e;
	struct tm tm;
	time_t now, shown = 0;
	XID red;
	int lastmin = -1, lastsec = 0, redraw = 0;

	if (argc == 3 && !strcmp(argv[1], "-d"))
		display = argv[2];
	else if (argc != 1) {
		fprintf(stderr, "usage: xclock [-d NODE::n]\n");
		return 2;
	}
	if (!display) {
		fprintf(stderr, "xclock: give -d NODE::n or set DISPLAY\n");
		return 2;
	}
	xopen(&d, display);
	paper = d.white;
	red = xcolor(&d, 0xcccc, 0x2222, 0x2222, d.black);
	win = xwindow(&d, width, height, paper, "xclock (PDP-11)");
	face = xgc(&d, win, d.black, 0);
	hands = xgc(&d, win, d.black, 0);
	second = xgc(&d, win, red, 0);
	erase = xgc(&d, win, paper, 0);
	for (;;) {
		while (xnext(&d, &e, 200)) {
			if (e.type == X_Expose && !e.count)
				redraw = 1;
			else if (e.type == X_ConfigureNotify &&
				 (e.width != width || e.height != height)) {
				width = e.width;
				height = e.height;
				redraw = 1;
			} else if (e.type == X_ClientMessage && e.closed)
				return 0;
		}
		time(&now);
		if (!redraw && now == shown)
			continue;
		localtime_r(&now, &tm);
		if (redraw || tm.tm_min != lastmin)
			draw(&tm);
		else {
			/* move only the second hand, and mend the others */
			secondhand(erase, lastsec);
			hand(hands, tm.tm_hour % 12 * 5 + tm.tm_min / 12, 55, 5);
			hand(hands, tm.tm_min, 82, 4);
			secondhand(second, tm.tm_sec);
		}
		shown = now;
		lastmin = tm.tm_min;
		lastsec = tm.tm_sec;
		redraw = 0;
	}
}
