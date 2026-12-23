/* bbsadm's overlay: nodes, users, messages, doors, texts, settings. */
#include "bbsadm.h"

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

void users(int c)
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

void nodes(int c)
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

void msgs(int c)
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

void doors(int c)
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

void edtext(int c)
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

void settings(int c)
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
