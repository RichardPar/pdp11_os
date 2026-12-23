/* bbsadm: the sysop's program.
 *
 *	bbsadm		the screens: root, or a sysop from the BBS's menu
 *	bbsadm -i	set the BBS up: the user "bbs", BBSDIR, the sysop (root)
 *	bbsadm -m	upkeep, for cron: old messages, the log, leftovers
 *
 * As root it becomes the user bbs once it has done what only root may, so
 * that everything in BBSDIR belongs to that user. */
#include "bbs.h"

enum { P_NODES, P_USERS, P_MSGS, P_FILES, P_DOORS, P_TEXT, P_SET, P_LOG, NPAGE };
static const char *const pname[NPAGE] = {"Nodes", "Users", "Messages", "Files", "Doors", "Texts", "Settings", "Log"};
static const char *const help[NPAGE] = {
	"P page  C call to chat  K disconnect",
	"Enter edit  P password  L lock/unlock  D delete  / find",
	"Enter edit  A add  R read and delete  X purge  D drop the area",
	"Enter edit  A add  F its files  D drop the area",
	"Enter edit  A add  U move up  D delete",
	"Enter edit  D back to the text as shipped",
	"Enter change",
	"",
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

#define W 79				/* columns used: the last is left alone */
#define TOP 5				/* first row of the list */
#define NROW (rows - 8)

static const char *pagetitle(void)
{
	return inarea >= 0 ? "Files" : pname[page];
}

/* n of the line character h (a string: LH or DH), in the terminal's own
 * characters: out() turns them into + - | where it has none. */
static void bar(int n, const char *h)
{
	char f[80];
	int i;
	if (n > (int)sizeof f - 1)
		n = sizeof f - 1;
	for (i = 0; i < n; i++)
		f[i] = *h;
	f[i > 0 ? i : 0] = 0;
	out(f);
}
static void rule(int r)
{
	at(r, 1);
	out("\033[0;36m");
	bar(W, LH);
	out("\033[0m");
}

static int waiting;			/* uploads that wait for the sysop */

/* The top line: the BBS, and how it is doing. */
static void header(void)
{
	struct node d;
	char l[70], r[50], t[8];
	time_t now = time(0);
	int i, on = 0, pad;

	for (i = 0; i < MAXNODE; i++)
		on += nodeget(i, &d);
	strftime(t, sizeof t, "%H:%M", gmtime(&now));
	snprintf(l, sizeof l, "%s%s%s", cfg.name, inarea >= 0 ? "  files in " : "  sysop", inarea >= 0 ? fa.name : "");
	snprintf(r, sizeof r, "%d on  %d waiting  %ldK free  %s", on, waiting, diskfree(BBSDIR), t);
	pad = W - 2 - (int)strlen(l) - (int)strlen(r);
	at(1, 1);
	out("\033[0;1;37;44m %s%*s\033[%sm%s\033[37m \033[K\033[0m", l, pad > 0 ? pad : 1, "", waiting ? "33" : "37", r);
}

/* What the tab bar says, and what each page's keys are. */
static void tabs(void)
{
	int i;
	at(2, 1);
	for (i = 0; i < NPAGE; i++)
		if (i == page)
			out("\033[0;1;30;46m[%s]\033[0m ", pname[i]);
		else
			out("\033[0;36m%d\033[0;37m%s \033[0m", i + 1, pname[i]);
	out("\033[K");
}

static void bottom(void)
{
	const char *bad[] = {"No ", "No:", "It could not", "could not", "cannot", "failed", "There can be", "must start"};
	int i, red = 0;
	at(rows - 2, 1);
	for (i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++)
		red |= strstr(note, bad[i]) != 0;
	out("\033[0;%sm %s\033[K\033[0m", red ? "1;31" : "1;32", note);
}

/* ---- asking, in a box in the middle ---- */

static char dmsg[40];			/* in place of the hint, once */

static void box(const char *title, int w, int r0, int c0)
{
	int i;
	out("\033[0;1;36m");
	at(r0, c0);
	out(DTL DH);
	out("\033[1;33m %s ", title);
	out("\033[1;36m");
	bar(w - 5 - (int)strlen(title), DH);
	out(DTR);
	for (i = 1; i < 4; i++) {
		at(r0 + i, c0);
		out(DV);
		out("%*s", w - 2, "");
		out(DV);
	}
	at(r0 + 4, c0);
	out(DBL);
	bar(w - 2, DH);
	out(DBR);
	out("\033[0m");
	at(r0 + 3, c0 + 2);
	if (dmsg[0])
		out("\033[1;31m%s\033[0m", dmsg);
	else
		out("\033[0;36mEnter accepts   ^U clears\033[0m");
	dmsg[0] = 0;
}

static int boxw(int need)
{
	return need < 44 ? 44 : need > W - 1 ? W - 1 : need;
}

static int field(const char *label, char *v, int max)	/* 1 if changed */
{
	char b[90], old[90], pr[60];
	int w = boxw(strlen(label) + max + 6), r0 = rows / 2 - 2, c0 = (W + 1 - w) / 2 + 1;
	strcpy(b, v);
	strcpy(old, v);
	max = max > w - (int)strlen(label) - 5 ? w - (int)strlen(label) - 5 : max;
	box(pagetitle(), w, r0, c0);
	sprintf(pr, "|14%s:|07 ", label);
	at(r0 + 2, c0 + 2);
	ask(pr, b, max, A_KEEP);
	clean(b);
	strcpy(v, b);
	return strcmp(b, old) != 0;
}
static long numfield(const char *label, long v, long lo, long hi)
{
	char b[12];
	long n;
	for (;;) {
		sprintf(b, "%ld", v);
		field(label, b, sizeof b);
		n = atol(b);
		if (b[0] >= '0' && b[0] <= '9' && n >= lo && n <= hi)
			return n;
		sprintf(dmsg, "%ld to %ld", lo, hi);
	}
}
static int sure(const char *q)
{
	int w = boxw(strlen(q) + 14), r0 = rows / 2 - 2, c0 = (W + 1 - w) / 2 + 1;
	box("Are you sure?", w, r0, c0);
	at(r0 + 2, c0 + 2);
	return yes(q, 0);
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
		for (i = 0; i < MAXFAREA; i++) {
			struct farea x;
			if (rget("fareas.dat", i, &x, sizeof x) && x.used)
				idx[count++] = i;
		}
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
			" No Name                    Under Read Write Files New Directory";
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
		} else if (rget("fareas.dat", i, &f, sizeof f))
			{
			if (f.kind)
				sprintf(l, "%3d %-23s %5u %4u %5s %5s %3s %s", i + 1, f.name, f.parent, f.rd, "-", "category", "", f.path);
			else
				sprintf(l, "%3d %-23s %5u %4u %5u %5u %3d %s", i + 1, f.name, f.parent, f.rd, f.wr, f.nfiles, pending(i), f.path);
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
		case P_FILES: tc = inarea >= 0 ? (e.flags & F_NEW ? 33 : 0) : pending(i) ? 33 : 0; break;
		case P_TEXT: tc = strstr(l, "your own") ? 32 : 0; break;
		}
	at(TOP + r - top, 1);
	out("\033[%s;%dm%s %-.77s\033[K\033[0m", r == sel ? "7" : "0", tc ? tc : 37, r == sel ? ">" : " ", l);
}

static void logpage(void)
{
	static struct rd r;
	char l[100], day[12];
	time_t now = time(0);
	struct stat st;
	int i, calls = 0, new = 0, ups = 0, downs = 0;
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
			at(TOP + i, 1);
			out("\033[0;%sm %.77s\033[K\033[0m", strstr(l, "wrong") || strstr(l, "closed") ? "1;31" :
			    strstr(l, "sysop:") ? "33" : strstr(l, "new caller") ? "1;32" :
			    strstr(l, "loaded ") ? "36" : "37", l);
		}
		rdclose(&r);
	}
	at(TOP + NROW - 1, 1);
	out(" |15Today:|07 |11%d|07 calls, |10%d|07 new callers, |11%d|07 uploads, |11%d|07 downloads\033[K", calls, new, ups, downs);
}

static void drawrows(void)
{
	int i;
	for (i = 0; i < NROW; i++)
		if (top + i < count && page != P_LOG)
			drawrow(top + i);
		else {
			at(TOP + i, 1);
			out("\033[K");
		}
	if (page == P_LOG)
		logpage();
	else if (!count) {
		at(TOP, 1);
		out(page == P_NODES ? " Nobody is on." : " None.");
	}
}

static void draw(void)
{
	int i;
	waiting = 0;
	for (i = 0; i < MAXFAREA; i++) {
		struct farea x;
		if (rget("fareas.dat", i, &x, sizeof x) && x.used)
			waiting += pending(i);
	}
	header();
	tabs();
	at(3, 1);
	out("\033[0;1;36m  %s\033[K\033[0m", heading());
	rule(4);
	drawrows();
	rule(rows - 3);
	if (page != P_LOG && count > NROW) {
		at(rows - 3, W - 10);
		out("\033[0;36m %d/%d \033[0m", sel + 1, count);
	}
	bottom();
	at(rows - 1, 1);
	out("\033[K");
	at(rows, 1);
	out("\033[0;30;46m %s%s  Q quit\033[K\033[0m", inarea >= 0 ?
	    "Enter describe  Y approve  D delete  S scan the directory  Esc back" : help[page], inarea >= 0 ? "" : "  Tab page");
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
		status(change(idx[sel], chlevel, v) ? "%s changed." : "%s could not be changed.", x.name);
		break;
	case 'p':
		b[0] = 0;
		field("New password, 4 to 23 characters", b, sizeof b);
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
		clear();
		chatname = cfg.sysop;
		chat();
		break;
	}
}

static void readarea(int area)
{
	static char t[MAXTEXT + 1];
	struct msg m;
	char b[24], *p, *e;
	u32 num = mlast(area) + 1;
	int c, dir = -1;
	while (mget(area, num, dir, &m, 0)) {
		clear();
		nlines = 0;
		out("|14#%lu|07 %s\n|11From:|07 %s  |11To:|07 %s\n|11Subject:|07 %s\n\n", m.num, dstr(m.date, b), m.from, m.to, m.subj);
		mtext(area, &m, t);
		for (p = t; *p && nlines < rows - 3; p = e) {
			if ((e = strchr(p, '\n')))
				*e++ = 0;
			else
				e = p + strlen(p);
			out("%s\n", p);
		}
		at(rows, 1);
		out("|03Enter or P older  N newer  D delete  Q back|07");
		num = m.num;
		c = key(-1L) | 040;
		if (c == 'q' || c == (033 | 040))
			return;
		if (c == 'd' && mflag(area, num, M_DEL))
			status("Message %lu deleted.", num);
		dir = c == 'n' ? 1 : -1;
		if (c == 'n' && !mget(area, num, 1, &m, 0))
			num++, dir = -1;	/* that was the newest: show it again */
	}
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

static void fareas(int c)
{
	struct farea a;
	struct stat st;
	int i, n, k = 0;
	if (inarea >= 0) {
		areafiles(c);
		return;
	}
	if (c == 'a') {
		for (i = 0; i < MAXFAREA && rget("fareas.dat", i, &a, sizeof a) && a.used; i++)
			;
		if (i == MAXFAREA) {
			status("There can be %d areas.", MAXFAREA);
			return;
		}
		memset(&a, 0, sizeof a);
		{
			int w = boxw(60), r0 = rows / 2 - 2, c0 = (W + 1 - w) / 2 + 1;
			box("Add", w, r0, c0);
			at(r0 + 2, c0 + 2);
			a.kind = yes("A category, to hold other areas?  (No: a directory of files)", 0) ? FA_SECT : 0;
		}
		a.wr = 10;
	} else if (!count || !rget("fareas.dat", i = idx[sel], &a, sizeof a))
		return;
	switch (c) {
	case 'a':
	case '\n':
		field(a.kind ? "Name of the category" : "Name", a.name, sizeof a.name);
		if (!a.name[0])
			break;
		a.parent = numfield("Under which category (0: the top)", a.parent, 0, MAXFAREA);
		for (n = a.parent; n > 0 && n != i + 1 && k++ < MAXFAREA; ) {
			struct farea x;
			n = rget("fareas.dat", n - 1, &x, sizeof x) ? x.parent : 0;
		}
		if (n == i + 1) {
			status("An area cannot be under itself or what is under it.");
			break;
		}
		if (c == 'a') {			/* a path to start from: where it sits, and its name */
			struct farea x;
			char *p, *q = a.path;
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
		a.used = 1;
		if (a.path[0] != '/') {
			status("The path must start with /.");
			break;
		}
		if (stat(a.path, &st) < 0 && mkdir(a.path, 0700) < 0) {
			status("%s: %s", a.path, strerror(errno));
			break;
		}
		status(!rput("fareas.dat", i, &a, sizeof a) ? "It could not be saved." : access(a.path, R_OK | X_OK) < 0 ?
		       "Saved, but the user bbs cannot read that directory." : !a.kind && access(a.path, W_OK) < 0 ?
		       "Saved.  Nobody can upload there: the user bbs may not write in it." : "Saved.");
		break;
	case 'f':
		if (a.kind) {
			status("A category holds other areas: press Enter to change it.");
			break;
		}
		inarea = i;
		fa = a;
		sel = top = 0;
		break;
	case 'd':
		if (pending(i))
			status("Uploads wait in it: approve or delete them first.");
		else if (sure("Drop this area?  (Its files stay on the disk.)")) {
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
	clear();
	termend();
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
	termraw();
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
	int c, old;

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
	gather();
	draw();
	for (;;) {
		c = key(page == P_NODES ? 2000L : -1L);
		if (c == K_NONE) {		/* the nodes, as they are now */
			old = count;
			gather();
			if (count != old)
				drawrows();
			else
				for (old = top; old < count && old < top + NROW; old++)
					drawrow(old);
			header();
			bottom();
			continue;
		}
		if (c >= 'A' && c <= 'Z')
			c |= 040;
		old = sel;
		note[0] = 0;
		if (c == K_UP || c == K_DOWN) {
			sel += c == K_UP ? -(sel > 0) : sel < count - 1;
			if (sel == old)
				continue;
			if (sel < top || sel >= top + NROW) {
				gather();
				drawrows();
			} else {
				drawrow(old);
				drawrow(sel);
			}
			bottom();
			continue;
		}
		if (inarea >= 0 && (c == 033 || c == '\t' || c == K_LEFT || c == K_RIGHT || c == 'q')) {
			sel = inarea = -1;	/* back to the areas */
			sel = top = 0;
		} else if (c == '\t' || c == K_RIGHT || c == K_LEFT) {
			page = (page + (c == K_LEFT ? NPAGE - 1 : 1)) % NPAGE;
			sel = top = 0;
		} else if (c >= '1' && c <= '0' + NPAGE) {
			page = c - '1';
			sel = top = 0;
		} else if (c == 'q' || c == 3) {
			clear();
			bye(0);
		} else if (act[page] && strchr("\n/acdfklprsuxy", c))
			act[page](c);
		gather();
		draw();
	}
}
