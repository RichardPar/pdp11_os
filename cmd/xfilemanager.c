/* xfilemanager [-d NODE::n] [directory] - files in a window on another
 * node's X server.  Click to select, double-click to open: a directory is
 * entered, a file opened in xviewer.  The buttons make, rename and delete,
 * and Edit opens xedit.  Keys:
 * arrows, Page Up and Down, Home, End, Return, Backspace (up).  The
 * display is also taken from $DISPLAY. */
#include <xui.h>
#include <signal.h>
#include <time.h>
#include <sys/wait.h>

#define W 600
#define H 440
#define PATHY 34	/* the path, then the column heads */
#define LIST 76
#define ROWH 18
#define ROWS 18
#define STATUS (LIST + ROWS * ROWH + 4)
#define MAXFILES 400
#define PATHLEN PATH_MAX
#define POOL 12000		/* the names, one after another */

static struct entry {
	char *name;
	u16 mode;
	long size;
	long mtime;
} file[MAXFILES];

static const char *display;
static char cwd[PATHLEN] = "/";
static char message[100];
static char pool[POOL];
static int nfiles, top, sel = -1, truncated, longest = DIRSIZ;
static int lastclick = -1;
static unsigned long lasttime;

/* a name being typed, for New folder and Rename */
static int asking;		/* 0, or the button asking */
static char typed[NAME_MAX + 1];
static int sure;		/* Delete has been clicked once */

enum { B_UP, B_HOME, B_VIEW, B_EDIT, B_NEW, B_RENAME, B_DELETE, NBUTTON };
static const char *const button[NBUTTON] = {
	"Up", "Home", "View", "Edit", "New folder", "Rename", "Delete"
};
static int isdir(const struct entry *e) { return (e->mode & S_IFMT) == S_IFDIR; }

/* ".." first, then directories, then the rest, each by name */
static int order(const void *a, const void *b)
{
	const struct entry *x = a, *y = b;
	if (!strcmp(x->name, ".."))
		return -1;
	if (!strcmp(y->name, ".."))
		return 1;
	if (isdir(x) != isdir(y))
		return isdir(y) - isdir(x);
	return strcmp(x->name, y->name);
}

/* cwd and name, in p; 0 if too long */
static int join(char *p, const char *name)
{
	if (strlen(cwd) + strlen(name) + 2 > PATHLEN)
		return 0;
	strcpy(p, cwd);
	if (p[strlen(p) - 1] != '/')
		strcat(p, "/");
	strcat(p, name);
	return 1;
}

static int load(void)
{
	struct direct *de;
	struct stat st;
	char p[PATHLEN];
	struct entry *e;
	DIR *d = opendir(cwd);
	int used = 0;

	nfiles = truncated = 0;
	longest = namemax(cwd);
	if (!d) {
		snprintf(message, sizeof message, "%s", strerror(errno));
		return -1;
	}
	while ((de = readdir(d))) {
		if (nfiles == MAXFILES || used + de->d_namlen >= POOL) {
			truncated = 1;
			break;
		}
		e = &file[nfiles];
		if (!strcmp(de->d_name, ".") || (!strcmp(de->d_name, "..") && !strcmp(cwd, "/")))
			continue;
		if (!join(p, de->d_name) || stat(p, &st) < 0)
			continue;
		e->name = strcpy(pool + used, de->d_name);
		used += de->d_namlen + 1;
		e->mode = st.st_mode;
		e->size = st.st_size;
		e->mtime = st.st_mtime;
		nfiles++;
	}
	closedir(d);
	qsort(file, nfiles, sizeof file[0], order);
	return 0;
}

/* ---- drawing ---- */

static void status(void)
{
	char b[100];
	if (asking)
		snprintf(b, sizeof b, "%s: %s_   (Return, or Esc to give up)",
			 asking == B_NEW ? "New folder" : "Rename to", typed);
	else if (message[0])
		strcpy(b, message);
	else
		snprintf(b, sizeof b, "%d items%s", nfiles, truncated ? " (more not shown)" : "");
	ui_say(message[0] || asking ? C_HOT : C_DIM, C_PANEL, 8, STATUS + 17, 96, b);
}

static void row(int r)
{
	int i = top + r, y = LIST + r * ROWH, bg = i == sel ? C_SEL : r & 1 ? C_STRIPE : C_BG;
	struct entry *e;
	char b[40];
	time_t t;
	struct tm tm;

	ui_fill(bg, 0, y, W - 12, ROWH);
	if (i >= nfiles)
		return;
	e = &file[i];
	if (isdir(e)) {			/* a folder, or a sheet of paper */
		ui_fill(C_HOT, 8, y + 3, 7, 3);
		ui_fill(C_HOT, 8, y + 5, 16, 10);
	} else {
		ui_fill(C_PAPER, 10, y + 2, 11, 14);
		ui_fill(bg, 18, y + 2, 3, 3);
		if (e->mode & 0111)	/* a program */
			ui_fill(C_SEL, 12, y + 7, 7, 5);
	}
	if (strlen(e->name) > DIRSIZ) {	/* the column has room for DIRSIZ */
		snprintf(b, sizeof b, "%.*s>", DIRSIZ - 1, e->name);
		ui_say(isdir(e) ? C_PINK : C_TEXT, bg, 32, y + 13, DIRSIZ, b);
	} else
		ui_say(isdir(e) ? C_PINK : C_TEXT, bg, 32, y + 13, DIRSIZ, e->name);
	if (isdir(e))
		strcpy(b, "         -");
	else
		snprintf(b, sizeof b, "%10ld", e->size);
	ui_say(C_TEXT, bg, 140, y + 13, 10, b);
	snprintf(b, sizeof b, "%04o", e->mode & 07777);
	ui_say(C_DIM, bg, 230, y + 13, 4, b);
	t = e->mtime;
	localtime_r(&t, &tm);
	strftime(b, sizeof b, "%d %b %Y %H:%M", &tm);
	ui_say(C_DIM, bg, 290, y + 13, 17, b);
}

static void rows(void)
{
	int r;
	for (r = 0; r < ROWS; r++)
		row(r);
	ui_scrollbar(W - 10, LIST, ROWS * ROWH, top, ROWS, nfiles);
}

static void everything(void)
{
	ui_fill(C_BG, 0, 0, W, H);
	ui_buttons(button, NBUTTON, W);
	ui_say(C_PINK, C_BG, 8, PATHY + 17, 96, cwd);
	ui_fill(C_SEL, 0, LIST - 18, W, 18);
	ui_say(C_TEXT, C_SEL, 32, LIST - 5, 4, "Name");
	ui_say(C_TEXT, C_SEL, 176, LIST - 5, 4, "Size");
	ui_say(C_TEXT, C_SEL, 230, LIST - 5, 4, "Mode");
	ui_say(C_TEXT, C_SEL, 290, LIST - 5, 7, "Changed");
	rows();
	ui_fill(C_PANEL, 0, STATUS, W, H - STATUS);
	status();
}

/* ---- moving about ---- */

static void say_error(const char *what)
{
	snprintf(message, sizeof message, "%s: %s", what, strerror(errno));
	status();
}

static void choose(int i)
{
	int was = sel, oldtop = top;
	if (!nfiles)
		return;
	sel = i < 0 ? 0 : i >= nfiles ? nfiles - 1 : i;
	if (sel < top)
		top = sel;
	if (sel >= top + ROWS)
		top = sel - ROWS + 1;
	if (top != oldtop)
		rows();
	else {
		if (was >= top && was < top + ROWS)
			row(was - top);
		row(sel - top);
	}
}

static void scroll(int by)
{
	int to = top + by;
	if (to > nfiles - ROWS)
		to = nfiles - ROWS;
	if (to < 0)
		to = 0;
	if (to == top)
		return;
	top = to;
	rows();
}

static void enter(const char *dir)
{
	char old[PATHLEN];
	strcpy(old, cwd);
	if (chdir(dir) < 0 || !getcwd(cwd, sizeof cwd)) {
		say_error(dir);
		strcpy(cwd, old);
		chdir(cwd);
		return;
	}
	if (load() < 0) {		/* may not be read: stay */
		strcpy(cwd, old);
		chdir(cwd);
		load();
		everything();
		return;
	}
	top = 0;
	sel = lastclick = -1;
	everything();
}

static void up(void)
{
	char from[NAME_MAX + 1];
	int i;
	if (!strcmp(cwd, "/"))
		return;
	strncpy(from, strrchr(cwd, '/') + 1, NAME_MAX);
	from[NAME_MAX] = 0;
	enter("..");
	for (i = 0; i < nfiles; i++)	/* where we came from */
		if (!strcmp(file[i].name, from))
			choose(i);
}

/* the selected file, in another program's window */
static void another(const char *program)
{
	char p[PATHLEN], *av[5];
	int pid;

	if (sel < 0 || (file[sel].mode & S_IFMT) != S_IFREG || !join(p, file[sel].name))
		strcpy(message, "choose a file first");
	else if ((pid = fork()) == 0) {
		close(ui_d.fd);
		av[0] = (char *)program + 5;	/* past /bin/ */
		av[1] = "-d";
		av[2] = (char *)display;
		av[3] = p;
		av[4] = 0;
		execv(program, av);
		_exit(1);
	} else
		snprintf(message, sizeof message, pid < 0 ? "no more processes" : "starting %s...",
			 program + 5);
	status();
}

static void open_selected(void)
{
	if (sel < 0)
		return;
	if (!strcmp(file[sel].name, ".."))
		up();
	else if (isdir(&file[sel]))
		enter(file[sel].name);
	else
		another("/bin/xviewer");
}

/* read the directory again, keeping the place, with name selected */
static void refresh(const char *name)
{
	int i;
	load();
	sel = lastclick = -1;
	if (top > nfiles - 1)
		top = 0;
	everything();
	for (i = 0; name && i < nfiles; i++)
		if (!strcmp(file[i].name, name))
			choose(i);
}

static void delete_selected(void)
{
	char p[PATHLEN];

	if (sel < 0 || !strcmp(file[sel].name, "..") || !join(p, file[sel].name)) {
		strcpy(message, "choose what to delete");
		status();
		return;
	}
	if (!sure) {
		sure = 1;
		snprintf(message, sizeof message, "click Delete again to delete %s", file[sel].name);
		status();
		return;
	}
	sure = 0;
	if ((isdir(&file[sel]) ? rmdir(p) : unlink(p)) < 0) {
		say_error(file[sel].name);	/* a directory must be empty */
		return;
	}
	snprintf(message, sizeof message, "deleted %s", file[sel].name);
	refresh(0);
}

static void answered(void)
{
	char from[PATHLEN], to[PATHLEN];
	struct stat st;
	int what = asking;

	asking = 0;
	if (!typed[0] || !join(to, typed)) {
		status();
		return;
	}
	/* rename() would remove what is there */
	if (stat(to, &st) == 0) {
		snprintf(message, sizeof message, "%s is there already", typed);
		status();
		return;
	}
	if (what == B_NEW) {
		if (mkdir(to, 0755) < 0) {
			say_error(typed);
			return;
		}
	} else if (sel < 0 || !join(from, file[sel].name) || rename(from, to) < 0) {
		say_error(typed);
		return;
	}
	refresh(typed);
}

static void press(int b)
{
	if (b != B_DELETE)
		sure = 0;
	asking = 0;
	message[0] = 0;
	switch (b) {
	case B_UP: up(); break;
	case B_HOME: enter(getenv("HOME") ? getenv("HOME") : "/"); break;
	case B_VIEW: another("/bin/xviewer"); break;
	case B_EDIT: another("/bin/xedit"); break;
	case B_NEW:
	case B_RENAME:
		if (b == B_RENAME && (sel < 0 || !strcmp(file[sel].name, "..")))
			strcpy(message, "choose what to rename");
		else if (b == B_RENAME && isdir(&file[sel]))
			strcpy(message, "directories cannot be renamed here");
		else {
			asking = b;
			strcpy(typed, b == B_RENAME ? file[sel].name : "");
		}
		status();
		break;
	case B_DELETE: delete_selected(); break;
	}
}

static void key(unsigned k)
{
	int n = strlen(typed);

	if (k >= 0xffe1 && k <= 0xffee)		/* Shift and its like */
		return;
	if (asking) {
		if (k == 0xff0d || k == 0xff8d) {
			answered();
			return;
		}
		if (k == 0xff1b)
			asking = 0;
		else if (k == 0xff08 && n)
			typed[n - 1] = 0;
		else if (k > ' ' && k < 127 && k != '/' && n < longest) {
			typed[n] = k;
			typed[n + 1] = 0;
		}
		status();
		return;
	}
	if (message[0]) {
		message[0] = 0;
		sure = 0;
		status();
	}
	switch (k) {
	case 0xff52: choose(sel - 1); break;
	case 0xff54: choose(sel + 1); break;
	case 0xff55: choose(sel - ROWS); break;
	case 0xff56: choose(sel + ROWS); break;
	case 0xff50: choose(0); break;
	case 0xff57: choose(nfiles - 1); break;
	case 0xff0d: case 0xff8d: open_selected(); break;
	case 0xff08: up(); break;
	case 0xffff: press(B_DELETE); break;
	}
}

static void click(const struct xevent *e)
{
	int i;

	if (e->code == 4 || e->code == 5) {	/* the wheel */
		scroll(e->code == 4 ? -3 : 3);
		return;
	}
	if (e->code != 1)
		return;
	if ((i = ui_button(e->x, e->y, NBUTTON)) >= 0) {
		press(i);
		return;
	}
	if (e->y < LIST || e->y >= LIST + ROWS * ROWH)
		return;
	if (e->x >= W - 12) {		/* the bar: a page that way */
		scroll(e->y < LIST + ROWS * ROWH / 2 ? -ROWS : ROWS);
		return;
	}
	i = top + (e->y - LIST) / ROWH;
	if (i >= nfiles)
		return;
	sure = asking = 0;
	message[0] = 0;
	status();
	if (i == lastclick && e->time - lasttime < 500) {
		lastclick = -1;
		choose(i);
		open_selected();
		return;
	}
	lastclick = i;
	lasttime = e->time;
	choose(i);
}

int main(int argc, char **argv)
{
	struct xevent e;
	int i, st, redraw = 0;
	const char *start = 0;

	display = getenv("DISPLAY");
	for (i = 1; i < argc; i++)
		if (!strcmp(argv[i], "-d") && i + 1 < argc)
			display = argv[++i];
		else if (argv[i][0] != '-' && !start)
			start = argv[i];
		else
			break;
	if (i != argc || !display) {
		fprintf(stderr, "usage: xfilemanager [-d NODE::n] [directory]\n");
		return 2;
	}
	if (chdir(start ? start : ".") < 0 || !getcwd(cwd, sizeof cwd)) {
		perror(start ? start : ".");
		return 1;
	}
	if (load() < 0) {
		fprintf(stderr, "xfilemanager: %s: %s\n", cwd, message);
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);
	ui_open(display, "files (PDP-11)", W, H);
	for (;;) {
		if (xnext(&ui_d, &e, redraw ? 0 : 1000)) {
			if (e.type == X_Expose && !e.count)
				redraw = 1;
			else if (e.type == X_KeyPress)
				key(xkeysym(&ui_d, e.code, e.state));
			else if (e.type == X_ButtonPress)
				click(&e);
			else if (e.type == X_ClientMessage && e.closed)
				return 0;
			continue;
		}
		/* a program done: it may have changed what is here */
		while (waitpid(-1, &st, WNOHANG) > 0) {
			static char was[NAME_MAX + 1];
			was[0] = 0;
			if (sel >= 0)
				strcpy(was, file[sel].name);
			refresh(was);
		}
		if (redraw) {
			redraw = 0;
			everything();
		}
	}
}
