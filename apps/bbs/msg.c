/* Messages: reading, writing, private mail. */
#include "call.h"
#include <ndbm.h>
#include <fcntl.h>

#define WIDTH 75
#define MAXLINE 100
static char body[MAXTEXT + 1];		/* a message read, or being written */

/* ---- the editor: lines in body, one after the other, each ending in \n ---- */

static int blen;

static char *line(int n)		/* start of line n, from 1; 0 if none */
{
	char *p = body;
	while (--n && (p = strchr(p, '\n')))
		p++;
	return p && *p ? p : 0;
}
static int count(void)
{
	int n = 0;
	char *p;
	for (p = body; *p; p++)
		n += *p == '\n';
	return n;
}
static int put(int n, const char *s)	/* a line before line n; 0: at the end */
{
	int k = strlen(s) + 1;
	char *p = n ? line(n) : 0;
	if (blen + k > MAXTEXT || count() >= MAXLINE)
		return 0;
	if (!p)
		p = body + blen;
	memmove(p + k, p, body + blen - p + 1);
	memcpy(p, s, k - 1);
	p[k - 1] = '\n';
	blen += k;
	return 1;
}
static void cut(int n)
{
	char *p = line(n), *e;
	if (!p)
		return;
	e = strchr(p, '\n') + 1;
	memmove(p, e, body + blen - e + 1);
	blen -= e - p;
}

static void quote(const struct msg *re)
{
	static char t[MAXTEXT + 1];
	char b[WIDTH + 1], *p, *e;
	int n;
	mtext(re->num ? re->spare[0] : 0, re, t);
	sprintf(b, "%s wrote:", re->from);
	put(0, b);
	for (p = t; *p; p = e) {
		if ((e = strchr(p, '\n')))
			*e++ = 0;
		else
			e = p + strlen(p);
		n = strlen(p);
		b[0] = '>', b[1] = ' ';
		strncpy(b + 2, p, WIDTH - 2);
		b[WIDTH] = 0;
		if (n && (*p != '>' || p[1] != '>'))
			put(0, b);
	}
}

/* 1 if there is something to send. */
static int edit(const struct msg *re)
{
	char b[WIDTH + 3], pr[16], *p, *e;
	int n, k, at = 0, rest = 0;

	body[0] = blen = 0;
	out("|07End with |15/s|07 on a line of its own to save, |15/h|07 for help.\n");
	b[0] = 0;
	for (;;) {
		sprintf(pr, "|08%3d|07 ", at ? at : count() + 1);
		k = ask(pr, b, WIDTH, A_WRAP | (rest ? A_KEEP : 0));
		rest = 0;
		if (k < 0 && b[0] == '/' && (!b[2] || b[2] == ' ')) {
			n = b[2] ? atoi(b + 3) : 0;
			switch (b[1] | 040) {
			case 's':
				return blen > 0;
			case 'a':
				if (yes("Throw this message away?", 0))
					return 0;
				continue;
			case 'l':
				nlines = 0;
				for (n = 1, p = body; *p && more(); p = e, n++) {
					e = strchr(p, '\n') + 1;
					out("|08%3d|07 %.*s\n", n, (int)(e - p - 1), p);
				}
				continue;
			case 'q':
				if (re)
					quote(re), out("Quoted: %d lines so far.\n", count());
				else
					out("This is not a reply.\n");
				continue;
			case 'd':
				if (n > 0 && line(n))
					cut(n), out("Line %d deleted.\n", n);
				else
					out("Which line?  For example /d 3\n");
				continue;
			case 'i':
				at = n > 0 && line(n) ? n : 0;
				if (at)
					out("Inserting before line %d; /i alone goes back to the end.\n", at);
				continue;
			case 'e':
				if (n <= 0 || !(p = line(n))) {
					out("Which line?  For example /e 3\n");
					continue;
				}
				e = strchr(p, '\n');
				k = e - p > WIDTH - 1 ? WIDTH - 1 : e - p;
				memcpy(b, p, k);
				b[k] = 0;
				sprintf(pr, "|08%3d|07 ", n);
				ask(pr, b, WIDTH, A_KEEP);
				cut(n);
				put(line(n) ? n : 0, b);
				continue;
			case 'h':
				out("  /s      save and send\n  /a      abandon it\n  /l      list what is written\n"
				    "  /e 3    edit line 3\n  /d 3    delete line 3\n  /i 3    insert before line 3\n"
				    "  /q      quote the message answered\n");
				continue;
			}
		}
		if (k >= 0) {			/* wrapped: the rest starts the next line */
			char c = b[k];
			b[k] = 0;
			if (k && b[k - 1] == ' ')
				b[k - 1] = 0;
			n = put(at, b);
			b[k] = c;
			memmove(b, b + k, strlen(b + k) + 1);
			rest = 1;
		} else
			n = put(at, b);
		if (!n) {
			out("|12The message is as long as it can be.|07  /s saves it.\n");
			at = rest = 0;
		} else if (at)
			at++;
	}
}


/* ---- the address book: aliases and lists, in the data base "book" ----
 * The key is the owner's name and the alias, in small letters, with a / between;
 * the value is the names it stands for, with commas between. */

#define MAXTO 20
#define LISTSZ 240

static char *bkey(const char *alias)
{
	static char k[NAMESZ * 2 + 2];
	char *p;
	sprintf(k, "%s/%.*s", u.name, NAMESZ - 1, alias);
	for (p = k; *p; p++)
		if (*p >= 'A' && *p <= 'Z')
			*p |= 040;
	return k;
}

static int bget(const char *alias, char *val)	/* 1 if there is one */
{
	DBM *db;
	datum k, v;
	int ok = 0;
	if (!(db = dbm_open("book", O_RDONLY, 0600)))
		return 0;
	k.dptr = bkey(alias), k.dsize = strlen(k.dptr);
	v = dbm_fetch(db, k);
	if (v.dptr && v.dsize < LISTSZ) {
		memcpy(val, v.dptr, v.dsize);
		val[v.dsize] = 0;
		ok = 1;
	}
	dbm_close(db);
	return ok;
}

static int bput(const char *alias, const char *val)	/* val 0: remove it */
{
	DBM *db;
	datum k, v;
	int ok = 0;
	if (!lock("book"))
		return 0;
	if ((db = dbm_open("book", O_RDWR | O_CREAT, 0600))) {
		k.dptr = bkey(alias), k.dsize = strlen(k.dptr);
		if (val) {
			v.dptr = (char *)val, v.dsize = strlen(val);
			ok = dbm_store(db, k, v, DBM_REPLACE) == 0;
		} else
			ok = dbm_delete(db, k) == 0;
		dbm_close(db);
	}
	unlock("book");
	return ok;
}

/* The caller's entries, one to a line. */
static void blist(void)
{
	DBM *db;
	datum k, v;
	char pre[NAMESZ + 2], val[LISTSZ];
	int n = 0, l;
	sprintf(pre, "%s/", u.name);
	for (l = 0; pre[l]; l++)
		if (pre[l] >= 'A' && pre[l] <= 'Z')
			pre[l] |= 040;
	l = strlen(pre);
	if (!(db = dbm_open("book", O_RDONLY, 0600))) {
		out("Your address book is empty.\n");
		return;
	}
	nlines = 0;
	for (k = dbm_firstkey(db); k.dptr; k = dbm_nextkey(db)) {
		if (k.dsize <= l || memcmp(k.dptr, pre, l))
			continue;
		v = dbm_fetch(db, k);
		if (!v.dptr || v.dsize >= LISTSZ)
			continue;
		memcpy(val, v.dptr, v.dsize);
		val[v.dsize] = 0;
		out("|15%-16.*s|07 %s\n", k.dsize - l, k.dptr + l, val);
		n++;
		if (!more())
			break;
	}
	dbm_close(db);
	if (!n)
		out("Your address book is empty.\n");
}

/* A list is names with commas between; each must be a user. */
static int checklist(char *list)
{
	char *p, *e, nm[NAMESZ], out_[LISTSZ];
	struct user x;
	int n = 0;
	out_[0] = 0;
	for (p = list; *p; p = e) {
		while (*p == ',' || *p == ' ')
			p++;
		for (e = p; *e && *e != ','; e++)
			;
		if (e == p)
			break;
		if (e - p >= NAMESZ) {
			out("A name is too long.\n");
			return 0;
		}
		memcpy(nm, p, e - p);
		nm[e - p] = 0;
		clean(nm);
		if (finduser(nm, &x) < 0) {
			out("There is no %s here.\n", nm);
			return 0;
		}
		if (strlen(out_) + strlen(x.name) + 2 >= LISTSZ) {
			out("That is too long a list.\n");
			return 0;
		}
		if (n++)
			strcat(out_, ",");
		strcat(out_, x.name);
	}
	strcpy(list, out_);
	return n;
}

static void addressbook(void)
{
	char a[NAMESZ], list[LISTSZ];
	for (;;)
		switch (menu("|14Address book|07 (L A D Q): ")) {
		case 'Q': return;
		case '\n': break;
		case 'L': blist(); break;
		case 'A':
			if (!ask("|14Alias (a short name):|07 ", a, 16, 0))
				break;
			clean(a);
			if (strchr(a, ',') || strchr(a, ' ') || !a[0]) {
				out("An alias is one word.\n");
				break;
			}
			if (finduser(a, &(struct user){0}) >= 0) {
				out("That is somebody's name.  Choose another.\n");
				break;
			}
			out("|07One name for an alias, or several with commas for a list.\n");
			if (bget(a, list))
				out("Now: %s\n", list);
			if (!ask("|14Names:|07 ", list, sizeof list, 0) || !checklist(list))
				break;
			if (bput(a, list))
				out("Saved: %s is %s.\n", a, list);
			else
				out("It could not be saved.\n");
			break;
		case 'D':
			if (ask("|14Alias to remove:|07 ", a, 16, 0)) {
				clean(a);
				if (bget(a, list) && bput(a, 0))
					out("Removed.\n");
				else
					out("There is no %s.\n", a);
			}
			break;
		}
}

/* To: one name, an alias, or several of them with commas.  The users, each once, in
 * names; how many, or -1 if something is wrong (and said so). */
static int expand(const char *to, char names[][NAMESZ])
{
	char t[LISTSZ], list[LISTSZ], nm[NAMESZ], *p, *e, *q, *r;
	struct user x;
	int n = 0, i;

	strncpy(t, to, sizeof t - 1);
	t[sizeof t - 1] = 0;
	for (p = t; *p; p = e) {
		while (*p == ',' || *p == ' ')
			p++;
		for (e = p; *e && *e != ','; e++)
			;
		if (e == p)
			break;
		if (e - p >= NAMESZ) {
			out("A name is too long.\n");
			return -1;
		}
		memcpy(nm, p, e - p);
		nm[e - p] = 0;
		clean(nm);
		if (!strcasecmp(nm, "sysop"))
			strcpy(nm, cfg.sysop);
		if (finduser(nm, &x) >= 0)		/* a person: before an alias of that name */
			strcpy(list, x.name);
		else if (!bget(nm, list)) {
			out("There is no %s here.\n", nm);
			return -1;
		}
		for (q = list; *q; q = r) {
			char w[NAMESZ];
			r = strchr(q, ',');
			i = r ? (int)(r - q) : (int)strlen(q);
			r = r ? r + 1 : q + i;
			if (i >= NAMESZ)
				continue;
			memcpy(w, q, i);
			w[i] = 0;
			for (i = 0; i < n && strcasecmp(names[i], w); i++)
				;
			if (i < n)
				continue;
			if (n == MAXTO) {
				out("That is more than %d people.\n", MAXTO);
				return -1;
			}
			strcpy(names[n++], w);
		}
	}
	if (!n)
		out("To whom?\n");
	return n ? n : -1;
}

void compose(int area, const char *to, const char *subj, const struct msg *re)
{
	static struct user x;
	static char names[MAXTO][NAMESZ];
	char dest[LISTSZ];
	struct msg m;
	int n = 1, i, sent = 0;

	memset(&m, 0, sizeof m);
	dest[0] = 0;
	if (to)
		strncpy(dest, to, sizeof dest - 1);
	else if (!ask(area ? "|14To (Enter: everybody):|07 " : "|14To (a name, an alias, or several with commas):|07 ",
		      dest, sizeof dest, 0)) {
		if (!area)
			return;
		strcpy(dest, "All");
	}
	clean(dest);
	if (!area) {
		if ((n = expand(dest, names)) < 0)
			return;
	} else {
		strncpy(m.to, dest, NAMESZ - 1);
		if (strcasecmp(m.to, "all") && finduser(m.to, &x) >= 0)
			strcpy(m.to, x.name);
	}
	if (subj) {
		strncpy(m.subj, subj, sizeof m.subj - 1);
		out("|14Subject:|07 %s\n", m.subj);
	} else if (!ask("|14Subject:|07 ", m.subj, sizeof m.subj, 0))
		return;
	clean(m.subj);
	strcpy(m.from, u.name);
	if (re)
		m.reply = re->num;
	if (!edit(re)) {
		out("Not sent.\n");
		return;
	}
	for (i = 0; i < n; i++) {
		if (!area)
			strcpy(m.to, names[i]);
		m.num = 0;
		if (mpost(area, &m, body, blen)) {
			sent++;
			if (!area && n == 1)
				out("|10Sent: mail %lu.|07\n", m.num);
			else if (area)
				out("|10Posted as message %lu.|07\n", m.num);
			if (u.read[area] == m.num - 1)	/* one's own is not new */
				u.read[area] = m.num;
		} else
			out("|12It could not be saved to %s: the disk may be full.|07\n", m.to);
	}
	if (sent && !area && n > 1)
		out("|10Sent to %d people.|07\n", sent);
	u.posts += area != 0 && sent;
	usave();
}

/* ---- reading ---- */

static const char *me(int area) { return area ? 0 : u.name; }
static int mod(const struct msg *m)	/* may the caller delete it? */
{
	return u.level >= SYSOP || !strcasecmp(m->from, u.name) || !strcasecmp(m->to, u.name);
}

static void display(const struct area *a, int area, const struct msg *m)
{
	char d[24], *p, *e;
	out("\n|08----------------------------------------------------------------------|07\n");
	nlines = 0;
	out("|14%s|07 #%lu  %s%s", a->name, m->num, dstr(m->date, d), m->flags & M_READ ? "  (read)" : "");
	if (m->reply)
		out("  answers #%lu", m->reply);
	out("\n|11From:|07 %-24s |11To:|07 %s\n|11Subject:|15 %s|07\n\n", m->from, m->to, m->subj);
	mtext(area, m, body);
	for (p = body; *p; p = e) {
		if ((e = strchr(p, '\n')))
			*e++ = 0;
		else
			e = p + strlen(p);
		out(*p == '>' ? "|03%s|07\n" : "%s\n", p);
		if (!more())
			break;
	}
}

/* From message num on, forward; only: not further than the area's end. */
static int reader(const struct area *a, int area, u32 num)
{
	struct msg m;
	char s[sizeof m.subj];
	int c, dir = 1;

	if (!mget(area, num, 0, &m, me(area)) && !mget(area, num, 1, &m, me(area))) {
		out("No more messages in %s.\n", a->name);
		return 1;
	}
	for (;;) {
		display(a, area, &m);
		if (m.num > u.read[area])
			u.read[area] = m.num;
		if (!area && !(m.flags & M_READ) && !strcasecmp(m.to, u.name))
			mflag(0, m.num, M_READ);
	again:
		out("\n");
		c = menu(mod(&m) ? "|14[Enter] next, [P]revious, [R]eply, [D]elete, [Q]uit:|07 " :
			 "|14[Enter] next, [P]revious, [R]eply, [A]gain, [Q]uit:|07 ");
		switch (c) {
		case 'Q':
			usave();
			return 0;
		case 'A':
			continue;
		case 'R':
			if (area && u.level < a->wr) {
				out("You may not write here.\n");
				goto again;
			}
			if (strncasecmp(m.subj, "Re: ", 4))
				snprintf(s, sizeof s, "Re: %s", m.subj);
			else
				strcpy(s, m.subj);
			m.spare[0] = area;	/* for quote() */
			compose(area, m.from, s, &m);
			goto again;
		case 'D':
			if (mod(&m) && yes("Delete it?", 0) && mflag(area, m.num, M_DEL))
				out("Deleted.\n");
			goto again;
		case 'P':
			dir = -1;
			break;
		case '\n':
		case 'N':
			dir = 1;
			break;
		default:
			goto again;
		}
		num = m.num;
		if (!mget(area, num, dir, &m, me(area))) {
			out(dir > 0 ? "That was the last.\n" : "That was the first.\n");
			if (dir > 0) {
				usave();
				return 1;
			}
			mget(area, num, 0, &m, me(area));
			goto again;
		}
	}
}

static void list(int area)
{
	struct msg m;
	char d[24];
	u32 num = 0;
	int n = number("|14From message number (Enter: the last 20):|07 ");
	if (n > 0)
		num = n - 1;
	else {
		num = mlast(area) + 1;
		for (n = 0; n < 20 && mget(area, num, -1, &m, me(area)); n++)
			num = m.num;
		num--;
	}
	nlines = 0;
	while (mget(area, num, 1, &m, me(area))) {
		out("%c|15%5lu|07 %-12.12s %-16.16s %-14.14s %.24s\n", m.num > u.read[area] ? '*' : ' ',
		    m.num, dstr(m.date, d), m.from, m.to, m.subj);
		if (!more())
			break;
		num = m.num;
	}
}

static int unread(int area)		/* counted to 99 */
{
	struct msg m;
	u32 num = u.read[area];
	int n = 0;
	while (n < 99 && mget(area, num, 1, &m, me(area)))
		num = m.num, n++;
	return n;
}

static int pick(void)
{
	struct area a;
	int i, n;
	nlines = 0;
	out("\n|11 No  Area                     New  About|07\n");
	for (i = 1; i < MAXAREA; i++)
		if (rget("areas.dat", i, &a, sizeof a) && canread(&a, i, &u)) {
			n = unread(i);
			out("|15%3d|07  %-23s %3d%c  %s\n", i, a.name, n, n == 99 ? '+' : ' ', a.desc);
			if (!more())
				break;
		}
	n = number("|14Which area?|07 ");
	return n > 0 && n < MAXAREA && rget("areas.dat", n, &a, sizeof a) && canread(&a, n, &u) ? n : 0;
}

static void scan(void)
{
	struct area a;
	struct msg m;
	int i, any = 0;
	for (i = 1; i < MAXAREA; i++)
		if (rget("areas.dat", i, &a, sizeof a) && canread(&a, i, &u) &&
		    mget(i, u.read[i], 1, &m, 0)) {
			any = 1;
			if (!reader(&a, i, m.num))
				break;
		}
	if (!any)
		out("Nothing new.\n");
}

void messages(void)
{
	static int area;
	struct area a;
	char pr[70];
	int c;

	doing("Messages");
	if (!area)
		for (area = 1; area < MAXAREA - 1 && !(rget("areas.dat", area, &a, sizeof a) &&
		     canread(&a, area, &u)); area++)
			;
	show("messages.txt");
	for (;;) {
		if (!rget("areas.dat", area, &a, sizeof a) || !canread(&a, area, &u)) {
			out("There is no message area for you.\n");
			area = 0;
			return;
		}
		sprintf(pr, "|14%s|07 (A S N R L P Q ?): ", a.name);
		switch (menu(pr)) {
		case '?': case '\n': show("messages.txt"); break;
		case 'Q': return;
		case 'A': if ((c = pick())) area = c; break;
		case 'S': scan(); break;
		case 'N': reader(&a, area, u.read[area] + 1); break;
		case 'R':
			if ((c = number("|14Message number:|07 ")) > 0)
				reader(&a, area, c);
			break;
		case 'L': list(area); break;
		case 'P':
			if (u.level < a.wr)
				out("You may not write here.\n");
			else
				compose(area, 0, 0, 0);
			break;
		}
	}
}

void mail(void)
{
	static struct area a;
	int c;
	strcpy(a.name, "Mail");
	doing("Mail");
	show("mail.txt");
	for (;;)
		switch (menu("|14Mail|07 (N R L W B Q ?): ")) {
		case '?': case '\n': show("mail.txt"); break;
		case 'Q': return;
		case 'N': reader(&a, 0, u.read[0] + 1); break;
		case 'R':
			if ((c = number("|14Mail number:|07 ")) > 0)
				reader(&a, 0, c);
			break;
		case 'L': list(0); break;
		case 'W': compose(0, 0, 0, 0); break;
		case 'B': addressbook(); break;
		}
}
