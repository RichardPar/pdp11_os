/* bbsadm: the sysop's program.
 *
 *	bbsadm		the screens: root, or a sysop from the BBS's menu
 *	bbsadm -i	set the BBS up: the user "bbs", BBSDIR, the sysop (root)
 *	bbsadm -m	upkeep, for cron: old messages, the log, leftovers
 *
 * As root it becomes the user bbs once it has done what only root may, so
 * that everything in BBSDIR belongs to that user. */
#include "bbs.h"
#include <tui.h>

enum { P_NODES, P_USERS, P_MSGS, P_FILES, P_DOORS, P_TEXT, P_SET, P_LOG, NPAGE };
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
static int inarea = -1;			/* the files page shows this area's files */
static struct farea fa;
static int page, sel, top, count;
static int idx[512];			/* the record behind each row */
static char note[80];

static void status(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void status(const char *fmt, ...)
{
	va_list a;
	va_start(a, fmt);
	vsnprintf(note, sizeof note, fmt, a);
	va_end(a);
}

#define ON(fg) ((fg) | (tui_colors.window & 0xf0))	/* a colour on the window's background */
#define NROW (tui_rows - 9)		/* rows of the list: the window is 4 less than the screen, and 5 are headings */

static tui_win *mw;			/* the window all the pages are drawn in */

static const char *pagetitle(void)
{
	return inarea >= 0 ? "Files" : pname[page];
}

static int waiting;			/* uploads that wait for the sysop */

/* ---- asking, in boxes in the middle ---- */

static int esc;				/* Esc was pressed: the rest of what the key asks is not asked */

static int field(const char *label, char *v, int max)	/* 1 if changed */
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
static long numfield(const char *label, long v, long lo, long hi)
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
static int sure(const char *q)
{
	return tui_msgbox("Are you sure?", q, TB_YESNO) == TR_YES;
}

/* ---- the menu bar: the pages, and what the keys of this page do ---- */

#define ACT(t, c) {t, c, c, 0}
static const struct tui_item pagem[] = {
	{"~N~odes", 100 + P_NODES, '1', 0}, {"~U~sers", 100 + P_USERS, '2', 0},
	{"~M~essages", 100 + P_MSGS, '3', 0}, {"~F~iles", 100 + P_FILES, '4', 0},
	{"~D~oors", 100 + P_DOORS, '5', 0}, {"~T~exts", 100 + P_TEXT, '6', 0},
	{"~S~ettings", 100 + P_SET, '7', 0}, {"~L~og", 100 + P_LOG, '8', 0},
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
static char *fdat(int a)
{
	static char p[16];
	sprintf(p, "files/%02d.dat", a);
	return p;
}

static const char *const texts[] = {"welcome.txt", "main.txt", "messages.txt", "mail.txt", "files.txt",
	"newuser.txt", "goodbye.txt", "bulletin1.txt", "bulletin2.txt", "bulletin3.txt", "bulletin4.txt",
	"bulletin5.txt"};
#define NTEXTS ((int)(sizeof texts / sizeof texts[0]))

static const char *const sname[] = {"Name of the BBS", "Sysop (gets mail to \"sysop\")", "New callers may join (1 or 0)",
	"Level of a new caller", "Minutes a day (0: no limit)", "Idle minutes allowed (0: any)",
	"KB to keep free on the disk", "Largest upload, KB (0: any)", "Wrong passwords to lock (0: no)"};

/* ---- the file areas as a tree ---- */

static int want = -1;			/* the area to put the highlight on, once the rows are made */
static u8 collapsed[MAXFAREA];		/* its areas are not shown */
static u8 fpar[MAXFAREA], fuse[MAXFAREA], fkind[MAXFAREA], seen[MAXFAREA];
static char tpre[MAXFAREA][28];		/* the lines that lead to each row */

static int nch(int i)			/* areas under area i */
{
	int j, n = 0;
	for (j = 0; j < MAXFAREA; j++)
		n += fuse[j] && fpar[j] == i + 1;
	return n;
}

static void walk(int up, const char *pre, int depth)
{
	int i, last = -1;
	char cp[28];
	for (i = 0; i < MAXFAREA; i++)
		if (fuse[i] && !seen[i] && fpar[i] == up)
			last = i;
	for (i = 0; i < MAXFAREA; i++) {
		if (!fuse[i] || seen[i] || fpar[i] != up || count >= MAXFAREA)
			continue;
		seen[i] = 1;
		snprintf(tpre[count], sizeof tpre[0], "%s%s", pre, !depth ? "" : i == last ? "\300\304 " : "\303\304 ");
		idx[count++] = i;
		if (!collapsed[i] && depth < 6) {
			snprintf(cp, sizeof cp, "%s%s", pre, !depth ? "" : i == last ? "   " : "\263  ");
			walk(i + 1, cp, depth + 1);
		}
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
	walk(0, "", 0);
	for (i = 0; i < MAXFAREA; i++)		/* in a loop: put at the top */
		if (fuse[i] && !seen[i]) {
			fpar[i] = 0;
			walk(0, "", 0);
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

static int pending(int area)
{
	struct fent f;
	int i, n = 0;
	for (i = 0; rget(fdat(area), i, &f, sizeof f); i++)
		n += (f.flags & (F_USED | F_NEW)) == (F_USED | F_NEW);
	return n;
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
			char nm[60];
			snprintf(nm, sizeof nm, "%s%s%s", tpre[r], nch(i) ? (collapsed[i] ? "[+] " : "[-] ") : f.kind ? "[ ] " : tpre[r][0] ? "" : "    ", f.name);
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
	char t[40], r[60];
	struct node d;
	time_t now = time(0);
	int i, x, on = 0, red = 0, w = tui_width(mw);
	static const char *const bad[] = {"No ", "No:", "It could not", "could not", "cannot", "failed", "There can be", "must start"};

	waiting = 0;
	for (i = 0; i < MAXFAREA; i++) {
		struct farea f;
		if (rget("fareas.dat", i, &f, sizeof f) && f.used)
			waiting += pending(i);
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

/* ---- what the keys do ---- */

/* Change a user's record under the lock: what f does to it. */
static int change(int n, void (*f)(struct user *, const void *), const void *arg)
{
	static struct user x;
	int ok = 0;
	if (!lock("users"))
		return 0;
	if (rget("users.dat", n, &x, sizeof x) && x.flags & U_USED) {
		f(&x, arg);
		ok = rput("users.dat", n, &x, sizeof x);
	}
	unlock("users");
	return ok;
}
static void chlevel(struct user *x, const void *a) { x->level = ((const u16 *)a)[0], x->mins = ((const u16 *)a)[1]; }
static void chlock(struct user *x, const void *a)	/* a: to lock it? */
{
	x->flags = a ? x->flags | U_LOCK : x->flags & ~U_LOCK;
	x->fails = 0;
}
static void chpass(struct user *x, const void *a) { setpass(x, a), x->fails = 0; }

static void kick(int uno)		/* off with them, if they are on */
{
	struct node d;
	int i;
	for (i = 0; i < MAXNODE; i++)
		if (nodeget(i, &d) && d.uno == (u16)(uno + 1))
			nodeflag(i, N_KICK);
}

static void users(int c)
{
	static struct user x;
	static char want[NAMESZ];
	char b[24];
	u16 v[2];
	int i;

	if (c == '/') {
		field("Find", want, sizeof want);
		for (i = 1; *want && i <= count; i++) {
			if (rget("users.dat", idx[(sel + i) % count], &x, sizeof x) &&
			    !strncasecmp(x.name, want, strlen(want))) {
				sel = (sel + i) % count;
				return;
			}
		}
		status("No %s.", want);
		return;
	}
	if (!count || !rget("users.dat", idx[sel], &x, sizeof x))
		return;
	switch (c) {
	case '\n':
		v[0] = numfield("Level (200 and up: sysop)", x.level, 0, 255);
		v[1] = numfield("Minutes a day (0: as in Settings)", x.mins, 0, 1440);
		if (esc)
			break;
		status(change(idx[sel], chlevel, v) ? "%s changed." : "%s could not be changed.", x.name);
		break;
	case 'p':
		b[0] = 0;
		if (!tui_inputf(pagetitle(), "New password, 4 to 23 characters", b, sizeof b, TF_HIDE))
			b[0] = 0;
		if (strlen(b) < 4)
			status("Not changed.");
		else
			status(change(idx[sel], chpass, b) ? "%s has a new password." : "%s could not be changed.", x.name);
		break;
	case 'l':
		i = !(x.flags & U_LOCK || shut(&x));
		change(idx[sel], chlock, i ? &x : 0);
		if (i)
			kick(idx[sel]);
		status("%s %s.", x.name, i ? "locked" : "unlocked");
		break;
	case 'd':
		if (sure("Delete this caller, and their mail?")) {
			kick(idx[sel]);
			deluser(idx[sel]);
			logmsg("sysop: deleted %s", x.name);
			status("%s deleted.", x.name);
		}
		break;
	}
}

static void nodes(int c)
{
	struct node d;
	char b[100];
	int n;
	if (!count || !nodeget(n = idx[sel], &d))
		return;
	switch (c) {
	case 'p':
		b[0] = 0;
		if (field("Say", b, 80) && nodepage(n, "Sysop", b))
			status("Paged node %d.", n + 1);
		break;
	case 'k':
		if (sure("Disconnect this caller?") && nodeflag(n, N_KICK)) {
			logmsg("sysop: disconnected %s at node %d", d.user, n + 1);
			status("Node %d is being disconnected.", n + 1);
		}
		break;
	case 'c':
		nodeflag(n, N_CHAT);
		tui_suspend();
		clear();
		chatname = cfg.sysop;
		chat();
		fflush(stdout);
		tui_resume();
		break;
	}
}

static void readarea(int area)
{
	static char t[MAXTEXT + 1];
	struct msg m;
	char b[24], *p, *e;
	u32 num = mlast(area) + 1;
	int c, dir = -1, y;
	tui_win *w;

	if (!(w = tui_window(-1, -1, tui_cols - 4, tui_rows - 4, "Message", TW_DOUBLE | TW_SHADOW)))
		return;
	while (mget(area, num, dir, &m, 0)) {
		tui_clear(w);
		tui_printf(w, 1, 0, tui_colors.hot, "#%lu  %s", m.num, dstr(m.date, b));
		tui_printf(w, 1, 1, -1, "From: %-24.24s To: %.24s", m.from, m.to);
		tui_printf(w, 1, 2, -1, "Subject: %.50s", m.subj);
		tui_hline(w, 0, 3, tui_width(w), tui_colors.frame);
		mtext(area, &m, t);
		for (y = 4, p = t; *p && y < tui_height(w) - 1; p = e, y++) {
			if ((e = strchr(p, '\n')))
				*e++ = 0;
			else
				e = p + strlen(p);
			plain(p, 200);
			tui_printf(w, 1, y, *p == '>' ? tui_colors.menudim : -1, "%-.*s", tui_width(w) - 2, p);
		}
		tui_puts(w, 1, tui_height(w) - 1, "Enter or P older  N newer  D delete  Q back", tui_colors.menuhead);
		tui_refresh();
		num = m.num;
		c = tui_getkey(-1);
		if (c < 0 || c == 'q' || c == 'Q' || c == TK_ESC)
			break;
		c |= 040;
		if (c == 'd' && mflag(area, num, M_DEL))
			status("Message %lu deleted.", num);
		dir = c == 'n' ? 1 : -1;
		if (c == 'n' && !mget(area, num, 1, &m, 0))
			num++, dir = -1;	/* that was the newest: show it again */
	}
	tui_close(w);
}

static void msgs(int c)
{
	struct area a;
	int i, n;

	if (c == 'a') {
		for (i = 1; i < MAXAREA && rget("areas.dat", i, &a, sizeof a) && a.used; i++)
			;
		if (i == MAXAREA) {
			status("There can be %d areas.", MAXAREA - 1);
			return;
		}
		memset(&a, 0, sizeof a);
		a.max = 500;
	} else {
		if (!count || !rget("areas.dat", i = idx[sel], &a, sizeof a))
			return;
	}
	switch (c) {
	case 'a':
	case '\n':
		field("Name", a.name, sizeof a.name);
		if (!a.name[0])
			break;
		if (i) {
			field("About", a.desc, sizeof a.desc);
			a.rd = numfield("Level to read", a.rd, 0, 255);
			a.wr = numfield("Level to write", a.wr, 0, 255);
		}
		a.max = numfield("Messages to keep (0: all)", a.max, 0, 65000L);
		a.used = 1;
		status(rput("areas.dat", i, &a, sizeof a) ? "Saved." : "It could not be saved.");
		break;
	case 'r':
		if (i)
			readarea(i);
		else
			status("Mail is private.");
		break;
	case 'x':
		n = mpurge(i, a.max);
		if (n < 0)
			status("That failed: is the disk full?");
		else
			status("%d messages removed.", n);
		break;
	case 'd':
		if (!i)
			status("Mail stays.");
		else if (sure("Drop this area and all its messages?")) {
			memset(&a, 0, sizeof a);
			rput("areas.dat", i, &a, sizeof a);
			mdrop(i);
			status("Dropped.");
		}
		break;
	}
}

/* List what is in the directory and not in the list: how many. */
static int scandir(int area, const char *dir)
{
	static struct dirent de[16];
	struct fent f, x;
	struct stat st;
	char p[90];
	int fd, n, i, k, new = 0;
	if ((fd = open(dir, O_RDONLY)) < 0)
		return -1;
	while ((n = read(fd, de, sizeof de)) > 0)
		for (i = 0; i < n / (int)sizeof de[0]; i++) {
			memset(&f, 0, sizeof f);
			memcpy(f.name, de[i].d_name, DIRSIZ);
			if (!de[i].d_ino || !fileok(f.name) || special(f.name))
				continue;
			sprintf(p, "%s/%s", dir, f.name);
			if (stat(p, &st) < 0 || !S_ISREG(st.st_mode) || access(p, R_OK) < 0)
				continue;
			for (k = 0; rget(fdat(area), k, &x, sizeof x); k++)
				if (x.flags & F_USED && !strcmp(x.name, f.name))
					break;
			if (rget(fdat(area), k, &x, sizeof x))
				continue;
			strcpy(f.by, cfg.sysop);
			f.size = st.st_size;
			f.date = st.st_mtime;
			f.flags = F_USED;
			new += fadd(area, &f) >= 0;
		}
	close(fd);
	return new;
}

static void upd(int i, const struct fent *f)	/* one the caller's side may have counted meanwhile */
{
	struct fent x;
	if (!lock("files"))
		return;
	if (rget(fdat(inarea), i, &x, sizeof x) && !strcmp(x.name, f->name)) {
		strcpy(x.desc, f->desc);
		x.flags = f->flags;
		rput(fdat(inarea), i, &x, sizeof x);
	}
	unlock("files");
}

/* The entry for this file in the list, if it says nothing about it: its number or -1. */
static int undescribed(int area, const char *name, struct fent *f)
{
	static struct fent b[8];
	int fd = open(fdat(area), O_RDONLY), n, i, k = 0, found = -1;
	if (fd < 0)
		return -1;
	while (found < 0 && (n = read(fd, b, sizeof b) / (int)sizeof b[0]) > 0)
		for (i = 0; i < n; i++, k++)
			if (b[i].flags & F_USED && !b[i].desc[0] && !strcasecmp(b[i].name, name)) {
				*f = b[i];
				found = k;
				break;
			}
	close(fd);
	return found;
}

/* A column of a FILES.BBS that is a size or a date, and the blanks after it. */
static char *column(char *p, int date)
{
	char *q = p;
	int digits = 0, marks = 0;
	for (; *q && *q != ' '; q++)
		if (*q >= '0' && *q <= '9')
			digits++;
		else if (date && (*q == '-' || *q == '/' || *q == '.'))
			marks++;
		else if (date || (*q != ',' && *q != 'K' && *q != 'k'))
			return 0;
	if (!digits || (date && marks != 2))
		return 0;
	while (*q == ' ')
		q++;
	return q;
}

/* Keep what FILES.BBS said about a file. */
static int describe(int area, int n, struct fent *f, char *text)
{
	char *e = strchr(text, '\n');
	int len;
	if (e)
		*e = 0;
	len = strlen(text);
	snprintf(f->desc, sizeof f->desc, "%s", text);
	clean(f->desc);
	if (!f->desc[0])		/* a first line of line characters, say */
		strcpy(f->desc, "(below)");
	if (e)
		*e = '\n';
	upd(n, f);
	aboutput(area, n, f, e || len > 34 || strcmp(f->desc, text) ? text : "");
	return 1;
}

/* Take descriptions from a FILES.BBS in the directory, for files that have none:
 * how many.  A line is a name and a description, with perhaps a count of
 * downloads in brackets, or a size and a date, between them; lines that start
 * with a blank, | or + go on from the one before.  All else is decoration. */
static int filesbbs(int area, const char *dir)
{
	static struct rd r;
	static char l[256], text[ABOUTSZ];
	struct fent f;
	char p[90], *q, *d;
	int n = -1, len, lines = 0, done = 0;

	if (!infile(p, dir, "FILES.BBS") || rdopen(&r, p) < 0)
		return 0;
	while ((len = rdline(&r, l, sizeof l)) >= 0 && !memchr(l, 032, len)) {
		plain(l, sizeof l);
		if (strchr(" |+", l[0])) {	/* blank lines too, which end it */
			for (q = l; *q == ' '; q++)
				;
			if (*q == '|' || *q == '+')
				for (q++; *q == ' '; q++)
					;
			len = strlen(text);
			if (!*q) {
				if (n >= 0)
					done += describe(area, n, &f, text);
				n = -1;
			} else if (n >= 0 && lines < 8 && len + 2 < ABOUTSZ) {
				snprintf(text + len, sizeof text - len, "%s%.70s", len ? "\n" : "", q);
				lines++;
			}
			continue;
		}
		if (n >= 0)
			done += describe(area, n, &f, text);
		n = -1;
		if ((q = strchr(l, ' ')))
			*q++ = 0;
		else
			q = l + strlen(l);
		if (!fileok(l) || (n = undescribed(area, l, &f)) < 0)
			continue;
		while (*q == ' ')
			q++;
		if (*q == '[' || *q == '(') {
			for (d = q + 1; *d == ' ' || (*d >= '0' && *d <= '9'); d++)
				;
			if (d > q + 1 && (*d == ']' || *d == ')'))
				for (q = d + 1; *q == ' '; q++)
					;
		} else if ((d = column(q, 0)) && (d = column(d, 1)))
			q = d;
		snprintf(text, sizeof text, "%.70s", q);
		lines = 1;
	}
	if (n >= 0)
		done += describe(area, n, &f, text);
	rdclose(&r);
	return done;
}

static void areafiles(int c)
{
	struct fent f;
	char p[90];
	const char *why;
	int n, d;
	if (c == 's') {
		n = scandir(inarea, fa.path);
		d = filesbbs(inarea, fa.path);
		fcount(inarea);
		if (n < 0)
			status("%s cannot be read.", fa.path);
		else if (d)
			status("%d files added, %d described by FILES.BBS.", n, d);
		else
			status("%d files added.", n);
		return;
	}
	if (!count || !rget(fdat(inarea), idx[sel], &f, sizeof f))
		return;
	switch (c) {
	case '\n':
		field("About", f.desc, sizeof f.desc);
		aboutput(inarea, idx[sel], &f, "");	/* this is instead of it */
		upd(idx[sel], &f);
		break;
	case 'y':
		if (!(f.flags & F_NEW)) {
			status("%s is in the list already.", f.name);
			break;
		}
		if ((why = release(inarea, fa.path, f.name))) {
			status("No: %s.", why);
			break;
		}
		f.flags &= ~F_NEW;
		upd(idx[sel], &f);
		logmsg("sysop: approved %s", f.name);
		status("%s is in the list now.", f.name);
		break;
	case 'd':
		if (sure("Delete the file itself?")) {
			if (f.flags & F_NEW)
				strcpy(p, holdpath(inarea, f.name));
			else
				sprintf(p, "%s/%s", fa.path, f.name);
			if (unlink(p) < 0 && errno != ENOENT) {
				status("%s: %s", f.name, strerror(errno));
				return;
			}
			f.flags = 0;
			aboutput(inarea, idx[sel], &f, "");
			upd(idx[sel], &f);
			status("%s deleted.", f.name);
		}
		break;
	}
	fcount(inarea);
}

/* Choose where an area goes: the top, or a category (not area self, nor what is under it).
 * The new Under number (+1; 0: the top), or -1 for Esc. */
static int under(int cur, int self)
{
	static char lab[MAXFAREA + 1][60];
	static const char *ptr[MAXFAREA + 1];
	static int num[MAXFAREA + 1];
	struct farea x;
	int i, j, k, n = 1, sel_ = 0, up, depth;

	strcpy(lab[0], "(the top)");
	num[0] = 0;
	for (i = 0; i < MAXFAREA; i++) {
		if (!fuse[i] || !fkind[i] || i == self)
			continue;
		for (up = i + 1, depth = 0; up > 0 && up != self + 1 && depth++ < 8; )	/* is it under self? */
			up = fuse[up - 1] ? fpar[up - 1] : 0;
		if (self >= 0 && up == self + 1)
			continue;
		lab[n][0] = 0;
		/* its way down from the top */
		{
			int chain[8], m = 0, at = i + 1;
			while (at > 0 && m < 8 && fuse[at - 1])
				chain[m++] = at, at = fpar[at - 1];
			for (j = m - 1; j >= 0; j--) {
				if (rget("fareas.dat", chain[j] - 1, &x, sizeof x)) {
					k = strlen(lab[n]);
					snprintf(lab[n] + k, sizeof lab[n] - k, "%s%s", j == m - 1 ? "" : " / ", x.name);
				}
			}
		}
		num[n] = i + 1;
		if (num[n] == cur)
			sel_ = n;
		n++;
	}
	for (i = 0; i < n; i++)
		ptr[i] = lab[i];
	i = tui_pick("Put it under", ptr, n, sel_);
	return i < 0 ? -1 : num[i];
}

static void fareas(int c)
{
	struct farea a, s_;
	struct stat st;
	int i, n_, defp = 0;
	if (inarea >= 0) {
		areafiles(c);
		return;
	}
	if (c == TK_LEFT || c == TK_RIGHT) {		/* fold and unfold, and up to what it is under */
		if (!count)
			return;
		i = idx[sel];
		if (c == TK_RIGHT && nch(i))
			collapsed[i] = 0;
		else if (c == TK_LEFT && nch(i) && !collapsed[i])
			collapsed[i] = 1;
		else if (c == TK_LEFT && fpar[i]) {
			int j;
			for (j = 0; j < count; j++)
				if (idx[j] == fpar[i] - 1)
					sel = j;
		}
		return;
	}
	if (count && rget("fareas.dat", idx[sel], &s_, sizeof s_))
		defp = s_.kind ? idx[sel] + 1 : s_.parent;	/* a new one goes in what is chosen, or beside it */
	if (c == 'a') {
		for (i = 0; i < MAXFAREA && fuse[i]; i++)
			;
		if (i == MAXFAREA) {
			status("There can be %d areas.", MAXFAREA);
			return;
		}
		memset(&a, 0, sizeof a);
		a.kind = tui_msgbox("Add", "A category, to hold other areas?\n(No: a directory of files)", TB_YESNO) == TR_YES ? FA_SECT : 0;
		if ((n_ = under(defp, -1)) < 0)
			return;
		a.parent = n_;
		a.wr = 10;
	} else if (!count || !rget("fareas.dat", i = idx[sel], &a, sizeof a))
		return;
	switch (c) {
	case '\n':
		if (nch(i)) {
			collapsed[i] = !collapsed[i];
			break;
		}
		if (a.kind) {
			status("It is empty: A adds an area in it.");
			break;
		}
		inarea = i;			/* a directory: its files */
		fa = a;
		sel = top = 0;
		break;
	case 'm':
		if ((n_ = under(a.parent, i)) < 0)
			break;
		a.parent = n_;
		status(rput("fareas.dat", i, &a, sizeof a) ? "Moved." : "It could not be saved.");
		want = i;
		if (a.parent)
			collapsed[a.parent - 1] = 0;
		break;
	case 'a':
	case 'e':
		field(a.kind ? "Name of the category" : "Name", a.name, sizeof a.name);
		if (!a.name[0])
			break;
		if (c == 'a') {			/* a path to start from: where it sits, and its name */
			struct farea x;
			char *p, *q;
			strcpy(a.path, BBSDIR "/files");
			if (a.parent && rget("fareas.dat", a.parent - 1, &x, sizeof x) && x.used && x.path[0])
				strcpy(a.path, x.path);
			p = a.path + strlen(a.path);
			*p++ = '/';
			for (q = a.name; *q && p < a.path + 60; q++)
				if ((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9'))
					*p++ = *q | 040;
			*p = 0;
		}
		field(a.kind ? "Base path (what its areas start from)" : "Directory", a.path, sizeof a.path);
		if (a.kind)
			a.rd = numfield("Level to see it", a.rd, 0, 255);
		else {
			a.rd = numfield("Level to see and download", a.rd, 0, 255);
			a.wr = numfield("Level to upload", a.wr, 0, 255);
		}
		if (esc)
			break;
		a.used = 1;
		if (a.path[0] != '/') {
			status("The path must start with /.");
			break;
		}
		if (stat(a.path, &st) < 0 && mkdir(a.path, 0700) < 0) {
			status("%s: %s", a.path, strerror(errno));
			break;
		}
		want = i;
		if (a.parent)
			collapsed[a.parent - 1] = 0;
		status(!rput("fareas.dat", i, &a, sizeof a) ? "It could not be saved." : access(a.path, R_OK | X_OK) < 0 ?
		       "Saved, but the user bbs cannot read that directory." : !a.kind && access(a.path, W_OK) < 0 ?
		       "Saved.  Nobody can upload there: the user bbs may not write in it." : "Saved.");
		break;
	case 'f':
		if (a.kind) {
			status("A category holds other areas, not files.");
			break;
		}
		inarea = i;
		fa = a;
		sel = top = 0;
		break;
	case 'd':
		if (nch(i))
			status("There are areas under it: move or drop them first.");
		else if (pending(i))
			status("Uploads wait in it: approve or delete them first.");
		else if (sure(a.kind ? "Drop this category?" : "Drop this area?  (Its files stay on the disk.)")) {
			memset(&a, 0, sizeof a);
			rput("fareas.dat", i, &a, sizeof a);
			unlink(fdat(i));
			unlink(aboutdat(i));
			status("Dropped.");
		}
		break;
	}
}

static void doors(int c)
{
	struct door d, e;
	char p[100], *q;
	int i;
	if (c == 'a') {
		for (i = 0; i < MAXDOOR && rget("doors.dat", i, &d, sizeof d) && d.used; i++)
			;
		if (i == MAXDOOR) {
			status("There can be %d doors.", MAXDOOR);
			return;
		}
		memset(&d, 0, sizeof d);
		d.mins = 15;
	} else if (!count || !rget("doors.dat", i = idx[sel], &d, sizeof d))
		return;
	switch (c) {
	case 'a':
	case '\n':
		field("Name", d.name, sizeof d.name);
		field("Command", d.cmd, sizeof d.cmd);
		if (!d.name[0] || !d.cmd[0])
			break;
		d.level = numfield("Level", d.level, 0, 255);
		d.mins = numfield("Minutes at most (0: the caller's own)", d.mins, 0, 1440);
		d.used = 1;
		strcpy(p, d.cmd[0] == '/' ? "" : "/bin/");
		strcat(p, d.cmd);
		if ((q = strchr(p, ' ')))
			*q = 0;
		status(!rput("doors.dat", i, &d, sizeof d) ? "It could not be saved." :
		       access(p, X_OK) < 0 ? "Saved, but there is no such program." : "Saved.");
		break;
	case 'u':
		if (sel && rget("doors.dat", idx[sel - 1], &e, sizeof e)) {
			rput("doors.dat", idx[sel - 1], &d, sizeof d);
			rput("doors.dat", i, &e, sizeof e);
			sel--;
		}
		break;
	case 'd':
		if (sure("Delete this door?")) {
			memset(&d, 0, sizeof d);
			rput("doors.dat", i, &d, sizeof d);
		}
		break;
	}
}

static void edtext(int c)
{
	char p[32], s[40];
	int pid, st, i;
	sprintf(p, "text/%s", texts[idx[sel]]);
	sprintf(s, STOCK "/%s", texts[idx[sel]]);
	if (c == 'd') {
		if (access(p, F_OK) == 0 && sure("Throw your own text away?"))
			unlink(p);
		return;
	}
	if (c != '\n')
		return;
	if (access(p, F_OK) < 0 && access(s, F_OK) == 0)
		copy(s, p);
	tui_suspend();
	if ((pid = fork()) == 0) {
		char *av[3];
		for (i = 1; i < NSIG; i++)
			signal(i, SIG_DFL);
		av[0] = "edit", av[1] = p, av[2] = 0;
		execv("/bin/edit", av);
		_exit(1);
	}
	while (pid > 0 && (i = wait(&st)) != pid && (i >= 0 || errno == EINTR))
		if (gone)
			kill(pid, SIGHUP);
	tui_resume();
}

static void settings(int c)
{
	if (c != '\n')
		return;
	switch (idx[sel]) {
	case 0: field("Name", cfg.name, sizeof cfg.name); break;
	case 1: field("Sysop", cfg.sysop, sizeof cfg.sysop); break;
	case 2: cfg.newusers = !cfg.newusers; break;
	case 3: cfg.newlevel = numfield("Level", cfg.newlevel, 0, SYSOP - 1); break;
	case 4: cfg.mins = numfield("Minutes", cfg.mins, 0, 1440); break;
	case 5: cfg.idle = numfield("Minutes", cfg.idle, 0, 1440); break;
	case 6: cfg.minfree = numfield("KB", cfg.minfree, 0, 1000000000L); break;
	case 7: cfg.maxup = numfield("KB", cfg.maxup, 0, 1000000000L); break;
	case 8: cfg.maxfail = numfield("Wrong passwords", cfg.maxfail, 0, 250); break;
	}
	status(cfgsave() ? "Saved; it holds for the calls that begin now." : "It could not be saved.");
}

/* ---- upkeep ---- */

static void upkeep(void)
{
	static struct dirent de[16];
	struct area a;
	struct stat st;
	char p[90];
	int i, n, k, fd, in, to, went = 0;
	for (i = 0; i < MAXAREA; i++)
		if (rget("areas.dat", i, &a, sizeof a) && a.used && (n = mpurge(i, a.max)) > 0)
			went += n;
	if (lock("log")) {		/* the last 32 KB of the log are enough */
		if (stat("log", &st) == 0 && st.st_size > 65536L && (in = open("log", O_RDONLY)) >= 0) {
			lseek(in, st.st_size - 32768L, SEEK_SET);
			if ((to = open("log.new", O_WRONLY | O_CREAT | O_TRUNC, 0600)) >= 0) {
				n = copyfd(in, to) >= 0;
				close(to);
				if (n) {
					unlink("log");
					link("log.new", "log");
				}
				unlink("log.new");
			}
			close(in);
		}
		unlock("log");
	}
	for (i = 0; i < MAXFAREA; i++)
		fcount(i);
	if ((fd = open("hold", O_RDONLY)) >= 0) {	/* what broken uploads left */
		while ((n = read(fd, de, sizeof de)) > 0)
			for (k = 0; k < n / (int)sizeof de[0]; k++)
				if (de[k].d_ino && !strncmp(de[k].d_name, "up", 2) && !alive(atoi(de[k].d_name + 2))) {
					sprintf(p, "hold/%.14s", de[k].d_name);
					unlink(p);
				}
		close(fd);
	}
	if ((fd = open("lock", O_RDONLY)) >= 0) {
		while ((n = read(fd, de, sizeof de)) > 0)
			for (k = 0; k < n / (int)sizeof de[0]; k++)
				if (de[k].d_ino && de[k].d_name[0] == 'p' && de[k].d_name[1] >= '0' &&
				    de[k].d_name[1] <= '9' && !alive(atoi(de[k].d_name + 1))) {
					sprintf(p, "lock/%.14s", de[k].d_name);
					unlink(p);
				}
		close(fd);
	}
	logmsg("upkeep: %d old messages removed", went);
}

/* ---- setting up ---- */

static int tobbs(void)			/* become the user bbs */
{
	struct passwd p;
	if (geteuid())
		return 1;
	if (!getpwnam(BBSUSER, &p) || !p.uid) {
		fdprintf(2, "bbsadm: no user " BBSUSER ": run bbsadm -i first\n");
		return 0;
	}
	return setgid(p.gid) == 0 && setuid(p.uid) == 0;
}

static int install(void)
{
	static const struct { const char *name, *desc; u8 rd, wr; } ar[] = {
		{"Mail", "private", 0, 0}, {"General", "anything at all", 0, 10},
		{"PDP-11", "the machines and their systems", 0, 10}, {"DECnet", "nodes and networks", 0, 10},
		{"Sysops", "running this BBS", 200, 200}};
	static const struct { const char *name, *cmd; } dr[] = {
		{"Snake", "snake"}, {"2048", "g2048"}, {"Blackjack", "blackjack"}, {"Hangman", "hangman"},
		{"Hunt the Wumpus", "wump"}, {"Life", "life"}, {"Star Trek (BASIC)", "basic /lib/basic/trek.bas"},
		{"Hamurabi (BASIC)", "basic /lib/basic/hamurabi.bas"}, {"Lunar lander (BASIC)", "basic /lib/basic/lander.bas"}};
	static const char *const dirs[] = {"", "/lock", "/msg", "/node", "/files", "/files/area1", "/text"};
	static struct user u;
	struct passwd p;
	struct area a;
	struct farea f;
	struct door d;
	char b[80], pw[24], pw2[24];
	unsigned uid;
	int i;

	if (getuid()) {
		fdprintf(2, "bbsadm: only root can set the BBS up\n");
		return 1;
	}
	umask(077);
	if (!getpwnam(BBSUSER, &p)) {
		for (uid = 5; uid < 60000u && getpwuid(uid, &p); uid++)
			;
		sprintf(b, BBSUSER ":x:%u:%u:BBS callers:" BBSDIR ":/bin/bbs", uid, uid);
		/* "open": login asks for no password; the BBS does that itself */
		if (pwedit("/etc/shadow", 0600, BBSUSER, BBSUSER ":-:open") < 0 ||
		    pwedit("/etc/passwd", 0644, BBSUSER, b) < 0 || !getpwnam(BBSUSER, &p)) {
			fdprintf(2, "bbsadm: the password file is busy or the disk full\n");
			return 1;
		}
		printf("Added the user " BBSUSER ", uid %u: that name logs in to the BBS without a password.\n", uid);
	}
	if (strcmp(p.shell, "/bin/bbs") || !p.uid) {
		fdprintf(2, "bbsadm: there is another user called " BBSUSER "\n");
		return 1;
	}
	for (i = 0; i < (int)(sizeof dirs / sizeof dirs[0]); i++) {
		sprintf(b, BBSDIR "%s", dirs[i]);
		if (mkdir(b, 0700) < 0 && errno != EEXIST) {
			perror(b);
			return 1;
		}
		chown(b, p.uid, p.gid);
		chmod(b, 0700);
	}
	flush();
	if (!tobbs() || chdir(BBSDIR) < 0)
		return 1;
	cfgload();
	if (access("areas.dat", F_OK) < 0)
		for (i = 0; i < (int)(sizeof ar / sizeof ar[0]); i++) {
			memset(&a, 0, sizeof a);
			strcpy(a.name, ar[i].name), strcpy(a.desc, ar[i].desc);
			a.rd = ar[i].rd, a.wr = ar[i].wr, a.used = 1, a.max = i ? 500 : 0;
			rput("areas.dat", i, &a, sizeof a);
		}
	if (access("doors.dat", F_OK) < 0)
		for (i = 0; i < (int)(sizeof dr / sizeof dr[0]); i++) {
			memset(&d, 0, sizeof d);
			strcpy(d.name, dr[i].name), strcpy(d.cmd, dr[i].cmd);
			d.mins = 20, d.used = 1;
			rput("doors.dat", i, &d, sizeof d);
		}
	if (access("fareas.dat", F_OK) < 0) {
		memset(&f, 0, sizeof f);
		strcpy(f.name, "General"), strcpy(f.path, BBSDIR "/files/area1");
		f.wr = 10, f.used = 1;
		rput("fareas.dat", 0, &f, sizeof f);
	}
	if (access("users.dat", F_OK) < 0) {
		printf("The sysop's name on the BBS: ");
		flush();
		if (fdgetline(0, b, NAMESZ) < 0)
			return 1;
		clean(b);
		if (strlen(b) < 2 || strchr(b, '|') || !strcasecmp(b, "new") || !strcasecmp(b, "all")) {
			fdprintf(2, "bbsadm: that will not do for a name; run bbsadm -i again\n");
			return 1;
		}
		strcpy(u.name, b);
		if (getpass("Password, 4 to 23 characters: ", pw, sizeof pw) < 4 ||
		    getpass("Again: ", pw2, sizeof pw2) < 0 || strcmp(pw, pw2)) {
			fdprintf(2, "bbsadm: too short, or not the same; run bbsadm -i again\n");
			return 1;
		}
		setpass(&u, pw);
		strcpy(u.from, "the console");
		u.level = 255;
		u.rows = 24;
		strcpy(cfg.sysop, u.name);
		if (adduser(&u) < 0 || !cfgsave()) {
			fdprintf(2, "bbsadm: the disk may be full\n");
			return 1;
		}
	}
	printf("The BBS is ready in " BBSDIR ".\n"
	       "  DECnet and serial lines: log in as " BBSUSER ".\n"
	       "  Telnet: telnetd -b -u " BBSUSER " -l /bin/bbs 2323, after netd; config puts it in /etc/rc.\n"
	       "  For /etc/crontab: 30 4 * * * root bbsadm -m\n");
	return 0;
}

int main(int argc, char **argv)
{
	static void (*const act[NPAGE])(int) = {nodes, users, msgs, fareas, doors, edtext, settings, 0};
	int c, k, old;

	if (argc == 2 && !strcmp(argv[1], "-i"))
		return install();
	if (argc > 2 || (argc == 2 && strcmp(argv[1], "-m"))) {
		fdprintf(2, "usage: bbsadm [-i | -m]\n");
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
		} else if ((c >= '1' && c <= '0' + NPAGE) || (c >= 100 && c < 100 + NPAGE)) {
			page = c >= 100 ? c - 100 : c - '1';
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
