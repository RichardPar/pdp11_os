/* File areas: lists, viewing, and sending and receiving by way of bbsxfer. */
#include "call.h"

static struct farea fa;
static int area;

static char *dat(void)
{
	return fdat(area);
}
static int entry(int n, struct fent *f)
{
	return n > 0 && rget(dat(), n - 1, f, sizeof *f) && (f->flags & (F_USED | F_NEW)) == F_USED;
}
static char *path(const struct fent *f)
{
	static char p[PATHSZ];
	sprintf(p, "%s/%s", fa.path, f->name);
	return p;
}
static char *size(u32 n)
{
	static char b[12];
	if (n < 10000)
		sprintf(b, "%lu", n);
	else if (n < 10240000L)
		sprintf(b, "%luK", n >> 10);
	else
		sprintf(b, "%luM", n >> 20);
	return b;
}

/* A FILE_ID.DIZ in the directory describes the area: its first 10 lines.  0 if
 * the caller has seen enough. */
static int heading(void)
{
	static struct rd r;
	char p[90], l[160];
	int k, n, ok = 1;

	if ((!infile(p, fa.path, "FILE_ID.DIZ") && !infile(p, fa.path, "FILEID.DIZ")) || rdopen(&r, p) < 0)
		return 1;
	out("\n");
	for (k = 0; ok && k < 10 && (n = rdline(&r, l, sizeof l)) >= 0 && !memchr(l, 032, n); k++) {
		plain(l, 72);
		out("  |03");
		pcline(l);
		out("|07\n");
		ok = more();
	}
	rdclose(&r);
	return ok;
}

/* One file in the list: its number, its line, and what is said below it.  text is
 * what FILES.BBS says, its lines apart by newlines; 0: what the records keep. */
static int fline(int i, const struct fent *f, char *text)
{
	char d[24], t[ABOUTSZ], *p, *q, *first;
	int below;
	if (!text) {
		below = aboutget(area, i - 1, f, t);
		first = below ? "" : (char *)f->desc;
		text = below ? t : 0;
	} else {
		below = strchr(text, '\n') || strlen(text) > 34;
		first = below ? "" : text;
		if (!below)
			text = 0;
	}
	if (strlen(f->name) > 14) {		/* a long name has the line to itself; the rest is under it */
		out("|15%3d|07  %s\n", i, f->name);
		if (!more())
			return 0;
		out("     %-14s %5s  %.9s %5u  %.34s\n", "", size(f->size), dstr(f->date, d), f->downs, first);
	} else
		out("|15%3d|07  %-14s %5s  %.9s %5u  %.34s\n", i, f->name, size(f->size), dstr(f->date, d), f->downs, first);
	if (!more())
		return 0;
	for (p = text; p && *p; p = q) {	/* too much for the line: below it */
		if ((q = strchr(p, '\n')))
			*q++ = 0;
		else
			q = p + strlen(p);
		out("       |03");
		pcline(p);
		out("|07\n");
		if (!more())
			return 0;
	}
	return 1;
}

/* The number in the records of the file this is, looking on from near where the last was: 0 if none. */
static int find(int *hint, int count, const char *name, struct fent *f)
{
	int k, i;
	for (k = 0; k < count; k++) {
		i = (*hint + k) % count;
		if (entry(i + 1, f) && !strcasecmp(f->name, name)) {
			*hint = i + 1;
			return i + 1;
		}
	}
	return 0;
}

/* The directory's own FILES.BBS is the list: its heading, then each file in its order with what it
 * says of it, and then those it does not name (sent here since).  0: it has none, or it is too long
 * to go by. */
static int listbbs(void)
{
	static struct rd r;
	static char l[256], t[ABOUTSZ];
	static u8 shown[256];
	struct fent f;
	struct stat st;
	char p[90], *q;
	int n, len, count, i, hint = 0, cur = 0, lines = 0, head = 1;
	if (!infile(p, fa.path, "FILES.BBS") || stat(dat(), &st) < 0)
		return 0;
	count = st.st_size / sizeof f;
	if (count > (int)sizeof shown * 8 || rdopen(&r, p) < 0)
		return 0;
	memset(shown, 0, sizeof shown);
	t[0] = 0;
	for (;;) {
		n = rdline(&r, l, sizeof l);
		if (n >= 0 && memchr(l, 032, n))
			n = -1;
		if (n >= 0)
			plain(l, sizeof l);
		if (n >= 0 && strchr(" |+", l[0])) {		/* a heading, or more of the one before */
			for (q = l; *q == ' '; q++)
				;
			if (!cur && head && (*q == '|' || *q == '+')) {
				out("  |03");
				pcline(l);
				out("|07\n");
				if (!more())
					goto done;
			} else if (cur && *q && lines < 8) {
				if (*q == '|' || *q == '+')
					for (q++; *q == ' '; q++)
						;
				len = strlen(t);
				snprintf(t + len, sizeof t - len, "\n%.70s", q);
				lines++;
			}
			continue;
		}
		if (cur) {					/* the one before is done */
			if (entry(cur, &f)) {
				shown[(cur - 1) >> 3] |= 1 << ((cur - 1) & 7);
				if (!fline(cur, &f, t))
					goto done;
			}
			cur = 0;
		}
		if (n < 0)
			break;
		if (head) {
			head = 0;
			out("\n|11 No  Name            Size  Date       Gets  About|07\n");
		}
		q = fbdesc(l);
		if (fileok(l) && (cur = find(&hint, count, l, &f))) {
			snprintf(t, sizeof t, "%.70s", q);
			lines = 1;
		}
	}
	if (head)
		out("\n|11 No  Name            Size  Date       Gets  About|07\n");
	for (i = 1; i <= count; i++)			/* those it does not name */
		if (!(shown[(i - 1) >> 3] & 1 << ((i - 1) & 7)) && entry(i, &f) && !fline(i, &f, 0))
			goto done;
done:
	rdclose(&r);
	return 1;
}

static void list(void)
{
	struct fent f;
	int i, any = 0;
	nlines = 0;
	if (!heading())
		return;
	if (listbbs())
		return;
	out("\n|11 No  Name            Size  Date       Gets  About|07\n");
	for (i = 1; rget(dat(), i - 1, &f, sizeof f); i++) {
		if (!entry(i, &f))
			continue;
		any = 1;
		if (!fline(i, &f, 0))
			return;
	}
	if (!any)
		out("No files here yet.\n");
}

static void view(void)
{
	static struct rd r;
	struct fent f;
	char l[80];
	int n = number("|14View which number?|07 ");
	if (n < 0)
		return;
	if (!entry(n, &f) || access(path(&f), R_OK) < 0 || rdopen(&r, path(&f)) < 0) {
		out("It cannot be read.\n");
		return;
	}
	nlines = 0;
	while ((n = rdline(&r, l, sizeof l)) >= 0) {
		if (memchr(l, 0, n)) {
			out("It is not a text file.\n");
			break;
		}
		for (n = 0; l[n]; n++)
			if (l[n] == '\t')
				l[n] = ' ';
		clean(l);
		out("%s\n", l);
		if (!more())
			break;
	}
	rdclose(&r);
}

/* "z", "x", "1", "y" or "g"; 0: none. */
static char *protocol(int up)
{
	/* the choices are the prompt: menu() clears the line it asks on */
	if (!up)
		out("Ymodem-G is the fastest over TCP/IP, if your program has it.\n");
	switch (menu(up ? "|14Send with |15Z|14modem, |15X|14modem, Xmodem-|151|14K or |15Y|14modem?|07  [Q] for none: " :
	    "|14Receive with |15Z|14modem, |15X|14modem, Xmodem-|151|14K, |15Y|14modem or Ymodem-|15G|14?|07  [Q] for none: ")) {
	case 'Z': return "z";
	case 'X': return "x";
	case '1': return "1";
	case 'Y': return "y";
	case 'G': return up ? 0 : "g";
	}
	return 0;
}

/* How the last transfer went, shown again under the page drawn after it. */
static char said[100];

static void say(const char *m)
{
	strncpy(said, m, sizeof said - 1);	/* colour codes: no % in these */
	out(m);
	out("\n");
}

/* 1 if a transfer was started. */
static int download(void)
{
	static char want[8][PATHSZ];
	struct fent f;
	char *av[14], b[40], *p, *pr;
	int no[8], k = 0, n, i, st;

	if (!ask("|14Download which numbers?|07 ", b, sizeof b, 0))
		return 0;
	for (p = b; *p && k < 8;) {
		n = atoi(p);
		while (*p && *p != ' ' && *p != ',')
			p++;
		while (*p == ' ' || *p == ',')
			p++;
		if (!entry(n, &f)) {
			out("There is no file %d.\n", n);
			return 0;
		}
		strcpy(want[k], path(&f));
		no[k++] = n;
	}
	if (!k || !(pr = protocol(0)))
		return 0;
	if ((*pr == 'x' || *pr == '1') && k > 1) {
		out("Xmodem takes one file at a time: use Zmodem or Ymodem.\n");
		return 0;
	}
	out("Start receiving now.  ^X three times stops it.\n");
	i = 0;
	av[i++] = "bbsxfer";
	av[i++] = "s";
	av[i++] = pr;
	for (n = 0; n < k; n++)
		av[i++] = want[n];
	av[i] = 0;
	st = run(av, 0);
	drain(st);
	out("\n");
	if (st) {
		say("|12It did not finish.|07");
		return 1;
	}
	say("|10Done.|07");
	for (i = 0; i < k; i++)
		if (lock("files")) {
			if (entry(no[i], &f)) {
				f.downs++;
				rput(dat(), no[i] - 1, &f, sizeof f);
				logmsg("%d %s: downloaded %s", node + 1, u.name, f.name);
			}
			unlock("files");
		}
	u.downs += k;
	usave();
	return 1;
}

/* bbsxfer has left file k of this upload as hold/upPID.K.  It goes to the area's
 * holding directory under its name, with an entry in the list, and from there to
 * the area when the sysop approves it: at once, if this is the sysop. */
static void take(int k, const char *name)
{
	struct fent f;
	struct stat st;
	char tmp[90], b[FNAME];
	const char *why;

	sprintf(tmp, "hold/up%u.%d", (unsigned)getpid(), k);
	if (stat(tmp, &st) < 0)
		return;
	if (special(name)) {		/* they describe the whole area */
		out("%s is for the sysop to put there: it is not kept.\n", name);
		unlink(tmp);
		return;
	}
	memset(&f, 0, sizeof f);
	strncpy(b, name, sizeof b - 1);
	b[sizeof b - 1] = 0;
	for (;;) {
		if (!fileok(b) || special(b))
			out("%s cannot be its name here: use 1 to 63 letters, digits and . _ - + # ~ = , @ ( ).\n", b);
		else if (strlen(b) > DIRSIZ && !longnames(fa.path))
			out("This area's disk keeps names of 14 characters only: give %s a shorter one.\n", b);
		else {
			strcpy(f.name, b);
			if (access(path(&f), F_OK) < 0 && link(tmp, holdpath(area, b)) == 0)
				break;
			out("There is a %s already.\n", b);
		}
		if (!ask("|14Name for it (Enter: throw it away):|07 ", b, sizeof b, 0)) {
			unlink(tmp);
			return;
		}
	}
	unlink(tmp);
	f.size = st.st_size;
	f.date = time(0);
	strcpy(f.by, u.name);
	f.flags = F_USED | F_NEW;
	if (u.level >= SYSOP) {
		if ((why = release(area, fa.path, f.name)))
			out("It waits with the other uploads: %s.\n", why);
		else
			f.flags = F_USED;
	}
	if (fadd(area, &f) < 0) {
		unlink(f.flags & F_NEW ? holdpath(area, f.name) : path(&f));
		out("|12It could not be added.|07\n");
		return;
	}
	logmsg("%d %s: uploaded %s, %lu bytes", node + 1, u.name, f.name, f.size);
	u.ups++;
	usave();
	ask("|14Describe it:|07 ", f.desc, sizeof f.desc, 0);
	clean(f.desc);
	if (lock("files")) {		/* found again by name: the sysop may have acted */
		struct fent x;
		int i;
		for (i = 0; rget(dat(), i, &x, sizeof x); i++)
			if (x.flags & F_USED && !strcmp(x.name, f.name)) {
				strcpy(x.desc, f.desc);
				rput(dat(), i, &x, sizeof x);
				break;
			}
		unlock("files");
	}
	fcount(area);			/* the sysop's screens count those that wait */
	if (f.flags & F_NEW)
		say("|10Thank you.|07  It will be listed when the sysop has seen it.");
}

static int upload(void)
{
	static struct rd r;
	char *av[7], room[12], base[90], l[FNAME + 8], name[FNAME], *pr;
	long kb;
	int k;

	if (u.level < fa.wr) {
		out("You may not upload here.\n");
		return 0;
	}
	if (access(fa.path, W_OK) < 0) {
		out("This area takes no uploads.\n");
		return 0;
	}
	mkdir("hold", 0700);
	mkdir(holdpath(area, ""), 0700);
	kb = diskfree(".") - cfg.minfree;
	if (cfg.maxup && kb > cfg.maxup)
		kb = cfg.maxup;
	if (kb <= 0) {
		out("There is no room for uploads now.\n");
		return 0;
	}
	if (!(pr = protocol(1)))
		return 0;
	name[0] = 0;
	if ((*pr == 'x' || *pr == '1') && !ask("|14Its name:|07 ", name, sizeof name, 0))
		return 0;
	out("Up to %ld KB.  Start sending now.  ^X three times stops it.\n", kb);
	sprintf(base, "hold/up%u", (unsigned)getpid());
	sprintf(room, "%ld", kb);
	av[0] = "bbsxfer", av[1] = "r", av[2] = pr, av[3] = base, av[4] = room;
	av[5] = 0;
	k = run(av, 0);
	drain(k);
	out("\n");
	say(k ? "|12It did not finish.|07" : "|10Received.|07");
	/* the whole files that came, one name to a line */
	if (access(base, R_OK) == 0 && rdopen(&r, base) == 0) {
		for (k = 0; rdline(&r, l, sizeof l) >= 0; k++)
			take(k, *l ? l : name);
		rdclose(&r);
	}
	unlink(base);
	if (k < 100) {
		sprintf(base + strlen(base), ".%d", k);
		unlink(base);		/* the one that broke off */
	}
	return 1;
}

/* The areas are a tree: each has the one it is under (farea.parent, +1).  An
 * area with others under it is a folder as well as a place for files. */
static int seen(const struct farea *a)
{
	return a->used && u.level >= a->rd;
}
static u8 cpar[MAXFAREA], cvis[MAXFAREA];	/* of each area: what it is under, and if the caller may see it */
static void load(void)
{
	struct farea a;
	int i;
	for (i = 0; i < MAXFAREA; i++) {
		cvis[i] = rget("fareas.dat", i, &a, sizeof a) && seen(&a);
		cpar[i] = a.parent;
	}
}
static int children(int up)		/* how many the caller can see under up (+1; 0: the top) */
{
	int i, n = 0;
	for (i = 0; i < MAXFAREA; i++)
		n += cvis[i] && cpar[i] == up;
	return n;
}
static char *trail(int at)		/* "Pdp11 / Games" for the area at (+1) */
{
	static char t[100], n[8][NAMESZ];
	struct farea a;
	int k = 0, i;
	t[0] = 0;
	while (at > 0 && k < 8 && rget("fareas.dat", at - 1, &a, sizeof a) && a.used) {
		strcpy(n[k++], a.name);
		at = a.parent;
	}
	for (i = k - 1; i >= 0; i--) {
		strncat(t, n[i], sizeof t - strlen(t) - 1);
		if (i)
			strncat(t, " / ", sizeof t - strlen(t) - 1);
	}
	return t;
}

/* Walk the tree from the folder up (+1); the area chosen, or -1. */
static int pick(int up)
{
	struct farea a, c;
	int i, n, no[MAXFAREA];
	char b[12];

	load();
	for (;;) {
		nlines = 0;
		n = 0;
		out("\n|11 %s|07\n", up ? trail(up) : "File areas");
		out("|03 No  Area                     Files  Under it|07\n");
		for (i = 0; i < MAXFAREA; i++)
			if (cvis[i] && cpar[i] == up && rget("fareas.dat", i, &a, sizeof a)) {
				int sub = children(i + 1);
				no[n++] = i;
				if (a.kind)
					out("|15%3d|07  |14%-23s|07 %5s  |10%d in it|07\n", n, a.name, "", sub);
				else if (sub)
					out("|15%3d|07  |14%-23s|07 %5u  |10%d more|07\n", n, a.name, a.nfiles, sub);
				else
					out("|15%3d|07  %-23s %5u\n", n, a.name, a.nfiles);
				if (!more())
					break;
			}
		if (!n && !up) {
			out("There is no file area for you.\n");
			return -1;
		}
		if (!n)
			out("Nothing under it.\n");
		if (up)
			rget("fareas.dat", up - 1, &c, sizeof c);
		ask(up ? (c.kind ? "|14Number to open, |15U|14 up, Enter to leave:|07 " :
		    "|14Number to open, |15F|14 for the files in here, |15U|14 up, Enter to leave:|07 ") :
		    "|14Number to open, Enter to leave:|07 ", b, sizeof b, 0);
		if (!b[0])
			return -1;
		if ((b[0] | 040) == 'u' && up) {
			rget("fareas.dat", up - 1, &c, sizeof c);
			up = c.parent;
			continue;
		}
		if (up)
			rget("fareas.dat", up - 1, &c, sizeof c);
		if ((b[0] | 040) == 'f' && up) {
			if (!c.kind)
				return up - 1;
			out("It is a category: it has no files of its own.\n");
			continue;
		}
		i = atoi(b) - 1;
		if (b[0] < '0' || b[0] > '9' || i < 0 || i >= n) {
			out("There is no %s.\n", b);
			continue;
		}
		i = no[i];
		rget("fareas.dat", i, &a, sizeof a);
		if (!a.kind && !children(i + 1))
			return i;
		up = i + 1;
	}
}

void files(void)
{
	char pr[70];
	int n, c;
	doing("Files");
	if ((area = pick(0)) < 0)
		return;
	show("files.txt");
	for (;;) {
		if (!rget("fareas.dat", area, &fa, sizeof fa) || !fa.used || u.level < fa.rd)
			return;
		sprintf(pr, "|14%s|07 (A L V D U Q ?): ", fa.name);
		switch (c = menu(pr)) {
		case '?': case '\n': show("files.txt"); break;
		case 'Q': return;
		case 'A': if ((n = pick(fa.parent)) >= 0) area = n; break;
		case 'L': list(); break;
		case 'V': view(); break;
		case 'D': case 'U':
			/* after a transfer, what it left on the screen goes */
			if (c == 'D' ? download() : upload()) {
				show("files.txt");
				if (said[0]) {
					out(said);
					out("\n");
				}
				said[0] = 0;
			}
			break;
		}
	}
}
