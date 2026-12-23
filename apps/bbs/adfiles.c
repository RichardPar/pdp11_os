/* bbsadm's overlay: the file areas. */
#include "bbsadm.h"

/* List what is in the directory and not in the list: how many. */
/* The names a directory's FILES.BBS lists, as "\nname\nname\n" in lower case: that is the
 * list then, and not what else lies in the directory.  0 if it has none (or there is no room). */
static char *listing(const char *dir)
{
	static struct rd r;
	static char l[256];
	char p[90], *out, *q;
	int len, top = 1, n;
	if (!infile(p, dir, "FILES.BBS") || rdopen(&r, p) < 0)
		return 0;
	if (!(out = malloc(4096))) {
		rdclose(&r);
		return 0;
	}
	out[0] = '\n';
	while ((len = rdline(&r, l, sizeof l)) >= 0 && !memchr(l, 032, len)) {
		plain(l, sizeof l);
		if (strchr(" |+", l[0]))
			continue;
		if ((q = strchr(l, ' ')))
			*q = 0;
		n = strlen(l);
		if (!fileok(l) || top + n + 1 >= 4096)
			continue;
		for (q = l; *q; q++)
			out[top++] = *q >= 'A' && *q <= 'Z' ? *q + 32 : *q;
		out[top++] = '\n';
	}
	out[top] = 0;
	rdclose(&r);
	return out;
}

static int scandir(int area, const char *dir)
{
	struct direct *de;
	struct fent f, x;
	struct stat st;
	DIR *d;
	char p[110], key[18], *only;
	int k, new = 0;
	if (!(d = opendir(dir)))
		return -1;
	only = listing(dir);
	while ((de = readdir(d))) {	/* also an NFS mount's long names */
		if (de->d_namlen > DIRSIZ)
			continue;
		memset(&f, 0, sizeof f);
		memcpy(f.name, de->d_name, de->d_namlen);
		if (!fileok(f.name) || special(f.name))
			continue;
		if (only) {
			sprintf(key, "\n%s\n", f.name);
			for (k = 0; key[k]; k++)
				if (key[k] >= 'A' && key[k] <= 'Z')
					key[k] += 32;
			if (!strstr(only, key))
				continue;
		}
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
	closedir(d);
	free(only);
	return new;
}

static void upd(int area, int i, const struct fent *f)	/* one the caller's side may have counted meanwhile */
{
	struct fent x;
	if (!lock("files"))
		return;
	if (rget(fdat(area), i, &x, sizeof x) && !strcmp(x.name, f->name)) {
		strcpy(x.desc, f->desc);
		x.flags = f->flags;
		rput(fdat(area), i, &x, sizeof x);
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
	upd(area, n, f);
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
		upd(inarea, idx[sel], &f);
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
		upd(inarea, idx[sel], &f);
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
			upd(inarea, idx[sel], &f);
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
	struct farea x;
	char (*lab)[60];
	const char **ptr;
	int *num;
	int i, j, k, n = 1, sel_ = 0, up, depth, cats = 1;

	for (i = 0; i < MAXFAREA; i++)
		cats += fuse[i] && fkind[i];
	lab = malloc(cats * sizeof *lab);
	ptr = malloc(cats * sizeof *ptr);
	num = malloc(cats * sizeof *num);
	if (!lab || !ptr || !num) {
		free(lab), free(ptr), free(num);
		return -1;
	}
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
		{
			int chain[8], m = 0, at = i + 1;	/* its way down from the top */
			while (at > 0 && m < 8 && fuse[at - 1])
				chain[m++] = at, at = fpar[at - 1];
			for (j = m - 1; j >= 0; j--)
				if (rget("fareas.dat", chain[j] - 1, &x, sizeof x)) {
					k = strlen(lab[n]);
					snprintf(lab[n] + k, sizeof lab[n] - k, "%s%s", j == m - 1 ? "" : " / ", x.name);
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
	i = i < 0 ? -1 : num[i];
	free(lab), free(ptr), free(num);
	return i;
}

void fareas(int c)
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

/* For bbsadm -a: the files in dir and what FILES.BBS says of them.  How many were added. */
int scanarea(int area, const char *dir, int *described)
{
	int n = scandir(area, dir);
	*described = filesbbs(area, dir);
	fcount(area);
	return n;
}
