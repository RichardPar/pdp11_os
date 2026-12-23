/* bbsadm: the sysop's program.
 *
 *	bbsadm		the screens: root, or a sysop from the BBS's menu
 *	bbsadm -i	set the BBS up: the user "bbs", BBSDIR, the sysop (root)
 *	bbsadm -m	upkeep, for cron: old messages, the log, leftovers
 *	bbsadm -a	file areas from a list on the standard input (adsetup.c)
 *
 * As root it becomes the user bbs once it has done what only root may, so
 * that everything in BBSDIR belongs to that user. */
#include "bbsadm.h"

static const char *const pname[NPAGE] = {"Nodes", "Users", "Messages", "Files", "Doors", "Texts", "Settings", "Log"};
static const char *const help[NPAGE] = {	/* the status line: ~ ~ is a key */
	" ~P~age  ~C~all to chat  ~K~ick off  ~1~-~8~ pages  ~F10~ menu  ~Q~ quit",
	" ~Enter~ edit  ~P~assword  ~L~ock  ~D~elete  ~/~ find  ~F10~ menu  ~Q~ quit",
	" ~Enter~ edit  ~A~dd  ~R~ead  ~X~ purge  ~D~rop  ~F10~ menu  ~Q~ quit",
	" ~Enter~ open  ~Right~/~Left~ unfold  ~A~dd  ~E~dit  ~M~ove  ~D~rop  ~F10~ menu  ~Q~ quit",
	" ~Enter~ edit  ~A~dd  ~U~p  ~D~elete  ~F10~ menu  ~Q~ quit",
	" ~Enter~ edit  ~D~ back to the text as shipped  ~F10~ menu  ~Q~ quit",
	" ~Enter~ change  ~F10~ menu  ~Q~ quit",
	" ~1~-~8~ pages  ~F10~ menu  ~Q~ quit",
};
int inarea = -1;			/* the files page shows this area's files */
struct farea fa;
int page, sel, top, count;
int idx[512];			/* the record behind each row */
char note[80];

void status(const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	vsnprintf(note, sizeof note, fmt, a);
	va_end(a);
}


static tui_win *mw;			/* the window all the pages are drawn in */

const char *pagetitle(void)
{
	return inarea >= 0 ? "Files" : pname[page];
}

static int waiting;			/* uploads that wait for the sysop */

/* ---- asking, in boxes in the middle ---- */

int esc;				/* Esc was pressed: the rest of what the key asks is not asked */

int field(const char *label, char *v, int max)	/* 1 if changed */
{
	char b[100];
	int n = max > (int)sizeof b ? (int)sizeof b : max;
	if (esc)
		return 0;
	strncpy(b, v, n - 1);
	b[n - 1] = 0;
	if (!tui_input(pagetitle(), label, b, n)) {
		esc = 1;
		return 0;
	}
	clean(b);
	if (!strcmp(b, v))
		return 0;
	strcpy(v, b);
	return 1;
}
long numfield(const char *label, long v, long lo, long hi)
{
	char b[12], t[40];
	long n;
	for (;;) {
		sprintf(b, "%ld", v);
		if (esc || !tui_input(pagetitle(), label, b, sizeof b)) {
			esc = 1;
			return v;
		}
		n = atol(b);
		if (b[0] >= '0' && b[0] <= '9' && n >= lo && n <= hi)
			return n;
		sprintf(t, "Give a number from %ld to %ld.", lo, hi);
		tui_msgbox("Not that", t, TB_OK);
	}
}
int sure(const char *q)
{
	return tui_msgbox("Are you sure?", q, TB_YESNO) == TR_YES;
}

/* ---- the menu bar: the pages, and what the keys of this page do ---- */

#define ACT(t, c) {t, c, c, 0}
static const struct tui_item pagem[] = {
	{"~N~odes", 1000 + P_NODES, '1', 0}, {"~U~sers", 1000 + P_USERS, '2', 0},
	{"~M~essages", 1000 + P_MSGS, '3', 0}, {"~F~iles", 1000 + P_FILES, '4', 0},
	{"~D~oors", 1000 + P_DOORS, '5', 0}, {"~T~exts", 1000 + P_TEXT, '6', 0},
	{"~S~ettings", 1000 + P_SET, '7', 0}, {"~L~og", 1000 + P_LOG, '8', 0},
	TUI_SEP, {"~Q~uit", 'q', 'q', 0},
};
static const struct tui_item nodem[] = {ACT("~P~age the caller", 'p'), ACT("~C~all to the chat room", 'c'), ACT("~K~ick off", 'k')};
static const struct tui_item userm[] = {ACT("~E~dit level and time", '\n'), ACT("Change ~p~assword", 'p'),
	ACT("~L~ock or unlock", 'l'), ACT("~D~elete", 'd'), ACT("~F~ind", '/')};
static const struct tui_item msgm[] = {ACT("~E~dit the area", '\n'), ACT("~A~dd an area", 'a'), ACT("~R~ead messages", 'r'),
	ACT("P~u~rge old messages", 'x'), ACT("~D~rop the area", 'd')};
static const struct tui_item filem[] = {ACT("~O~pen or fold", '\n'), ACT("~A~dd in it", 'a'), ACT("~E~dit", 'e'),
	ACT("~M~ove", 'm'), ACT("~F~iles in it", 'f'), ACT("~D~rop", 'd')};
static const struct tui_item areafm[] = {ACT("Descri~b~e", '\n'), ACT("Appro~v~e", 'y'), ACT("~D~elete", 'd'),
	ACT("~S~can the directory", 's'), {"Back to the areas", 033, TK_ESC, 0}};
static const struct tui_item doorm[] = {ACT("~E~dit", '\n'), ACT("~A~dd", 'a'), ACT("Move ~u~p", 'u'), ACT("~D~elete", 'd')};
static const struct tui_item textm[] = {ACT("~E~dit in the editor", '\n'), ACT("~D~iscard your own", 'd')};
static const struct tui_item setm[] = {ACT("~C~hange", '\n')};

static void setbar(void)
{
	static struct tui_menu m[2] = {{"~P~age", pagem, sizeof pagem / sizeof pagem[0]}};
	m[1].title = "~A~ctions";
	m[1].n = 0;
	if (inarea >= 0)
		m[1].items = areafm, m[1].n = 5;
	else
		switch (page) {
		case P_NODES: m[1].items = nodem, m[1].n = 3; break;
		case P_USERS: m[1].items = userm, m[1].n = 5; break;
		case P_MSGS: m[1].items = msgm, m[1].n = 5; break;
		case P_FILES: m[1].items = filem, m[1].n = 6; break;
		case P_DOORS: m[1].items = doorm, m[1].n = 4; break;
		case P_TEXT: m[1].items = textm, m[1].n = 2; break;
		case P_SET: m[1].items = setm, m[1].n = 1; break;
		}
	tui_menubar(m, m[1].n ? 2 : 1);
	tui_status(inarea >= 0 ?
		   " ~Enter~ describe  ~Y~ approve  ~D~elete  ~S~can the directory  ~Esc~ back  ~F10~ menu" : help[page]);
}

/* ---- the files page can show an area's files instead ---- */
char *fdat(int a)
{
	static char p[16];
	sprintf(p, "files/%02d.dat", a);
	return p;
}

const char *const texts[NTEXTS] = {"welcome.txt", "main.txt", "messages.txt", "mail.txt", "files.txt",
	"newuser.txt", "goodbye.txt", "bulletin1.txt", "bulletin2.txt", "bulletin3.txt", "bulletin4.txt",
	"bulletin5.txt"};

const char *const sname[9] = {"Name of the BBS", "Sysop (gets mail to \"sysop\")", "New callers may join (1 or 0)",
	"Level of a new caller", "Minutes a day (0: no limit)", "Idle minutes allowed (0: any)",
	"KB to keep free on the disk", "Largest upload, KB (0: any)", "Wrong passwords to lock (0: no)"};

/* ---- the file areas as a tree ---- */

int want = -1;			/* the area to put the highlight on, once the rows are made */
u8 collapsed[MAXFAREA];		/* its areas are not shown */
u8 fpar[MAXFAREA], fuse[MAXFAREA], fkind[MAXFAREA];
static u8 seen[MAXFAREA];

int nch(int i)			/* areas under area i */
{
	int j, n = 0;
	for (j = 0; j < MAXFAREA; j++)
		n += fuse[j] && fpar[j] == i + 1;
	return n;
}

/* The lines that lead to area i in the tree: | for each level above that has more after it, then the
 * corner or tee.  Nothing for the top. */
static void prefix(int i, char *out)
{
	int chain[8], m = 0, k, j, last;
	out[0] = 0;
	for (k = i; fpar[k] && m < 8; k = fpar[k] - 1)
		chain[m++] = k;
	for (k = m - 1; k >= 0; k--) {
		for (last = 1, j = chain[k] + 1; j < MAXFAREA; j++)
			if (fuse[j] && fpar[j] == fpar[chain[k]])
				last = 0;
		strcat(out, k ? (last ? "   " : "\263  ") : (last ? "\300\304 " : "\303\304 "));
	}
}

static void walk(int up, int depth)
{
	int i;
	for (i = 0; i < MAXFAREA; i++) {
		if (!fuse[i] || seen[i] || fpar[i] != up || count >= MAXFAREA)
			continue;
		seen[i] = 1;
		idx[count++] = i;
		if (!collapsed[i] && depth < 6)
			walk(i + 1, depth + 1);
	}
}

static void fatree(void)
{
	struct farea x;
	int i;
	memset(fuse, 0, sizeof fuse);
	memset(seen, 0, sizeof seen);
	for (i = 0; i < MAXFAREA; i++)
		if (rget("fareas.dat", i, &x, sizeof x) && x.used)
			fuse[i] = 1, fpar[i] = x.parent, fkind[i] = x.kind;
	for (i = 0; i < MAXFAREA; i++)
		if (fuse[i] && fpar[i] && (fpar[i] > MAXFAREA || !fuse[fpar[i] - 1]))
			fpar[i] = 0;		/* under what is gone: at the top */
	walk(0, 0);
	for (i = 0; i < MAXFAREA; i++)		/* in a loop: put at the top */
		if (fuse[i] && !seen[i]) {
			fpar[i] = 0;
			walk(0, 0);
		}
}

/* What rows the page has. */
static void gather(void)
{
	struct node d;
	static struct user x;
	struct area a;
	struct door o;
	struct fent f;
	struct stat st;
	int i;
	count = 0;
	switch (page) {
	case P_NODES:
		for (i = 0; i < MAXNODE; i++)
			if (nodeget(i, &d))
				idx[count++] = i;
		break;
	case P_USERS:
		for (i = 0; count < 512 && rget("users.dat", i, &x, sizeof x); i++)
			if (x.flags & U_USED)
				idx[count++] = i;
		break;
	case P_MSGS:
		for (i = 0; i < MAXAREA; i++)
			if (rget("areas.dat", i, &a, sizeof a) && a.used)
				idx[count++] = i;
		break;
	case P_FILES:
		if (inarea >= 0) {
			for (i = 0; count < 512 && rget(fdat(inarea), i, &f, sizeof f); i++)
				if (f.flags & F_USED)
					idx[count++] = i;
			break;
		}
		fatree();
		break;
	case P_DOORS:
		for (i = 0; i < MAXDOOR; i++)
			if (rget("doors.dat", i, &o, sizeof o) && o.used)
				idx[count++] = i;
		break;
	case P_TEXT:
		for (i = 0; i < NTEXTS; i++)
			idx[count++] = i;
		break;
	case P_SET:
		for (i = 0; i < (int)(sizeof sname / sizeof sname[0]); i++)
			idx[count++] = i;
		break;
	case P_LOG:			/* lines of 1 KB pieces would do no better: see logpage() */
		if (stat("log", &st) == 0)
			count = 1;
		break;
	}
	if (sel >= count)
		sel = count ? count - 1 : 0;
	if (top > sel)
		top = sel;
	if (sel >= top + NROW)
		top = sel - NROW + 1;
}

int pending(int area)			/* uploads that wait: fcount keeps the number in the area's record */
{
	struct farea a;
	return rget("fareas.dat", area, &a, sizeof a) ? a.pend : 0;
}

static const char *heading(void)
{
	switch (page) {
	case P_NODES: return "Node Name                    Line    Since           Doing";
	case P_USERS: return "Name                    Lvl  Calls Posts  Last call        From";
	case P_MSGS: return " No Name                    Read Write  Keep  Last  About";
	case P_FILES:
		return inarea >= 0 ? "Name              Bytes  From                    Gets  About" :
			" Area                                   Read Write Files New  Directory";
	case P_DOORS: return " No Name                            Level  Mins  Command";
	case P_TEXT: return "Text            Which";
	case P_LOG: return "The latest calls";
	}
	return "";
}

static void drawrow(int r)
{
	char b[24], l[140];
	int i = idx[r], n, tc = 0;
	struct node d;
	static struct user x;
	struct area a;
	struct farea f;
	struct fent e;
	struct door o;

	l[0] = 0;
	switch (page) {
	case P_NODES:
		if (nodeget(i, &d))
			sprintf(l, "%3d  %-23s %-7.7s %s %s", i + 1, d.user, d.line, dstr(d.since, b), d.what);
		break;
	case P_USERS:
		if (rget("users.dat", i, &x, sizeof x))
			sprintf(l, "%-23s %3u%c %5u %5u  %-15s  %s", x.name, x.level, x.flags & U_LOCK || shut(&x) ? 'L' : ' ',
				x.calls, x.posts, dstr(x.last, b), x.from);
		break;
	case P_MSGS:
		if (rget("areas.dat", i, &a, sizeof a))
			sprintf(l, "%3d %-23s %4u %5u %5u %5lu  %s", i, a.name, a.rd, a.wr, a.max, mlast(i), a.desc);
		break;
	case P_FILES:
		if (inarea >= 0) {
			if (rget(fdat(inarea), i, &e, sizeof e))
				sprintf(l, "%-14s %8lu%c %-23s %5u  %s", e.name, e.size, e.flags & F_NEW ? '*' : ' ',
					e.by, e.downs, e.desc);
		} else if (rget("fareas.dat", i, &f, sizeof f)) {
			char nm[60], pre[28];
			prefix(i, pre);
			snprintf(nm, sizeof nm, "%s%s%s", pre, nch(i) ? (collapsed[i] ? "[+] " : "[-] ") : f.kind ? "[ ] " : pre[0] ? "" : "    ", f.name);
			if (f.kind)
				sprintf(l, "%-38.38s %4u %5s %5s %3s  %s", nm, f.rd, "-", "", "", f.path);
			else
				sprintf(l, "%-38.38s %4u %5u %5u %3d  %s", nm, f.rd, f.wr, f.nfiles, pending(i), f.path);
		}
		break;
	case P_DOORS:
		if (rget("doors.dat", i, &o, sizeof o))
			sprintf(l, "%3d %-31s %5u %5u  %s", i + 1, o.name, o.level, o.mins, o.cmd);
		break;
	case P_TEXT:
		sprintf(l, "text/%s", texts[i]);
		n = access(l, F_OK) == 0;
		sprintf(l, "%-15s %s", texts[i], n ? "your own" : !strncmp(texts[i], "bulletin", 8) && i != 7 ? "-" : "as shipped");
		break;
	case P_SET:
		sprintf(l, "%-31s ", sname[i]);
		switch (i) {
		case 0: strcat(l, cfg.name); break;
		case 1: strcat(l, cfg.sysop); break;
		case 2: sprintf(l + 32, "%d", cfg.newusers); break;
		case 3: sprintf(l + 32, "%d", cfg.newlevel); break;
		case 4: sprintf(l + 32, "%d", cfg.mins); break;
		case 5: sprintf(l + 32, "%d", cfg.idle); break;
		case 6: sprintf(l + 32, "%ld", cfg.minfree); break;
		case 7: sprintf(l + 32, "%ld", cfg.maxup); break;
		case 8: sprintf(l + 32, "%d", cfg.maxfail); break;
		}
		break;
	}
	if (l[0])			/* what the row's colour says */
		switch (page) {
		case P_NODES: tc = d.flags & N_KICK ? 31 : strstr(d.what, "hat") ? 32 : 0; break;
		case P_USERS: tc = x.flags & U_LOCK || shut(&x) ? 31 : x.level >= SYSOP ? 33 : 0; break;
		case P_FILES: tc = inarea >= 0 ? (e.flags & F_NEW ? 33 : 0) : f.kind ? 36 : pending(i) ? 33 : 0; break;
		case P_TEXT: tc = strstr(l, "your own") ? 32 : 0; break;
		}
	{
		int at_ = tc == 31 ? ON(TC_LRED) : tc == 32 ? ON(TC_LGREEN) :
			  tc == 33 ? ON(TC_YELLOW) : tc == 36 ? ON(TC_LCYAN) : tui_colors.text;
		int y = 3 + r - top;
		if (r == sel)
			at_ = tui_colors.menusel;
		tui_fill(mw, 0, y, tui_width(mw), 1, ' ', at_);
		tui_printf(mw, 1, y, at_, "%-.*s", tui_width(mw) - 2, l);
	}
}

static void logpage(void)
{
	static struct rd r;
	char l[100], day[12];
	time_t now = time(0);
	struct stat st;
	int i, calls = 0, new = 0, ups = 0, downs = 0, at_;
	long from;

	strftime(day, sizeof day, "%Y-%m-%d", gmtime(&now));
	if (access("log", R_OK) == 0 && rdopen(&r, "log") == 0) {
		while (rdline(&r, l, sizeof l) >= 0)
			if (!strncmp(l, day, 10)) {
				calls += strstr(l, ": on at ") != 0;
				new += strstr(l, ": new caller") != 0;
				ups += strstr(l, ": uploaded ") != 0;
				downs += strstr(l, ": downloaded ") != 0;
			}
		/* the last lines that fit: from some way back, then skip */
		fstat(r.fd, &st);
		from = st.st_size > 2000 ? st.st_size - 2000 : 0;
		lseek(r.fd, from, SEEK_SET);
		r.n = r.i = 0;
		if (from)
			rdline(&r, l, sizeof l);
		from = lseek(r.fd, 0L, SEEK_CUR) - (r.n - r.i);
		for (i = 0; rdline(&r, l, sizeof l) >= 0; i++)
			;
		lseek(r.fd, from, SEEK_SET);
		r.n = r.i = 0;
		for (i -= NROW - 2; i > 0; i--)
			rdline(&r, l, sizeof l);
		for (i = 0; i < NROW - 2 && rdline(&r, l, sizeof l) >= 0; i++) {
			at_ = strstr(l, "wrong") || strstr(l, "closed") ? ON(TC_LRED) :
			      strstr(l, "sysop:") ? ON(TC_YELLOW) :
			      strstr(l, "new caller") ? ON(TC_LGREEN) :
			      strstr(l, "loaded ") ? ON(TC_LCYAN) : tui_colors.text;
			plain(l, sizeof l);
			tui_printf(mw, 1, 3 + i, at_, "%-.*s", tui_width(mw) - 2, l);
		}
		rdclose(&r);
	}
	tui_printf(mw, 1, 3 + NROW - 1, -1, "Today: %d calls, %d new callers, %d uploads, %d downloads", calls, new, ups, downs);
}

static void drawrows(void)
{
	int i;
	for (i = 0; i < NROW && top + i < count && page != P_LOG; i++)
		drawrow(top + i);
	if (page == P_LOG)
		logpage();
	else if (!count)
		tui_puts(mw, 1, 3, page == P_NODES ? "Nobody is on." : "None.", -1);
}

static void draw(void)
{
	static u32 lastw;
	char t[40], r[60];
	struct node d;
	time_t now = time(0);
	int i, x, on = 0, red = 0, w = tui_width(mw);
	static const char *const bad[] = {"No ", "No:", "It could not", "could not", "cannot", "failed", "There can be", "must start"};

	if (secs() - lastw >= 20 || !lastw) {		/* a pass over the areas is for now and then */
		lastw = secs();
		waiting = 0;
		for (i = 0; i < MAXFAREA; i++) {
			struct farea f;
			if (rget("fareas.dat", i, &f, sizeof f) && f.used)
				waiting += f.pend;
		}
	}
	for (i = 0; i < MAXNODE; i++)
		on += nodeget(i, &d);
	snprintf(t, sizeof t, "%.24s : %s%s%.14s", cfg.name, inarea >= 0 ? "files in " : "", inarea >= 0 ? "" : pname[page],
		 inarea >= 0 ? fa.name : "");
	for (i = 0; t[i]; i++)
		if (t[i] == '~')
			t[i] = '-';
	tui_retitle(mw, t);
	tui_clear(mw);
	for (i = 0, x = 1; i < NPAGE; i++) {
		if (i == page && inarea < 0) {
			tui_printf(mw, x, 0, tui_colors.barsel, " %s ", pname[i]);
			x += 2 + strlen(pname[i]);
		} else {
			tui_printf(mw, x, 0, tui_colors.hot, "%d", i + 1);
			tui_puts(mw, x + 1, 0, pname[i], -1);
			x += 1 + strlen(pname[i]);
		}
		x += 2;
	}
	tui_puts(mw, 1, 1, heading(), tui_colors.menuhead);
	tui_hline(mw, 0, 2, w, tui_colors.frame);
	drawrows();
	tui_hline(mw, 0, tui_height(mw) - 2, w, tui_colors.frame);
	if (page != P_LOG && count > NROW)
		tui_printf(mw, w - 10, tui_height(mw) - 2, tui_colors.frame, " %d/%d ", sel + 1, count);
	for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++)
		red |= strstr(note, bad[i]) != 0;
	tui_printf(mw, 1, tui_height(mw) - 1, red ? ON(TC_LRED) : ON(TC_LGREEN), "%-.50s", note);
	snprintf(r, sizeof r, "%d on  %d waiting  %ldK free  %.5s", on, waiting, diskfree(BBSDIR), asctime(gmtime(&now)) + 11);
	tui_puts(mw, w - 1 - (int)strlen(r), tui_height(mw) - 1, r, waiting ? tui_colors.hot : tui_colors.menudim);
}

int main(int argc, char **argv)
{
	static void (*const act[NPAGE])(int) = {nodes, users, msgs, fareas, doors, edtext, settings, 0};
	int c, k, old;

	if (argc == 2 && !strcmp(argv[1], "-i"))
		return install();
	if (argc > 2 || (argc == 2 && strcmp(argv[1], "-m") && strcmp(argv[1], "-a"))) {
		fdprintf(2, "usage: bbsadm [-i | -m | -a < areas]\n");
		return 2;
	}
	umask(077);
	if (!tobbs())
		return 1;
	if (chdir(BBSDIR) < 0 || access("users.dat", R_OK | W_OK) < 0) {
		fdprintf(2, "bbsadm: %s\n", errno == EACCES ? "only root and the BBS's sysops may do this" :
			 "the BBS is not set up: run bbsadm -i as root");
		return 1;
	}
	cfgload();
	if (argc == 2 && argv[1][1] == 'a')
		return addareas();
	if (argc == 2) {
		upkeep();
		return 0;
	}
	if (gtty(0) < 0)
		return 1;
	termbegin();
	detect();
	color = 1;			/* the screens need it */
	fflush(stdout);
	if (tui_init(0) < 0) {
		termend();
		fdprintf(2, "bbsadm: the screen could not be set up\n");
		return 1;
	}
	if (!getenv("TUI_CHARS"))
		tui_charset(termcharset());
	if (!(mw = tui_window(0, 1, tui_cols, tui_rows - 2, "", TW_SINGLE))) {
		tui_end();
		termend();
		fdprintf(2, "bbsadm: no memory for the screen\n");
		return 1;
	}
	setbar();
	for (;;) {
		gather();
		if (want >= 0) {		/* what was just made or moved */
			for (c = 0; c < count; c++)
				if (page == P_FILES && inarea < 0 && idx[c] == want)
					sel = c;
			want = -1;
			gather();
		}
		draw();
		k = tui_event(page == P_NODES ? 2000L : -1L);
		if (k == -2)
			break;
		if (k == TK_NONE)		/* the nodes, as they are now */
			continue;
		note[0] = 0;
		if (k >= TK_CMD)
			c = k - TK_CMD;
		else {
			c = k;
			if (c >= 'A' && c <= 'Z')
				c |= 040;
		}
		if (c == TK_UP || c == TK_DOWN)
			sel += c == TK_UP ? -(sel > 0) : sel < count - 1;
		else if (c == TK_PGUP || c == TK_PGDN)
			sel += c == TK_PGUP ? -NROW : NROW;
		else if (c == TK_HOME || c == TK_END)
			sel = c == TK_HOME ? 0 : count - 1;
		else if (page == P_FILES && inarea < 0 && (c == TK_LEFT || c == TK_RIGHT))
			fareas(c);
		else if (inarea >= 0 && (c == 033 || c == '\t' || c == TK_LEFT || c == TK_RIGHT || c == 'q')) {
			inarea = -1;		/* back to the areas */
			sel = top = 0;
			setbar();
		} else if (c == '\t' || c == TK_RIGHT || c == TK_LEFT) {
			page = (page + (c == TK_LEFT ? NPAGE - 1 : 1)) % NPAGE;
			sel = top = 0;
			setbar();
		} else if ((c >= '1' && c <= '0' + NPAGE) || (c >= 1000 && c < 1000 + NPAGE)) {
			page = c >= 1000 ? c - 1000 : c - '1';
			inarea = -1;
			sel = top = 0;
			setbar();
		} else if (c == 'q' || c == 3)
			break;
		else if (act[page] && strchr("\n/acdefklmprsuxy", c)) {
			old = inarea;
			esc = 0;
			act[page](c);
			if (old != inarea)
				setbar();
		}
		if (sel < 0)
			sel = 0;
		if (sel >= count)
			sel = count ? count - 1 : 0;
	}
	tui_end();
	bye(0);
	return 0;
}
