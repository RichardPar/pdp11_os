/* edit: small full-screen editor for a 24x80 VT100.  Text lives in a gap
 * buffer above the program's data. */
#include <libc.h>

#define CAP 40000u
#define ROWS 22			/* text rows; then status and help */
#define COLS 79
#define CTL(c) ((c) & 037)
enum { UP = 256, DOWN, RIGHT, LEFT, HOME, END, PGUP, PGDN, DEL };

extern char end[];
static char *b;				/* text: b[0..gs) b[ge..CAP) */
static unsigned gs, ge, p, top;		/* gap, cursor, first line shown */
static char shadow[ROWS + 2][COLS], cut[2048], find[40], msg[COLS + 1];
static unsigned ncut;
static int mod, ttyf = -1;
static char *file;

static unsigned len(void) { return CAP - (ge - gs); }
static char at(unsigned i) { return i < gs ? b[i] : b[i + (ge - gs)]; }

static void gap(unsigned i)
{
	while (gs > i)
		b[--ge] = b[--gs];
	while (gs < i)
		b[gs++] = b[ge++];
}
static int insert(char c)
{
	if (gs == ge) {
		strcpy(msg, "buffer full");
		return -1;
	}
	gap(p);
	b[gs++] = c;
	p++;
	mod = 1;
	return 0;
}
static void del(void)			/* character at the cursor */
{
	if (p < len()) {
		gap(p);
		ge++;
		mod = 1;
	}
}
static unsigned bol(unsigned i) { while (i && at(i - 1) != '\n') i--; return i; }
static unsigned eol(unsigned i) { while (i < len() && at(i) != '\n') i++; return i; }
static unsigned next(unsigned i) { i = eol(i); return i < len() ? i + 1 : i; }

static int col(unsigned i)
{
	unsigned j;
	int c = 0;
	for (j = bol(i); j < i; j++)
		c = at(j) == '\t' ? (c | 7) + 1 : c + 1;
	return c;
}
/* Position of column c in the line starting at i. */
static unsigned tocol(unsigned i, int c)
{
	int k = 0;
	while (k < c && i < len() && at(i) != '\n') {
		k = at(i) == '\t' ? (k | 7) + 1 : k + 1;
		if (k > c)
			break;
		i++;
	}
	return i;
}
static void up(void)
{
	int c = col(p);
	unsigned i = bol(p);
	if (i)
		p = tocol(bol(i - 1), c);
}
static void down(void)
{
	int c = col(p);
	unsigned e = eol(p);
	if (e < len())
		p = tocol(e + 1, c);
}

/* Show one row, sending only the part that changed. */
static void put(int r, const char *s)
{
	char *o = shadow[r];
	int i, j;
	for (i = 0; i < COLS && s[i] == o[i]; i++)
		;
	if (i == COLS)
		return;
	for (j = COLS; s[j - 1] == o[j - 1]; j--)
		;
	printf("\033[%d;%dH", r + 1, i + 1);
	for (; i < j; i++)
		putchar(o[i] = s[i]);
}
static void text(int r, const char *s)
{
	char row[COLS];
	int i;
	memset(row, ' ', COLS);
	for (i = 0; i < COLS && s[i]; i++)
		row[i] = s[i];
	put(r, row);
}
static void clear(void)
{
	memset(shadow, ' ', sizeof shadow);
	printf("\033[0m\033[H\033[2J");
}

static void draw(void)
{
	char row[COLS];
	unsigned i, t;
	int r, c, left, cr = 0, cc = col(p);

	t = bol(p);
	if (t < top)
		top = t;
	for (r = 0, i = top; i < t; i = next(i))
		r++;
	for (; r >= ROWS; r--)
		top = next(top);
	cr = r;
	left = cc < COLS - 1 ? 0 : (cc - 38) / 40 * 40;
	for (i = top, r = 0; r < ROWS; r++) {
		memset(row, ' ', COLS);
		for (c = 0; i < len() && at(i) != '\n'; i++) {
			char ch = at(i);
			if (ch == '\t') {
				c = (c | 7) + 1;
				continue;
			}
			if (c >= left && c - left < COLS)
				row[c - left] = ch < ' ' || ch > '~' ? '?' : ch;
			c++;
		}
		if (i < len())
			i++;
		put(r, row);
	}
	if (!msg[0]) {
		strcpy(msg, mod ? "* " : "  ");
		strncpy(msg + 2, file, 60);
		msg[62] = 0;
	}
	text(ROWS, msg);
	msg[0] = 0;
	text(ROWS + 1, "^O save  ^X exit  ^W find  ^K cut line  ^U paste  ^Y/^V page  ^L redraw");
	printf("\033[%d;%dH", cr + 1, cc - left + 1);
	flush();
}

static void __attribute__((noreturn)) quit(int rc)
{
	if (ttyf >= 0)
		stty(0, ttyf);
	printf("\033[%d;1H\r\n", ROWS + 2);
	exit(rc);
}

static int rd(void)
{
	char c;
	int r;
	while ((r = read(0, &c, 1)) < 0 && errno == EINTR)
		;
	if (r != 1)
		quit(1);
	return c & 0377;
}
static int key(void)
{
	static int cr;
	int c, n;
	for (;;) {
		c = rd();
		n = cr;
		cr = c == '\r';
		if (c == 0 || (c == '\n' && n))	/* telnet sends CR NUL or CR LF */
			continue;
		if (c != 033)
			return c == '\r' ? '\n' : c;
		c = rd();
		if (c != '[' && c != 'O')
			continue;
		c = rd();
		if (c >= '0' && c <= '9') {
			for (n = 0; c >= '0' && c <= '9'; c = rd())
				n = n * 10 + c - '0';
			if (c != '~')
				continue;
			switch (n) {
			case 1: case 7: return HOME;
			case 4: case 8: return END;
			case 3: return DEL;
			case 5: return PGUP;
			case 6: return PGDN;
			}
			continue;
		}
		switch (c) {
		case 'A': return UP;
		case 'B': return DOWN;
		case 'C': return RIGHT;
		case 'D': return LEFT;
		case 'H': return HOME;
		case 'F': return END;
		}
	}
}

/* Edit s on the status line; 0 if cancelled. */
static int ask(const char *q, char *s, int max)
{
	char l[COLS + 1];
	int n = strlen(s), c;
	for (;;) {
		strcpy(l, q);
		strcat(l, s);
		text(ROWS, l);
		printf("\033[%d;%dH", ROWS + 1, strlen(l) + 1);
		flush();
		c = key();
		if (c == '\n')
			return 1;
		if (c == CTL('c') || c == CTL('g'))
			return 0;
		if ((c == '\b' || c == 0177) && n)
			s[--n] = 0;
		else if (c >= ' ' && c < 0177 && n < max - 1) {
			s[n++] = c;
			s[n] = 0;
		}
	}
}

static int wr(int fd, const char *s, unsigned n)
{
	int r;
	while (n) {
		if ((r = write(fd, s, n > 8192 ? 8192 : n)) <= 0)
			return -1;
		s += r;
		n -= r;
	}
	return 0;
}
static int save(void)
{
	int fd = open(file, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fd < 0 || wr(fd, b, gs) < 0 || wr(fd, b + ge, CAP - ge) < 0) {
		strcpy(msg, "NOT SAVED: ");
		strcat(msg, strerror(errno));
		if (fd >= 0)
			close(fd);
		return -1;
	}
	close(fd);
	mod = 0;
	strcpy(msg, "saved");
	return 0;
}

static void search(void)
{
	unsigned i, k, n, l = len();
	if (!ask("Find: ", find, sizeof find) || !(n = strlen(find)))
		return;
	for (k = 1; k <= l; k++) {		/* from the cursor, wrapping */
		unsigned j = 0;
		i = p + k;
		if (i >= l)
			i -= l;
		while (j < n && i + j < l && at(i + j) == find[j])
			j++;
		if (j == n) {
			p = i;
			return;
		}
	}
	strcpy(msg, "not found");
}

static void load(void)
{
	struct stat st;
	int fd, n;
	if (stat(file, &st) < 0) {
		if (errno == ENOENT) {
			strcpy(msg, "new file");
			return;
		}
	} else if ((st.st_mode & S_IFMT) != S_IFREG) {
		fdprintf(2, "edit: %s: not a regular file\n", file);
		exit(1);
	} else if (st.st_size > CAP) {
		fdprintf(2, "edit: %s: larger than %u bytes\n", file, CAP);
		exit(1);
	}
	if ((fd = open(file, O_RDONLY)) < 0) {
		perror(file);
		exit(1);
	}
	while (gs < CAP && (n = read(fd, b + gs, CAP - gs > 8192 ? 8192 : CAP - gs)) != 0) {
		if (n < 0) {
			perror(file);
			exit(1);
		}
		gs += n;
	}
	close(fd);
}

int main(int argc, char **argv)
{
	int c, i, lastcut = 0;

	if (argc != 2) {
		fdprintf(2, "usage: edit file\n");
		return 1;
	}
	file = argv[1];
	b = end;
	ge = CAP;
	if (brk((void *)((unsigned)b + CAP)) < 0) {
		perror("edit");
		return 1;
	}
	if ((ttyf = gtty(0)) < 0) {
		fdprintf(2, "edit: not a terminal\n");
		return 1;
	}
	load();
	stty(0, T_RAW);
	clear();
	for (;;) {
		draw();
		c = key();
		if (c != CTL('k'))
			lastcut = 0;
		switch (c) {
		case UP: up(); break;
		case DOWN: down(); break;
		case LEFT: if (p) p--; break;
		case RIGHT: if (p < len()) p++; break;
		case HOME: case CTL('a'): p = bol(p); break;
		case END: p = eol(p); break;
		case PGUP: case CTL('y'): for (i = 0; i < ROWS - 2; i++) up(); break;
		case PGDN: case CTL('v'): for (i = 0; i < ROWS - 2; i++) down(); break;
		case DEL: case CTL('d'): del(); break;
		case '\b': case 0177: if (p) { p--; del(); } break;
		case CTL('l'): clear(); break;
		case CTL('w'): search(); break;
		case CTL('o'): save(); break;
		case CTL('k'): {
			unsigned s = bol(p), n = next(p) - s;
			if (!lastcut)
				ncut = 0;
			if (ncut + n > sizeof cut) {
				strcpy(msg, "cut buffer full");
				break;
			}
			for (p = s; n; n--) {
				cut[ncut++] = at(p);
				del();
			}
			lastcut = 1;
			break;
		}
		case CTL('u'): {
			unsigned n;
			for (n = 0; n < ncut && insert(cut[n]) == 0; n++)
				;
			break;
		}
		case CTL('x'):
			if (mod) {
				char a[4];
				a[0] = 0;
				if (!ask("Save changes? (y/n, ^C to go on editing) ", a, sizeof a))
					break;
				if (a[0] == 'y' || a[0] == 'Y') {
					if (save() < 0)
						break;
				} else if (a[0] != 'n' && a[0] != 'N')
					break;
			}
			quit(0);
		default:
			if (c == '\n' || c == '\t' || (c >= ' ' && c < 0177))
				insert(c);
		}
	}
}
