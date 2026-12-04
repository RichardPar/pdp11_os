/* xdesk [-d NODE::n] - the desktop: a front panel in a window on another
 * node's X server.  It shows what the status page does.  Only what has
 * changed is drawn again.  The icons start xterm, xclock
 * and xfilemanager, and halt the system on a second click.  The display is also taken from $DISPLAY. */
#include <xlib.h>
#include <time.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <sys/sockreq.h>
#include <sys/dnreq.h>

#define W 640
#define H 440
#define HEAD 64
#define DOCK 104
#define NPROC 40
#define SHOWN 9

enum { BG, PANEL, CARD, EDGE, PLUM, PINK, TEXT, DIMTEXT, LAMP, GREEN, RED, NCOL };
static const unsigned rgb[NCOL][3] = {
	{ 0x16, 0x10, 0x17 }, { 0x4a, 0x13, 0x39 }, { 0x25, 0x1b, 0x28 }, { 0x4b, 0x33, 0x4d },
	{ 0x7a, 0x1f, 0x5c }, { 0xe3, 0x9b, 0xc4 }, { 0xf4, 0xf0, 0xea }, { 0x9d, 0x8a, 0x9c },
	{ 0xff, 0x6a, 0x3d }, { 0x6c, 0xc9, 0x6c }, { 0xe0, 0x50, 0x50 },
};
static XID col[NCOL], win, gc, textgc, boldgc, biggc;
static struct xdisplay d;
static struct xfont plain, bold, big;
static struct pinfo tab[NPROC];
static int nproc;
static unsigned long cputicks;
static int busy;			/* per cent, since the last look */
static int hands = -1;			/* the second the small clock shows */

static void fill(int c, int x, int y, int w, int h)
{
	xcolors(&d, gc, col[c], col[BG]);
	xfill(&d, win, gc, x, y, w, h);
}

/* text, padded with spaces to width so that it covers what was there */
static void say(XID g, int fg, int bg, int x, int y, int width, const char *s)
{
	char b[82];
	int n = strlen(s);
	if (n > width)
		n = width;
	memcpy(b, s, n);
	memset(b + n, ' ', width - n);
	xcolors(&d, g, col[fg], col[bg]);
	xtext(&d, win, g, x, y, b, width);
}

static void card(int x, int y, int w, int h, const char *title)
{
	fill(EDGE, x, y, w, h);
	fill(CARD, x + 1, y + 1, w - 2, h - 2);
	fill(PLUM, x + 1, y + 1, w - 2, 20);
	say(boldgc, TEXT, PLUM, x + 8, y + 16, strlen(title), title);
}

static void gauge(int x, int y, int w, int percent)
{
	int on = (long)w * (percent < 0 ? 0 : percent > 100 ? 100 : percent) / 100;
	fill(percent > 90 ? RED : PINK, x, y, on, 8);
	fill(EDGE, x + on, y, w - on, 8);
}

/* ---- the clock in the header ---- */

static void point(short *p, int i, int r)
{
	p[0] = W - 34 + (int)((long)r * xsin60(i) / 16384);
	p[1] = HEAD / 2 - (int)((long)r * xsin60(i + 15) / 16384);
}

static void clockface(void)
{
	struct tm tm;
	time_t now = time(0);
	char b[24];
	short p[4];
	int i;

	localtime_r(&now, &tm);
	if (tm.tm_sec == hands)
		return;
	hands = tm.tm_sec;
	strftime(b, sizeof b, "%H:%M:%S", &tm);
	say(biggc, TEXT, PANEL, W - 152, 30, 8, b);
	strftime(b, sizeof b, "%a %d %b %Y", &tm);
	say(textgc, PINK, PANEL, W - 170, 50, 15, b);
	xcolors(&d, gc, col[TEXT], col[PANEL]);
	xdisc(&d, win, gc, W - 60, HEAD / 2 - 26, 52);
	xcolors(&d, gc, col[PANEL], col[TEXT]);
	point(p, 0, 0);
	point(p + 2, tm.tm_hour % 12 * 5 + tm.tm_min / 12, 13);
	for (i = 0; i < 3; i++) {	/* a thick hand: three thin ones */
		short q[4] = { p[0] + (i == 1), p[1] + (i == 2), p[2] + (i == 1), p[3] + (i == 2) };
		xlines(&d, win, gc, q, 1);
	}
	point(p + 2, tm.tm_min, 21);
	xlines(&d, win, gc, p, 1);
	xcolors(&d, gc, col[RED], col[TEXT]);
	point(p + 2, tm.tm_sec, 23);
	xlines(&d, win, gc, p, 1);
}

/* ---- the cards ---- */

/* the processes, by PID; and how busy the processor has been */
static void look(int ms)
{
	struct pinfo t;
	unsigned long total = 0;
	int i, j;
	for (i = nproc = 0; nproc < NPROC && getproc(i, &t) == 0; i++)
		if (t.state != P_FREE) {
			total += t.ticks;
			for (j = nproc++; j > 0 && tab[j - 1].pid > t.pid; j--)
				tab[j] = tab[j - 1];
			tab[j] = t;
		}
	if (ms && total >= cputicks) {	/* 60 ticks a second */
		long pc = (total - cputicks) * 100000L / (60L * ms);
		busy = pc > 100 ? 100 : (int)pc;
	}
	cputicks = total;
}

static void values(void)
{
	struct minfo k;
	struct dfree df;
	struct dninfo n;
	struct ifinfo f;
	struct timespec t;
	struct utmp ut;
	struct passwd pw;
	char b[64], name[DIRSIZ + 1];
	long up;
	int i, fd, pc, y;

	clock_gettime(CLOCK_MONOTONIC, &t);
	up = t.tv_sec;
	snprintf(b, sizeof b, "up %ld:%02ld:%02ld", up / 3600, up / 60 % 60, up % 60);
	say(textgc, TEXT, CARD, 126, 138, 22, b);

	getmem(&k);
	pc = (int)((unsigned long)(k.total - k.free) * 100 / k.total);
	snprintf(b, sizeof b, "Memory  %2d%% of %u KB", pc, k.total);
	say(textgc, TEXT, CARD, 384, 114, 26, b);
	gauge(384, 120, 236, pc);
	if (getdf(0, &df) == 0 && df.nblocks) {
		pc = (int)((df.nblocks - df.nfree) * 100 / df.nblocks);
		snprintf(b, sizeof b, "Disk    %2d%% of %lu MB", pc, df.nblocks / 2048);
		say(textgc, TEXT, CARD, 384, 144, 26, b);
		gauge(384, 150, 236, pc);
	}
	snprintf(b, sizeof b, "CPU     %2d%%", busy);
	say(textgc, TEXT, CARD, 384, 174, 26, b);
	gauge(384, 180, 236, busy);

	for (i = 0; i < SHOWN; i++) {	/* the newest */
		int j = nproc > SHOWN ? nproc - SHOWN + i : i;
		b[0] = 0;
		if (j < nproc) {
			struct pinfo *p = &tab[j];
			unsigned long s = p->ticks / 60;
			if (!getpwuid(p->uid, &pw))
				sprintf(pw.name, "%u", p->uid);
			memcpy(name, p->comm, DIRSIZ), name[DIRSIZ] = 0;
			snprintf(b, sizeof b, "%5u  %-8s %4u KB %3lu:%02lu  %s",
				 p->pid, pw.name, p->kbytes, s / 60, s % 60, name);
		}
		say(textgc, i & 1 ? PINK : TEXT, CARD, 126, 254 + i * 15, 54, b);
	}

	b[0] = 0;
	y = 0;
	if ((fd = open("/etc/utmp", O_RDONLY)) >= 0) {
		while (read(fd, &ut, sizeof ut) == sizeof ut)
			if (ut.name[0] && y < 2) {
				snprintf(b, sizeof b, "%.8s on %.8s", ut.name, ut.line);
				say(textgc, TEXT, CARD, 126, 410 + y++ * 15, 22, b);
			}
		close(fd);
	}
	for (; y < 2; y++)
		say(textgc, DIMTEXT, CARD, 126, 410 + y * 15, 22, y ? "" : "nobody");

	if (dnet_info(&n) == 0)
		snprintf(b, sizeof b, "DECnet  %u.%u %.8s", n.addr >> 10, n.addr & 01777, n.name);
	else
		strcpy(b, "DECnet  not running");
	say(textgc, TEXT, CARD, 354, 410, 32, b);
	if (ifget(&f) == 0)
		snprintf(b, sizeof b, "TCP/IP  %u.%u.%u.%u", f.addr[0], f.addr[1], f.addr[2], f.addr[3]);
	else
		strcpy(b, "TCP/IP  not running");
	say(textgc, TEXT, CARD, 354, 425, 32, b);
}

/* ---- the dock ---- */

static const char *const names[4] = { "Terminal", "Clock", "Files", "Halt" };
static const char *display;
static char message[40];
static int over = -1;		/* the icon under the pointer */
static int sure;		/* Halt has been clicked once */

static void icon(int n)
{
	const char *name = names[n];
	int x = 28, y = HEAD + 14 + n * 92;
	short t[8];

	fill(n == over ? PINK : BG, x - 3, y - 3, 54, 54);	/* the highlight */
	fill(PLUM, x, y, 48, 48);
	fill(PINK, x, y, 48, 3);
	switch (n) {
	case 0:				/* a screen and a prompt */
		fill(BG, x + 6, y + 9, 36, 28);
		say(boldgc, GREEN, BG, x + 10, y + 27, 2, ">_");
		break;
	case 1:				/* a clock */
		xcolors(&d, gc, col[TEXT], col[PLUM]);
		xdisc(&d, win, gc, x + 8, y + 9, 32);
		xcolors(&d, gc, col[PLUM], col[TEXT]);
		t[0] = x + 24, t[1] = y + 14, t[2] = x + 24, t[3] = y + 25;
		t[4] = x + 24, t[5] = y + 25, t[6] = x + 33, t[7] = y + 29;
		xlines(&d, win, gc, t, 2);
		break;
	case 2:				/* a folder */
		fill(LAMP, x + 8, y + 12, 14, 6);
		fill(LAMP, x + 8, y + 17, 32, 21);
		fill(TEXT, x + 11, y + 21, 26, 2);
		break;
	case 3:				/* power */
		xcolors(&d, gc, col[TEXT], col[PLUM]);
		xdisc(&d, win, gc, x + 10, y + 11, 28);
		xcolors(&d, gc, col[PLUM], col[TEXT]);
		xdisc(&d, win, gc, x + 15, y + 16, 18);
		fill(PLUM, x + 19, y + 9, 10, 14);
		fill(TEXT, x + 22, y + 9, 4, 16);
		break;
	}
	say(textgc, n == over ? TEXT : DIMTEXT, BG, 52 - strlen(name) * plain.width / 2, y + 66,
	    strlen(name), name);
}

static void tell(const char *s)
{
	strncpy(message, s, sizeof message - 1);
	say(textgc, LAMP, CARD, 126, 188, 36, message);
}

static int iconat(int x, int y)
{
	int n = (y - HEAD - 11) / 92;
	if (x < 25 || x >= 79 || y < HEAD + 11 || n > 3 || (y - HEAD - 11) % 92 >= 54)
		return -1;
	return n;
}

static void point_at(int n)
{
	int was = over;
	if (n == over)
		return;
	over = n;
	if (was >= 0)
		icon(was);
	if (n >= 0)
		icon(n);
	if (sure && n != 3) {
		sure = 0;
		tell("");
	}
}

/* Another program, on the same display if it is one of the X ones. */
static void start(const char *path, int x)
{
	char *av[4];
	int pid;

	if ((pid = fork()) == 0) {
		close(d.fd);
		signal(SIGINT, SIG_IGN);
		av[0] = (char *)path + 5;	/* past /bin/ */
		av[1] = x ? "-d" : 0;
		av[2] = x ? (char *)display : 0;
		av[3] = 0;
		execv(path, av);
		perror(path);
		_exit(1);
	}
	if (pid < 0)
		tell("cannot start: no more processes");
}

static void click(int n)
{
	if (n < 0)
		return;
	if ((n == 0 || n == 3) && getuid()) {
		tell("only root may do that");
		return;
	}
	if (n == 0) {
		tell("starting a terminal...");
		start("/bin/xterm", 1);
	} else if (n == 1) {
		tell("starting a clock...");
		start("/bin/xclock", 1);
	} else if (n == 2) {
		tell("starting the file manager...");
		start("/bin/xfilemanager", 1);
	} else if (!sure) {
		sure = 1;
		tell("click Halt again to halt");
	} else {
		tell("halting");
		xflush(&d);
		start("/bin/halt", 0);
	}
}

static void everything(void)
{
	struct machinfo m;
	struct utsname u;
	char b[48];
	int n;

	fill(BG, 0, 0, W, H);
	fill(PANEL, 0, 0, W, HEAD);
	fill(PINK, 0, HEAD, W, 3);
	say(biggc, TEXT, PANEL, 16, 38, 8, "pdp11_os");
	fill(PINK, DOCK - 1, HEAD + 3, 1, H - HEAD - 3);
	for (n = 0; n < 4; n++)
		icon(n);

	card(116, 78, 236, 114, "SYSTEM");
	card(374, 78, 256, 114, "GAUGES");
	card(116, 202, 514, 178, "PROCESSES");
	card(116, 388, 218, 46, "");
	card(344, 388, 286, 46, "");
	fill(CARD, 117, 389, 216, 44);
	fill(CARD, 345, 389, 284, 44);

	machinfo(&m);
	uname(&u);
	snprintf(b, sizeof b, "host %s", u.nodename);
	say(biggc, TEXT, CARD, 126, 120, strlen(b), b);
	say(textgc, TEXT, CARD, 126, 156, 24, m.cpu == M_1170 ? "PDP-11/70" : m.cpu == M_J11 ? "J-11" : "PDP-11");
	say(textgc, DIMTEXT, CARD, 126, 172, 24, m.fpu ? "FP11 floating point" : "no FP11");
	say(textgc, DIMTEXT, CARD, 126, 237, 54, "  PID  USER       SIZE    TIME  COMMAND");
	hands = -1;
	tell(message);
	clockface();
	values();
}

int main(int argc, char **argv)
{
	struct xevent e;
	struct timespec t;
	long now, last = 0;
	time_t drawn = 0;
	int i, status, wait, redraw = 0;

	display = getenv("DISPLAY");
	if (argc == 3 && !strcmp(argv[1], "-d"))
		display = argv[2];
	else if (argc != 1) {
		fprintf(stderr, "usage: xdesk [-d NODE::n]\n");
		return 2;
	}
	if (!display) {
		fprintf(stderr, "xdesk: give -d NODE::n or set DISPLAY\n");
		return 2;
	}
	xopen(&d, display);
	xfont(&d, &plain, "6x13");
	xfont(&d, &bold, "7x13bold");
	xfont(&d, &big, "10x20");
	for (i = 0; i < NCOL; i++)
		col[i] = xcolor(&d, rgb[i][0] * 257, rgb[i][1] * 257, rgb[i][2] * 257,
				i == TEXT || i == PINK || i == LAMP ? d.white : d.black);
	win = xwindow(&d, W, H, col[BG], "pdp11_os desktop");
	gc = xgc(&d, win, col[TEXT], 0);
	xpointer(&d, win);
	textgc = xtextgc(&d, win, col[TEXT], col[BG], &plain);
	boldgc = xtextgc(&d, win, col[TEXT], col[BG], &bold);
	biggc = xtextgc(&d, win, col[TEXT], col[BG], &big);
	look(0);
	for (;;) {
		/* wait for the pointer, or for the next second to begin */
		clock_gettime(CLOCK_REALTIME, &t);
		wait = 1000 - (int)(t.tv_nsec / 1000000L) + 20;
		if (xnext(&d, &e, redraw ? 0 : wait)) {
			do {
				if (e.type == X_Expose && !e.count)
					redraw = 1;
				else if (e.type == X_MotionNotify)
					point_at(iconat(e.x, e.y));
				else if (e.type == X_LeaveNotify)
					point_at(-1);
				else if (e.type == X_ButtonPress && e.code == 1)
					click(iconat(e.x, e.y));
				else if (e.type == X_ClientMessage && e.closed)
					return 0;
			} while (xnext(&d, &e, 0));
		}
		while (waitpid(-1, &status, WNOHANG) > 0)
			if (status)
				tell("that program failed: see console");
		if (redraw) {
			redraw = 0;
			everything();
			continue;
		}
		if (time(0) == drawn)
			continue;
		drawn = time(0);
		clockface();
		xflush(&d);		/* the time first: the rest is slower */
		clock_gettime(CLOCK_MONOTONIC, &t);
		now = t.tv_sec;
		if (now - last >= 3) {
			look(last ? (int)(now - last) * 1000 : 0);
			values();
			last = now;
		}
	}
}
