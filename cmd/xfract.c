/* xfract [-d NODE::n] [-f | -i] [-j] - Mandelbrot and Julia sets in a
 * window on another node's X server.
 *
 * The arithmetic is the FP11's double precision (-f), or fixed point with
 * the integer multiply (-i), which every machine can do.  Without a flag
 * the FP11 is used if the kernel found one.  Fixed point runs out of
 * precision some 10,000 times in; double goes on far past that.
 *
 * Left button: zoom in there.  Right: out.  Middle: centre there.  Keys:
 * j Julia set of the centre (again for Mandelbrot), f change arithmetic,
 * + and - more or fewer iterations, r start again, q quit.
 *
 * xfract -c [-f | -i] [-j] [passes] works without a display: it prints a
 * sum over a small picture, for tests and timing. */
#include <xlib.h>
#include <time.h>
#include "../lib/fract/fract.h"

#define W 320
#define H 240
#define STATUS 18
#define NCOL 32
#define FIXDEEP 8192L		/* the most fixed point can magnify */

static struct xdisplay d;
static XID win, gc, textgc, colour[NCOL], black;
static struct xfont font;
static struct view v;
static int usefpu, havefpu, restart = 1, quit;
static long zoom = 1;
static int row[W];

static void home(int julia)
{
	v.julia = julia;
	v.limit = 64;
	zoom = 1;
	v.x = julia ? 0 : -FIXONE / 2;
	v.y = 0;
	v.step = FIXONE / 100;
	if (usefpu)
		fpu_from_fixed(&v);
}

/* the centre to pixel (px, py), and 4 times in (1), out (-1) or neither */
static void move(int px, int py, int in)
{
	if (in > 0 && zoom >= (usefpu ? 1L << 28 : FIXDEEP / 4))
		in = 0;
	if (in < 0 && zoom <= 1)
		in = 0;
	if (usefpu)
		fpu_move(&v, px, py, W, H, in);
	else {
		v.x += v.step * (px - W / 2);
		v.y += v.step * (H / 2 - py);
		/* stay where the numbers do */
		if (v.x > 2 * FIXONE) v.x = 2 * FIXONE;
		if (v.x < -2 * FIXONE) v.x = -2 * FIXONE;
		if (v.y > 2 * FIXONE) v.y = 2 * FIXONE;
		if (v.y < -2 * FIXONE) v.y = -2 * FIXONE;
	}
	if (in > 0) {
		zoom *= 4;
		v.limit += 32;
		if (!usefpu)
			v.step = FIXONE / 100 / zoom;
	} else if (in < 0) {
		zoom /= 4;
		if (v.limit > 64)
			v.limit -= 32;
		if (!usefpu)
			v.step = FIXONE / 100 / zoom;
	}
}

static void arithmetic(void)
{
	if (usefpu) {
		fpu_to_fixed(&v);
		while (zoom > FIXDEEP)
			zoom /= 4;
		v.step = FIXONE / 100 / zoom;
		usefpu = 0;
	} else {
		fpu_from_fixed(&v);
		usefpu = 1;
	}
}

static void julia(void)
{
	if (v.julia) {
		home(0);
		return;
	}
	if (usefpu) {
		fpu_to_fixed(&v);
		fpu_julia_here(&v);
	}
	v.jx = v.x;
	v.jy = v.y;
	v.julia = 1;
	v.limit = 64;
	zoom = 1;
	v.x = v.y = 0;
	v.step = FIXONE / 100;
	if (usefpu) {		/* keeping the constant's full precision */
		double jx = 0, jy = 0;
		memcpy(&jx, &v.djx, sizeof jx);
		memcpy(&jy, &v.djy, sizeof jy);
		fpu_from_fixed(&v);
		memcpy(&v.djx, &jx, sizeof jx);
		memcpy(&v.djy, &jy, sizeof jy);
	}
}

static void compute(int py, int w, int h, int every, int *out, int n)
{
	(usefpu ? row_fpu : row_fixed)(&v, py, w, h, every, out, n);
}

static long now(void)		/* tenths of a second */
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 10 + t.tv_nsec / 100000000L;
}

static void status(const char *state, long tenths)
{
	char s[64];
	int n = snprintf(s, sizeof s, "%s %s x%ld limit %d  %s %ld.%ld s",
			 v.julia ? "Julia" : "Mandelbrot", usefpu ? "FP11" : "fixed",
			 zoom, v.limit, state, tenths / 10, tenths % 10);
	if (n > 53)
		n = 53;
	while (n < 53)
		s[n++] = ' ';
	xtext(&d, win, textgc, 2, H + 13, s, n);
}

static void event(struct xevent *e)
{
	if (e->type == X_Expose && !e->count)
		restart = 1;
	else if (e->type == X_ClientMessage && e->closed)
		quit = 1;
	else if (e->type == X_ButtonPress && e->code <= 3 && e->y < H) {
		move(e->x, e->y, e->code == 1 ? 1 : e->code == 3 ? -1 : 0);
		restart = 1;
	} else if (e->type == X_KeyPress) {
		unsigned k = xkeysym(&d, e->code, e->state);
		if (k == 'q')
			quit = 1;
		else if (k == 'r')
			home(v.julia = 0);
		else if (k == 'j')
			julia();
		else if (k == 'f' && havefpu)
			arithmetic();
		else if (k == '+' || k == '=') {
			if (v.limit < 960)
				v.limit += 64;
		} else if (k == '-') {
			if (v.limit > 64)
				v.limit -= 64;
		} else
			return;
		restart = 1;
	}
}

/* one pass over the picture in squares of `every` pixels; 0 if cut short */
static int pass(int every, long start)
{
	XID shown = 0;
	int py, i, j, n = W / every;
	struct xevent e;

	for (py = 0; py < H; py += every) {
		compute(py, W, H, every, row, n);
		for (i = 0; i < n; i = j) {
			XID c = row[i] >= v.limit ? black : colour[row[i] % NCOL];
			for (j = i + 1; j < n; j++)
				if ((row[j] >= v.limit ? black : colour[row[j] % NCOL]) != c)
					break;
			if (c != shown || !i)
				xcolors(&d, gc, c, black);
			shown = c;
			xfill(&d, win, gc, i * every, py, (j - i) * every, every);
		}
		if (!(py / every & 7))
			status("drawing", now() - start);
		while (xnext(&d, &e, 0)) {
			event(&e);
			if (restart || quit)
				return 0;
		}
	}
	return 1;
}

static void palette(void)
{
	/* round a few colours, eight steps from each to the next */
	static const u8 key[5][3] = {
		{ 0, 7, 100 }, { 32, 107, 203 }, { 237, 255, 255 },
		{ 255, 170, 0 }, { 60, 2, 40 }
	};
	int i, c;
	for (i = 0; i < NCOL; i++) {
		int at = i * 5, from = at / NCOL, f = at % NCOL;
		unsigned rgb[3];
		for (c = 0; c < 3; c++)
			rgb[c] = (key[from][c] * (NCOL - f) + key[(from + 1) % 5][c] * f) / NCOL * 257u;
		colour[i] = xcolor(&d, rgb[0], rgb[1], rgb[2], i & 1 ? d.white : d.black);
	}
}

/* No display: a sum over a small picture. */
static int check(int passes)
{
	long start = now(), sum = 0, t;
	int p, py, i;

	for (p = 0; p < passes; p++)
		for (sum = 0, py = 0; py < 48; py++) {
			compute(py, 64, 48, 5, row, 64);
			for (i = 0; i < 64; i++)
				sum += row[i];
		}
	t = now() - start;
	printf("%s %s sum %ld in %ld.%ld s\n", v.julia ? "julia" : "mandelbrot",
	       usefpu ? "fp11" : "fixed", sum, t / 10, t % 10);
	return 0;
}

int main(int argc, char **argv)
{
	const char *display = getenv("DISPLAY");
	struct machinfo m;
	struct xevent e;
	int i, want = -1, checking = 0, startjulia = 0, passes = 1;

	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-d") && i + 1 < argc)
			display = argv[++i];
		else if (!strcmp(argv[i], "-f"))
			want = 1;
		else if (!strcmp(argv[i], "-i"))
			want = 0;
		else if (!strcmp(argv[i], "-j"))
			startjulia = 1;
		else if (!strcmp(argv[i], "-c"))
			checking = 1;
		else if (checking && atoi(argv[i]) > 0)
			passes = atoi(argv[i]);
		else {
			fprintf(stderr, "usage: xfract [-d NODE::n] [-f | -i] [-j]\n"
					"       xfract -c [-f | -i] [-j] [passes]\n");
			return 2;
		}
	havefpu = machinfo(&m) == 0 && m.fpu;
	if (want == 1 && !havefpu) {
		fprintf(stderr, "xfract: this machine has no FP11: use -i\n");
		return 1;
	}
	usefpu = want < 0 ? havefpu : want;
	v.jx = -13421773L;		/* -0.8 */
	v.jy = 2617245L;		/* 0.156 */
	home(startjulia);
	if (checking)
		return check(passes);
	if (!display) {
		fprintf(stderr, "xfract: give -d NODE::n or set DISPLAY\n");
		return 2;
	}
	xopen(&d, display);
	xkeymap(&d);
	black = d.black;
	palette();
	xfont(&d, &font, "6x13");
	win = xwindow(&d, W, H + STATUS, black, "xfract (PDP-11)");
	gc = xgc(&d, win, black, 0);
	textgc = xtextgc(&d, win, d.white, black, &font);
	while (!quit) {
		if (restart) {
			long start = now();
			int every;
			restart = 0;
			for (every = 8; every; every >>= 1)
				if (!pass(every, start))
					break;
			if (!every)
				status("done in", now() - start);
			continue;
		}
		if (xnext(&d, &e, -1))
			event(&e);
	}
	return 0;
}
