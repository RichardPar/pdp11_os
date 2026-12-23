/* The terminal: keys, lines of input, colour, text a screenful at a time.
 * Everything is in raw mode, so that telnet, SET HOST and a serial line all
 * behave alike.
 *
 * In out()'s format and in the text files, |00 to |15 set the colour, as in
 * many BBS programs; what is printed with %s is not looked at for them.
 *
 * Pictures are .ans files as ANSI editors make them, in CP437, and are put into
 * the characters the terminal turns out to have. */
#include "bbs.h"
#include <poll.h>

int color = 1, rows = 24, nlines;
volatile int gone;
void (*ontick)(void), (*onbye)(void);
const char *(*onvar)(const char *);
char *inprompt, *inbuf;
u32 lastkey;
static int saved = -1, hide;

static enum { CS_ASCII, CS_437, CS_UTF8, CS_ACS } cs;	/* the terminal's characters; ACS: 7 bits, with
							 * DEC's line drawing (ESC ( 0) */
static int pics;			/* it can show pictures */
static int col, dec, dec22;		/* from its answers: see csi() */

u32 secs(void)
{
	struct timespec t;
	clockget(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

static void sig(int s) { (void)s; gone = 1; }

void termbegin(void)
{
	saved = gtty(0);
	signal(SIGHUP, sig);
	signal(SIGTERM, sig);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	termraw();
	lastkey = secs();
}
void termraw(void)
{
	fflush(stdout);
	if (saved >= 0)
		stty(0, T_RAW);
}
void termend(void)
{
	fflush(stdout);
	if (saved >= 0)
		stty(0, saved);
}

int termcharset(void)
{
	return cs;
}

void bye(int status)
{
	static int once;
	if (!once++ && onbye)
		onbye();
	termend();
	exit(status);
}

static u8 ahead[32];			/* what is typed ahead, in fewer reads */
static int na, ia;

/* Is there something to read within ms? */
static int ready(long ms)
{
	if (ia < na)
		return 1;
	struct pollfd p;
	p.fd = 0, p.events = POLLIN, p.revents = 0;
	return kpoll(&p, 1, ms) > 0;
}

static int getch(void)
{
	if (ia >= na) {
		ia = 0;
		if ((na = read(0, ahead, sizeof ahead)) <= 0) {	/* hung up */
			na = 0;
			gone = 1;
			bye(0);
		}
	}
	return ahead[ia++];
}

/* After a file transfer: what is still on its way is the transfer's, not keys.
 * A sender that was stopped may have much of a file queued in TCP/IP, so after
 * a failure wait for longer quiet, for as long as two minutes. */
void drain(int failed)
{
	u32 t0 = secs();
	long quiet = failed ? 3000L : 1000L;
	fflush(stdout);
	ia = na;
	if (!ready(quiet))
		return;
	if (failed)
		out("|08Waiting for the rest of it to stop coming...|07\n");
	fflush(stdout);
	do {
		u8 b[256];
		if (read(0, b, sizeof b) <= 0) {	/* hung up */
			gone = 1;
			bye(0);
		}
	} while (ready(quiet) && secs() - t0 < 120);
}

/* The rest of ESC [: which character ended it.  ESC [ rows ; columns R is the
 * answer to detect(), which may come late. */
static int csi(void)
{
	int c, v = 0, n = 0;
	dec = dec22 = 0;
	for (;;) {
		c = getch();
		if (c >= '0' && c <= '9') {
			n = n < 1000 ? n * 10 + c - '0' : n;
			continue;
		}
		if (c == ';') {
			if (!v)
				v = n;
		}
		dec22 |= n == 22;
		if (c == '?')
			dec = 1;
		if (c >= '@')
			break;
		n = 0;
	}
	col = n;
	if (!v)
		v = n;
	if (c == 'R') {
		color = 1;
		if (v >= 10)
			rows = v > 60 ? 60 : v;
	}
	return c;
}

/* Send a question; 1 if the terminal answers with ESC [ ... end. */
static int question(const char *q, int end, long ms)
{
	fputs(q, stdout);
	fflush(stdout);
	while (ready(ms))
		if (getch() == '[')
			return csi() == end;
	return 0;
}

/* Where is the cursor, at the far corner?  Then, after a half block in UTF-8:
 * one column on, if it knows UTF-8.  If not, what is it?  DEC's terminals and
 * their like answer ESC [ ? ..., with a 22 if they have colour; they have no
 * half blocks.  Others, BBS programs among them, have the PC's characters. */
void detect(void)
{
	color = 0;
	if (question("\r\n\033[99;99H\033[6n", 'R', 2000L)) {
		/* A half block is one column if UTF-8 is understood, or if the link
		 * drops the eighth bit (it leaves "b"): é settles it, one column or two. */
		if (question("\r\342\226\200\033[6n", 'R', 2000L) && col == 2)
			cs = question("\r\303\251\033[6n", 'R', 2000L) && col == 2 ? CS_UTF8 : CS_ACS;
		else
			cs = question("\033[c", 'c', 1000L) && dec ? CS_ACS : CS_437;
		pics = (cs != CS_ASCII && cs != CS_ACS) || dec22;
	}
	printf(color ? "\033[2J\033[H" : "\r                    \r");
}

int key(long ms)
{
	static int cr;
	long step;
	int c, n;

	fflush(stdout);
	for (;;) {
		for (;;) {
			if (gone)
				bye(0);
			step = ms >= 0 && ms < 1000 ? ms : 1000;
			if (ready(step))
				break;
			if (gone)
				bye(0);
			if (ontick) {
				ontick();
				fflush(stdout);
			}
			if (ms >= 0 && (ms -= step) <= 0)
				return K_NONE;
		}
		c = getch();
		lastkey = secs();
		n = cr;
		cr = c == '\r';
		if (c == 0 || (c == '\n' && n))		/* telnet: CR NUL or CR LF */
			continue;
		if (c == '\r')
			return '\n';
		if (c != 033)
			return c;
		if (!ready(150L))
			return 033;
		c = getch();
		if (c != '[' && c != 'O')
			continue;
		switch (c == '[' ? csi() : getch()) {
		case 'A': return K_UP;
		case 'B': return K_DOWN;
		case 'C': return K_RIGHT;
		case 'D': return K_LEFT;
		}
	}
}

/* ---- output ---- */

static void put(const char *s)
{
	for (; *s; s++) {
		if (*s == '\n') {
			putchar('\r');
			nlines++;
		}
		putchar(*s);
	}
}

static int pcmap(int c, char *d);

/* The PC's line drawing in DEC's: one letter in the graphics set, or 0.
 * Single and double lines look the same there. */
static int acs(int c)
{
	static const char t[] = "aaaxuuukkuxkjjjkmvwtqnttmlvwtqnvvwwmmllnnjla    ";	/* from 0260 to 0337: a space, none */
	if (c < 0260 || c > 0337)
		return 0;
	c = t[c - 0260];
	return c == ' ' ? 0 : c;
}

/* |nn in s to the terminal's colours, or to nothing: 00-15 the colour of the
 * letters, 16-23 of the ground.  A character from 0200 up is the PC's (line
 * drawing, blocks): the terminal's own for it. */
static void codes(char *d, const char *s, int max)
{
	static const char ansi[] = "04261537";
	int c, g, inacs = 0;
	while (*s && max > 12) {
		g = cs == CS_ACS && color && (u8)*s >= 0260 ? acs((u8)*s) : 0;
		if (inacs && !g) {
			memcpy(d, "\033(B", 3);
			d += 3, max -= 3;
			inacs = 0;
		}
		if (g) {
			if (!inacs) {
				memcpy(d, "\033(0", 3);
				d += 3, max -= 3;
				inacs = 1;
			}
			*d++ = g;
			max--;
			s++;
			continue;
		}
		if (*s == '|' && s[1] >= '0' && s[1] <= '2' && s[2] >= '0' && s[2] <= '9' &&
		    (c = (s[1] - '0') * 10 + s[2] - '0') < 24) {
			s += 3;
			if (color) {
				c = c < 16 ? sprintf(d, "\033[%d;3%cm", c > 7, ansi[c & 7]) :
				    sprintf(d, "\033[4%cm", ansi[c & 7]);
				d += c, max -= c;
			}
			continue;
		}
		if ((u8)*s >= 0200) {
			c = pcmap((u8)*s++, d);
			d += c, max -= c;
			continue;
		}
		*d++ = *s++;
		max--;
	}
	if (inacs) {
		memcpy(d, "\033(B", 3);
		d += 3;
	}
	*d = 0;
}

void out(const char *fmt, ...)
{
	static char f[400], b[700];
	va_list a;
	codes(f, fmt, sizeof f);
	va_start(a, fmt);
	vsnprintf(b, sizeof b, f, a);
	va_end(a);
	put(b);
}

char *dstr(u32 t, char *b)
{
	time_t x = t;
	if (!t)
		strcpy(b, "never");
	else
		strftime(b, 20, "%d %b %y %H:%M", gmtime(&x));
	return b;
}

/* ---- input ---- */

static void prompt(void)
{
	char b[200];
	int i;
	codes(b, inprompt, sizeof b);
	put(b);
	if (hide)
		for (i = 0; inbuf[i]; i++)
			putchar('*');
	else
		put(inbuf);
}

/* Something is to be shown while a line is being typed: clear it away, and
 * afterwards put it back. */
void interrupt(void)
{
	if (inprompt)
		out("\r%s\r", color ? "\033[K" : "                                                                              ");
}
void resume(void)
{
	if (inprompt)
		prompt();
	fflush(stdout);
}

int ask(const char *pr, char *b, int max, int flags)
{
	int n, c, i;
	char *op = inprompt, *ob = inbuf;

	if (!(flags & A_KEEP))
		b[0] = 0;
	n = strlen(b);
	inprompt = (char *)pr;
	inbuf = b;
	hide = flags & A_HIDE;
	prompt();
	for (;;) {
		c = key(-1L);
		if (c == '\n')
			break;
		if ((c == 8 || c == 127) && n) {
			b[--n] = 0;
			out("\b \b");
		} else if (c == 025 || c == 030) {	/* ^U, ^X */
			for (; n; n--)
				out("\b \b");
			b[0] = 0;
		} else if (c >= ' ' && c < 127) {
			if (n >= max - 1) {
				if (!(flags & A_WRAP))
					continue;
				/* the word being typed goes to the next line */
				for (i = n; i > max / 2 && b[i - 1] != ' '; i--)
					;
				if (i <= max / 2 || c == ' ')
					i = n;
				for (; n > i; n--)
					out("\b \b");
				i = strlen(b);
				b[i] = c == ' ' ? 0 : c;	/* buf has room for two more */
				b[i + 1] = 0;
				out("\n");
				inprompt = op, inbuf = ob, hide = 0;
				return n;
			}
			b[n++] = c;
			b[n] = 0;
			putchar(hide ? '*' : c);
		}
	}
	out("\n");
	inprompt = op, inbuf = ob, hide = 0;
	return flags & A_WRAP ? -1 : n;
}

int yes(const char *pr, int def)
{
	int c;
	out("|14%s|07 (%s) ", pr, def ? "Y/n" : "y/N");
	for (;;) {
		c = key(-1L);
		if (c == '\n')
			c = def ? 'y' : 'n';
		c |= 040;
		if (c == 'y' || c == 'n') {
			out("%s\n", c == 'y' ? "Yes" : "No");
			return c == 'y';
		}
	}
}

int more(void)
{
	int c;
	if (nlines < rows - 1)
		return 1;
	out("|08-- more: Enter, N to stop --|07");
	c = key(-1L);
	out("\r%30s\r", "");
	nlines = 0;
	return !(c == 'n' || c == 'N' || c == 'q' || c == 'Q' || c == 033 || c == 3);
}

void anykey(void)
{
	out("|08Press a key|07");
	key(-1L);
	out("\r%14s\r", "");
	nlines = 0;
}

/* What @NAME@ or @NAME:20@ stands for, or 0: from onvar, safe to print, and with
 * a width after the colon, cut or padded to it so that a picture stays square. */
static const char *resolve(const char *tok)
{
	static char b[44];
	char n[12];
	const char *r;
	int w = 0, i, k;
	for (i = 0; tok[i] && tok[i] != ':' && i < 11; i++)
		n[i] = tok[i];
	n[i] = 0;
	if (tok[i] == ':')
		w = atoi(tok + i + 1);
	if (!onvar || !n[0] || !(r = onvar(n)))
		return 0;
	for (k = 0; *r && k < 40; r++, k++)
		b[k] = *r == '|' ? '!' : (u8)*r < ' ' ? ' ' : *r;
	if (w > 40)
		w = 40;
	if (w > 0)
		while (k < w)
			b[k++] = ' ';
	b[w > 0 ? w : k] = 0;
	return b;
}

/* A line of a text file: @NAME@ becomes what onvar says it is. */
static void expand(char *d, const char *s, int max)
{
	char v[14];
	const char *e, *r;
	while (*s && max > 1) {
		if (*s == '@' && (e = strchr(s + 1, '@')) && e - s > 1 && e - s <= (int)sizeof v - 2 && onvar) {
			memcpy(v, s + 1, e - s - 1);
			v[e - s - 1] = 0;
			if ((r = resolve(v))) {
				while (*r && max > 1)
					*d++ = *r++, max--;
				s = e + 1;
				continue;
			}
		}
		*d++ = *s++;
		max--;
	}
	*d = 0;
}

/* The PC's character c, as the terminal has it: d gets 1 to 3 bytes; how many. */
static int pcmap(int c, char *d)
{
	static const u16 uni[128] = {
	0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7, 0x00ea, 0x00eb, 0x00e8, 0x00ef,
	0x00ee, 0x00ec, 0x00c4, 0x00c5, 0x00c9, 0x00e6, 0x00c6, 0x00f4, 0x00f6, 0x00f2, 0x00fb, 0x00f9,
	0x00ff, 0x00d6, 0x00dc, 0x00a2, 0x00a3, 0x00a5, 0x20a7, 0x0192, 0x00e1, 0x00ed, 0x00f3, 0x00fa,
	0x00f1, 0x00d1, 0x00aa, 0x00ba, 0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb,
	0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557,
	0x255d, 0x255c, 0x255b, 0x2510, 0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c, 0x255e, 0x255f,
	0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559,
	0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518, 0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580,
	0x03b1, 0x00df, 0x0393, 0x03c0, 0x03a3, 0x03c3, 0x00b5, 0x03c4, 0x03a6, 0x0398, 0x03a9, 0x03b4,
	0x221e, 0x03c6, 0x03b5, 0x2229, 0x2261, 0x00b1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00f7, 0x2248,
	0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0 };
	static const char plain[] =
		"CueaaaaceeeiiiAAEaAooouuyOUcLYPfaiounNao?--24i<>" ".:#|++++++|+++++++++-++++++++=+++++++++++++#_[]\"" "aBGpSsutFTOd8oe^=+><()~=*..vn2  ";
	u16 u;
	if (c < 128 || cs == CS_437) {
		d[0] = c;
		return 1;
	}
	if (cs == CS_ASCII || cs == CS_ACS) {
		d[0] = plain[c - 128];
		return 1;
	}
	if ((u = uni[c - 128]) < 0x800) {
		d[0] = 0300 | u >> 6;
		d[1] = 0200 | (u & 077);
		return 2;
	}
	d[0] = 0340 | u >> 12;
	d[1] = 0200 | (u >> 6 & 077);
	d[2] = 0200 | (u & 077);
	return 3;
}

static void glyph(int c)
{
	char b[3];
	int i, n = pcmap(c, b);
	for (i = 0; i < n; i++)
		putchar(b[i]);
}

void pcline(const char *s)
{
	while (*s)
		glyph((u8)*s++);
}

/* Open file's picture, or the one shipped: -1 if there is none, or no way to show it. */
static int picopen(const char *file)
{
	char path[40], b[16];
	int fd;
	if (!color || !pics)
		return -1;
	strncpy(b, file, sizeof b - 1);
	b[sizeof b - 1] = 0;
	b[strcspn(b, ".")] = 0;
	sprintf(path, "text/%s.ans", b);
	if ((fd = open(path, O_RDONLY)) < 0) {
		sprintf(path, STOCK "/%s.ans", b);
		fd = open(path, O_RDONLY);
	}
	return fd;
}

/* Editors' pictures often begin ESC [2J ESC [H and may put the cursor where
 * they like; where it is says how much of the screen is used, for more(). */
static void picture(int fd)
{
	u8 b[256];
	char tok[14];
	const char *r;
	int n, i, esc = 0, arg = 0, tn = -1;
	while ((n = read(fd, b, sizeof b)) > 0)
		for (i = 0; i < n; i++) {
			u8 c = b[i];
			if (tn >= 0 && !esc) {		/* inside @...@: is it a code? */
				if (c == '@') {
					tok[tn] = 0;
					if (tn && (r = resolve(tok))) {
						for (; *r; r++)
							glyph((u8)*r);
						tn = -1;
						continue;
					}
					glyph('@');
					for (r = tok; *r; r++)
						glyph((u8)*r);
					tn = 0;		/* this one may begin another */
					continue;
				}
				if (((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ':') && tn < 11) {
					tok[tn++] = c;
					continue;
				}
				glyph('@');
				for (r = tok, tok[tn] = 0; *r; r++)
					glyph((u8)*r);
				tn = -1;
			} else if (c == '@' && !esc && onvar) {
				tn = 0;
				continue;
			}
			if (c == 032 && !esc) {	/* what follows describes the picture */
				n = 0;
				goto end;
			}
			if (esc == 2) {			/* in ESC [ ... */
				if (c >= '0' && c <= '9') {
					if (arg >= 0)	/* the column does not matter */
						arg = arg * 10 + c - '0';
				}
				else if (c == ';' && arg >= 0)
					arg = -1 - arg;	/* the row is done */
				else if (c >= 0100) {	/* the end */
					if (arg < 0)
						arg = -1 - arg;
					if (c == 'H' || c == 'f')
						nlines = arg ? arg - 1 : 0;
					else if (c == 'J' && arg == 2)
						nlines = 0;	/* ANSI.SYS homes too */
					esc = 0;
				}
			} else if (esc == 1)
				esc = c == '[' ? 2 : 0, arg = 0;
			else if (c == 033)
				esc = 1;
			else
				nlines += c == '\n';
			glyph(c);
		}
end:
	if (tn >= 0) {
		glyph('@');
		for (r = tok, tok[tn] = 0; *r; r++)
			glyph((u8)*r);
	}
	close(fd);
	fputs("\033[0m", stdout);
}

/* text/file; a caller's own copy there or the one shipped.  1 if there is one.
 * What is above a line @PICTURE@ is for terminals that cannot show file's
 * picture; the others get that instead. */
int show(const char *file)
{
	int pic, skip;
	char path[40], l[160];
	static char x[240], y[400];
	static struct rd r;
	sprintf(path, "text/%s", file);
	if (access(path, R_OK) < 0)
		sprintf(path, STOCK "/%s", file);
	if (access(path, R_OK) < 0 || rdopen(&r, path) < 0)
		return 0;
	nlines = skip = 0;
	if ((pic = picopen(file)) >= 0) {
		while (!skip && rdline(&r, l, sizeof l) >= 0)
			skip = !strcmp(l, "@PICTURE@");
		rdclose(&r);		/* no such line: no picture */
		if (rdopen(&r, path) < 0) {
			close(pic);
			return 0;
		}
	}
	while (rdline(&r, l, sizeof l) >= 0) {
		if (!strcmp(l, "@PICTURE@")) {
			if (skip)
				picture(pic);
			skip = 0;
			continue;
		}
		if (skip)
			continue;
		expand(x, l, sizeof x);
		codes(y, x, sizeof y);
		put(y);
		put("\n");
		if (!more())
			break;
	}
	rdclose(&r);
	if (pic >= 0)
		close(pic);		/* again, if it was shown: no harm */
	out("|07");
	return 1;
}
