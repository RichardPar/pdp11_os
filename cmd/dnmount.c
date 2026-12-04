/* /lib/dnmount: serve another DECnet node's files, through its FAL, for
 * mount, which runs it for a source with "::".
 *
 *	mount 'NODE"user password"::dir' /mnt
 *	umount /mnt
 *
 * The kernel sends what is done to files under /mnt here (see
 * sys/kern/rfs.c), and this answers it in DAP, with dncopy's code:
 * directories are listed when looked in (again after a while, to see
 * changes), a file is fetched whole when first read or written, into a
 * cache under /tmp, and sent back whole when the last process using it
 * lets go of it after writing.  Text files (records) become lines on the
 * way in, and lines records on the way out, as dncopy does.  rm deletes,
 * mv renames on the node.  Directories cannot be made or removed.
 *
 * It runs as a daemon from the mount until umount; -t writes what it does
 * to /tmp/dnmount.log. */
#define DNMOUNT
#include "dncopy.c"
#include <signal.h>
#include <time.h>
#include <sys/abi.h>

int rfsmount(const char *dir, const char *from);

#define NN 240			/* files and directories known */
#define NDS 32			/* directories listed */
#define RELIST 30		/* seconds before a listing is looked at again */

#define T_FILE 1
#define T_DIR 2
#define T_NEW 3			/* allocated, not yet named */

static struct node {
	char rname[48];		/* its name there, without a version */
	char lname[DIRSIZ + 1];	/* and here */
	int parent;
	u8 type, cached, dirty, gone, remote, ds;
	u32 size, mtime;
} nd[NN];

static struct dspec {
	char spec[80];		/* the directory's spec, for its files */
	char res[64];		/* VMS: where it turned out to be, for subdirectories */
	long listed;		/* when, by the monotonic clock */
	u8 vms;			/* [DIR] syntax */
	u8 used;
} ds[NDS];

static int ch = -1;
static char cachedir[24], from[48];
static int aliasino, aliasparent;	/* the old name of a file mv renamed */
static char aliasname[DIRSIZ + 1];

static long mono(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

/* "15-MAY-95 11:00:51" (or a four digit year): seconds since 1970. */
static u32 dapdate(const char *d)
{
	static const char months[] = "JANFEBMARAPRMAYJUNJULAUGSEPOCTNOVDEC";
	static const u16 before[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
	int day = atoi(d), mon = 0, y, h = 0, mi = 0, s = 0, i;
	const char *p = strchr(d, '-'), *q;
	u32 days;
	char m3[4];
	if (!p)
		return 0;
	for (i = 0; i < 3; i++)
		m3[i] = toupper((unsigned char)p[1 + i]);
	m3[3] = 0;
	if ((q = strstr(months, m3)))
		mon = (q - months) / 3;
	if (!(p = strchr(p + 1, '-')))
		return 0;
	y = atoi(p + 1);
	if (y < 100)
		y += y < 70 ? 2000 : 1900;
	if ((q = strchr(p, ' ')))
		sscanf(q + 1, "%d:%d:%d", &h, &mi, &s);
	if (y < 1970)
		return 0;
	days = (u32)(y - 1970) * 365 + (y - 1969) / 4 + before[mon] + day - 1;
	if (mon > 1 && y % 4 == 0)
		days++;
	return days * 86400UL + h * 3600UL + mi * 60UL + s;
}

/* ---- names ---- */

static int isvms(int ino) { return ds[nd[ino].ds].vms; }

/* The spec of a directory, for the names of its files. */
static const char *dirspec(int ino)
{
	static char b[80];
	struct node *n = &nd[ino];
	const char *p;
	int k;
	if (n->ds)
		return ds[n->ds].spec;
	p = dirspec(n->parent);
	if (nd[n->parent].ds && ds[nd[n->parent].ds].res[0])
		p = ds[nd[n->parent].ds].res;	/* SYS$LOGIN: is [SYSMGR] */
	k = strlen(p);
	if (k && (p[k - 1] == ']' || p[k - 1] == '>'))
		sprintf(b, "%.*s.%s%c", k - 1, p, n->rname, p[k - 1]);
	else
		sprintf(b, "%s%s/", p, n->rname);
	return b;
}

/* NODE::spec of a file, for dncopy's functions. */
static char *remote(int ino)
{
	static char b[200];
	sprintf(b, "%s::%s%s", node, dirspec(nd[ino].parent), nd[ino].rname);
	return b;
}

static int sibling(int parent, const char *lname, int but)
{
	int i;
	for (i = 2; i < NN; i++)
		if (i != but && nd[i].type && !nd[i].gone && nd[i].parent == parent &&
		    !strcmp(nd[i].lname, lname))
			return i;
	return 0;
}

/* The local name: lower case if it was all upper, at most 14 characters
 * keeping the extension, and different from its neighbours'. */
static void lname(int ino)
{
	struct node *n = &nd[ino];
	char *b = n->lname, *q;
	int k = 1;
	strcpy(b, localname(n->rname));
	while (sibling(n->parent, b, ino) && k < 99) {
		char t[8];
		int e = (q = strrchr(b, '.')) && q != b ? strlen(q) : 0, keep;
		sprintf(t, "~%d", ++k);
		keep = DIRSIZ - e - strlen(t);
		strcpy(b, localname(n->rname));
		e = (q = strrchr(b, '.')) && q != b ? strlen(q) : 0;
		if ((int)strlen(b) - e < keep)
			keep = strlen(b) - e;
		memmove(b + keep + strlen(t), b + strlen(b) - e, e + 1);
		memcpy(b + keep, t, strlen(t));
	}
}

static int newnode(void)
{
	int i;
	for (i = 2; i < NN; i++)
		if (!nd[i].type) {
			memset(&nd[i], 0, sizeof nd[i]);
			return i;
		}
	for (i = 2; i < NN; i++)	/* full: reuse one deleted */
		if (nd[i].gone && i != aliasino) {
			memset(&nd[i], 0, sizeof nd[i]);
			return i;
		}
	REFUSE(ENFILE);
	return 0;
}

static void cachename(int ino, char *b) { sprintf(b, "%s/%d", cachedir, ino); }

static void uncache(int ino)
{
	char b[40];
	if (nd[ino].cached) {
		cachename(ino, b);
		unlink(b);
		nd[ino].cached = 0;
	}
}

/* ---- listing ---- */

static void entry(int dir, char *fname, int vms)
{
	char *q, *date = fname + strlen(fname) + 1;
	int i, isdir = 0;
	long s = size();
	for (q = fname; *q; q++)	/* a full spec: just the name */
		if (strchr("]>:", *q) && q[1])
			fname = q + 1;
	if ((q = strchr(fname, ';')))
		*q = 0;
	i = strlen(fname);
	if (i && fname[i - 1] == '/') {
		fname[--i] = 0;
		isdir = 1;
	} else if (vms && i > 4 && !strcasecmp(fname + i - 4, ".DIR")) {
		fname[i - 4] = 0;
		isdir = 1;
	}
	if (!fname[0] || !strcmp(fname, ".") || !strcmp(fname, ".."))
		return;
	for (i = 2; i < NN; i++)
		if (nd[i].type && nd[i].parent == dir && !strcmp(nd[i].rname, fname) &&
		    nd[i].gone != 3)
			break;
	if (i < NN && nd[i].gone == 0 && nd[i].remote)
		return;			/* an older version, listed after */
	if (i == NN) {
		i = newnode();
		strncpy(nd[i].rname, fname, sizeof nd[i].rname - 1);
		nd[i].parent = dir;
		nd[i].type = isdir ? T_DIR : T_FILE;
		lname(i);
	}
	nd[i].gone = 0;
	nd[i].remote = 1;
	if (!nd[i].dirty) {
		u32 mt = dapdate(date);
		if (nd[i].cached && (mt != nd[i].mtime || (s >= 0 && (u32)s != nd[i].size)))
			uncache(i);	/* changed there */
		nd[i].mtime = mt;
		if (!nd[i].cached)
			nd[i].size = s >= 0 ? s : 0;
	}
}

/* List a directory now. */
static void list(int dir)
{
	char spec[100], vol[64], dn[96], fname[96 + 20], date[20];
	int t, i, vms, slot = nd[dir].ds;
	const char *p = dirspec(dir);

	if (!slot) {
		for (slot = 1; slot < NDS && ds[slot].used; slot++)
			;
		if (slot == NDS) {	/* full: forget the oldest */
			int old = 1;
			for (i = 2; i < NDS; i++)	/* never the root's */
				if (ds[i].listed < ds[old].listed || old == 1)
					old = i;
			for (i = 1; i < NN; i++)
				if (nd[i].ds == old)
					nd[i].ds = 0;
			slot = old;
		}
		memset(&ds[slot], 0, sizeof ds[slot]);
		strncpy(ds[slot].spec, p, sizeof ds[slot].spec - 1);
		ds[slot].vms = strpbrk(p, "[<:") != 0;
		ds[slot].used = 1;
		nd[dir].ds = slot;
	}
	vms = ds[slot].vms;
	sprintf(spec, "%s::%s%s", node, ds[slot].spec, vms ? "*.*" : "*");
	for (i = 2; i < NN; i++)	/* what is not listed again has gone */
		if (nd[i].type && nd[i].parent == dir && !nd[i].gone && nd[i].remote)
			nd[i].gone = 2;
	open_remote(spec);
	daccess(A_DIR, strstr(spec, "::") + 2, -1, 1 | 2 | 8);
	vol[0] = dn[0] = fname[0] = date[0] = 0;
	for (;;) {
		t = next();
		if (t == T_NAME) {
			getname();
			if (nametype & 1 << N_VOLNAME) {
				if (!vol[0])
					strncpy(vol, name, sizeof vol - 1);
			} else if (nametype & 1 << N_DIRNAME) {
				if (!dn[0])
					strncpy(dn, name, sizeof dn - 1);
			}
			else if (nametype & (1 << N_FILENAME | 1 << N_FILESPEC)) {
				if (fname[0])	/* the one before had no Ack */
					entry(dir, fname, vms);
				strncpy(fname, name, 95);
				fname[95] = 0;
				fname[strlen(fname) + 1] = 0;	/* no date yet */
				memset(&at, 0, sizeof at);
			}
		} else if (t == T_ATTR)
			attributes();
		else if (t == T_DATE) {
			u8 menu[3] = { 0 };
			rp = m.b, re = m.b + m.n;
			rex(menu);
			if (menu[0] & 1 && re - rp >= 18) {		/* created */
				memcpy(date, rp, 18);
				rp += 18;
			}
			if (menu[0] & 2 && re - rp >= 18)		/* revised */
				memcpy(date, rp, 18);
			date[18] = 0;
			/* keep it after the name, for entry() */
			strcpy(fname + strlen(fname) + 1, date);
		} else if (t == T_ACK || t == T_COMPLETE) {
			if (fname[0])
				entry(dir, fname, vms);
			fname[0] = 0;
			if (t == T_COMPLETE)
				break;
		} else if (t == T_STATUS) {
			unsigned s = statuscode();
			if (s >> 12 == 1)
				continue;
			if ((s & 07777) == 062 || (s & 07777) == 0307)
				break;		/* empty */
			fail();
		}
	}
	/* VMS says where it looked (the first place, for a search list):
	 * subdirectories are named from that. */
	if (strpbrk(dn, "[<")) {
		snprintf(ds[slot].res, sizeof ds[slot].res, "%s%s", vol, dn);
		ds[slot].vms = 1;
	}
	for (i = 2; i < NN; i++)
		if (nd[i].gone == 2) {
			nd[i].gone = 1;
			uncache(i);
		}
	ds[slot].listed = mono();
}

static void fresh(int dir, int stale)
{
	int s = nd[dir].ds;
	if (!s || mono() - ds[s].listed >= stale)
		list(dir);
}

/* ---- files ---- */

static void fetch(int ino)
{
	char b[40];
	struct stat st;
	if (nd[ino].cached)
		return;
	cachename(ino, b);
	if (!nd[ino].remote)		/* new here: nothing there yet */
		close(open(b, O_WRONLY | O_CREAT | O_TRUNC, 0600));
	else if (!get(remote(ino), b, 0))
		REFUSE(ENOENT);
	nd[ino].cached = 1;
	if (stat(b, &st) == 0)
		nd[ino].size = st.st_size;
}

static void release(int ino)
{
	char b[40];
	if (nd[ino].type != T_FILE || !nd[ino].dirty || !nd[ino].cached)
		return;
	cachename(ino, b);
	put(b, remote(ino), 0);
	nd[ino].dirty = 0;
	nd[ino].remote = 1;
	nd[ino].mtime = time(0);
}

static int valid(int ino)
{
	return ino >= 1 && ino < NN && nd[ino].type && !nd[ino].gone;
}

/* ---- requests ---- */

static u8 buf[sizeof(struct rfsmsg) + RFSMAX];
static u8 rep[sizeof(struct rfsmsg) + RFSMAX];

/* Answer q into r, with data after it; the length of the data. */
static int handle(struct rfsmsg *q, u8 *data, struct rfsmsg *r, u8 *rd)
{
	struct node *n;
	char nm[DIRSIZ + 1], b[40];
	int i, f, k;

	memcpy(nm, q->name, DIRSIZ);
	nm[DIRSIZ] = 0;
	if (q->op != RFS_ALLOC && !valid(q->ino))
		REFUSE(ENOENT);
	n = &nd[q->ino];
	switch (q->op) {
	case RFS_GETATTR:
		if (n->type == T_DIR) {
			r->mode = S_IFDIR | 0777;
			r->nlink = 2;
		} else {
			r->mode = S_IFREG | 0666;
			r->nlink = 1;
		}
		r->size = n->size;
		r->mtime = n->mtime;
		return 0;
	case RFS_SETATTR:
		if (n->type != T_DIR && q->size == 0 && (n->size || !n->cached)) {
			cachename(q->ino, b);
			close(open(b, O_WRONLY | O_CREAT | O_TRUNC, 0600));
			n->cached = 1;
			n->dirty = 1;
			n->size = 0;
		}
		return 0;
	case RFS_LOOKUP:
		if (n->type != T_DIR)
			REFUSE(ENOTDIR);
		if (!strcmp(nm, ".") || !strcmp(nm, "..")) {
			r->ino = nm[1] && q->ino != RFS_ROOT ? n->parent : (int)q->ino;
			return 0;
		}
		fresh(q->ino, RELIST);
		if (!(i = sibling(q->ino, nm, 0)) && mono() - ds[n->ds].listed >= 3) {
			list(q->ino);	/* made there since? */
			i = sibling(q->ino, nm, 0);
		}
		if (!i && aliasino && aliasparent == (int)q->ino && !strcmp(aliasname, nm))
			i = aliasino;
		if (!i)
			REFUSE(ENOENT);
		r->ino = i;
		return 0;
	case RFS_READ:
		if (n->type == T_DIR) {		/* ., .., then each file */
			struct dirent de;
			u32 at = 0;
			fresh(q->ino, RELIST);
			k = 0;
			for (i = 0; i < NN && k + (int)sizeof de <= (int)q->n; i++) {
				int e = i < 2 ? (i && n->parent ? n->parent : (int)q->ino) : i;
				if (i >= 2 && !(nd[i].type && nd[i].type != T_NEW && !nd[i].gone &&
				    nd[i].parent == (int)q->ino && i != (int)q->ino))
					continue;
				if (at >= q->off) {
					memset(&de, 0, sizeof de);
					de.d_ino = e;
					strncpy(de.d_name, i < 2 ? (i ? ".." : ".") : nd[i].lname, DIRSIZ);
					memcpy(rd + k, &de, sizeof de);
					k += sizeof de;
				}
				at += sizeof de;
			}
			r->n = k;
			r->size = at;
			return k;
		}
		fetch(q->ino);
		cachename(q->ino, b);
		k = 0;
		if ((f = open(b, O_RDONLY)) >= 0) {
			if (lseek(f, q->off, 0) >= 0 && (k = read(f, rd, q->n)) < 0)
				k = 0;
			close(f);
		}
		r->n = k;
		r->size = n->size;
		return k;
	case RFS_WRITE:
		if (n->type == T_DIR)
			REFUSE(EISDIR);
		fetch(q->ino);
		cachename(q->ino, b);
		k = 0;
		if ((f = open(b, O_WRONLY)) >= 0) {
			if (lseek(f, q->off, 0) >= 0 && (k = write(f, data, q->n)) < 0)
				k = 0;
			close(f);
		}
		if (k <= 0 && q->n)
			REFUSE(ENOSPC);
		n->dirty = 1;
		if (q->off + k > n->size)
			n->size = q->off + k;
		r->n = k;
		r->size = n->size;
		return 0;
	case RFS_ALLOC:
		i = newnode();
		nd[i].type = T_NEW;
		r->ino = i;
		return 0;
	case RFS_LINK:
		if (n->type != T_DIR || !valid(q->off))
			REFUSE(ENOENT);
		i = q->off;
		if (nd[i].type == T_NEW) {
			if ((q->mode & S_IFMT) == S_IFDIR) {
				nd[i].type = 0;
				REFUSE(EPERM);	/* DAP makes no directories */
			}
			nd[i].type = T_FILE;
			nd[i].parent = q->ino;
			strcpy(nd[i].lname, nm);
			strcpy(nd[i].rname, nm);
			nd[i].dirty = 1;
			nd[i].mtime = time(0);
			uncache(i);
			fetch(i);
			return 0;
		}
		if (nd[i].type != T_FILE)
			REFUSE(EPERM);
		{				/* mv: rename there */
			char old[200], to[120];
			u8 bit[1] = { N_FILESPEC };
			strcpy(old, remote(i));
			sprintf(to, "%s%s", dirspec(q->ino), nm);
			if (nd[i].remote) {
				open_remote(old);
				daccess(A_RENAME, strstr(old, "::") + 2, -1, 0);
				begin(T_NAME);
				ex(bit, 1);
				image(to, strlen(to));
				sendmsg1();
				expect_complete("RENAME");
			}
			aliasino = i;
			aliasparent = nd[i].parent;
			strcpy(aliasname, nd[i].lname);
			nd[i].parent = q->ino;
			strcpy(nd[i].lname, nm);
			strcpy(nd[i].rname, nm);
		}
		return 0;
	case RFS_UNLINK:
		if (aliasino && aliasparent == (int)q->ino && !strcmp(aliasname, nm)) {
			aliasino = 0;		/* mv's second half: done already */
			return 0;
		}
		if (!(i = sibling(q->ino, nm, 0)))
			REFUSE(ENOENT);
		if (nd[i].type == T_DIR)
			REFUSE(EPERM);
		if (nd[i].remote) {
			char sp[210];
			sprintf(sp, "%s%s", remote(i), isvms(q->ino) ? ";0" : "");
			open_remote(sp);
			daccess(A_ERASE, strstr(sp, "::") + 2, -1, 0);
			expect_complete("DELETE");
		}
		uncache(i);
		nd[i].gone = 1;
		nd[i].dirty = 0;
		return 0;
	case RFS_RELEASE:
		release(q->ino);
		return 0;
	}
	REFUSE(EINVAL);
	return 0;
}

static void serve(void)
{
	struct rfsmsg *q = (struct rfsmsg *)buf, *r = (struct rfsmsg *)rep;
	int n, k, tries;
	for (;;) {
		if ((n = read(ch, buf, sizeof buf)) <= 0)
			return;		/* unmounted */
		if (trace)
			fprintf(stderr, "request %d on %d, %.14s\n", q->op, q->ino, q->name);
		tries = 0;
again:
		*r = *q;
		r->err = r->n = 0;
		linklost = dapbroken = 0;
		if (setjmp(failed)) {
			int i;
			for (i = 3; i < 20; i++)	/* what the failure left open */
				if (i != ch && (i != fd || dapbroken))
					close(i);
			if (dapbroken) {	/* the link is out of step: a new one */
				fd = -1;
				rlen = rpos = 0;
			}
			if (linklost && !tries++)
				goto again;		/* the link had gone: a new one */
			r->err = failerr;
			r->n = 0;
			k = 0;
			if (trace)
				fprintf(stderr, "request %d on %d: error %d\n", q->op, q->ino, failerr);
		} else
			k = handle(q, buf + sizeof *q, r, rep + sizeof *r);
		write(ch, rep, sizeof *r + k);
	}
}

int main(int argc, char **argv)
{
	char *c;
	static int i = 1;
	int n;

	me = "dnmount";
	for (; i < argc && argv[i][0] == '-'; i++)
		if (!strcmp(argv[i], "-t"))
			trace = 1;
		else
			break;
	if (argc - i != 2 || !(c = strstr(argv[i], "::"))) {
		fprintf(stderr, "usage: mount [-t] 'NODE::dir' /dir\n"
			"Access control: 'NODE\"user password\"::dir'\n");
		return 2;
	}
	if (argv[i + 1][0] != '/') {
		fprintf(stderr, "dnmount: %s: give the directory's full path\n", argv[i + 1]);
		return 2;
	}
	n = c - argv[i];
	if (n >= (int)sizeof node) {
		fprintf(stderr, "dnmount: %s: node too long\n", argv[i]);
		return 1;
	}
	memcpy(node, argv[i], n);
	node[n] = 0;
	/* the root: its spec as given */
	nd[RFS_ROOT].type = T_DIR;
	nd[RFS_ROOT].ds = 1;
	strncpy(ds[1].spec, c + 2, sizeof ds[1].spec - 1);
	ds[1].vms = strpbrk(c + 2, "[<:") != 0;
	ds[1].used = 1;
	sprintf(cachedir, "/tmp/.dnm%d", getpid());
	if (mkdir(cachedir, 0700) < 0) {
		perror(cachedir);
		return 1;
	}
	if (setjmp(failed)) {		/* the first listing failed */
		if (!trace)
			fprintf(stderr, "dnmount: %s: %s\n", argv[i], strerror(failerr));
		rmdir(cachedir);
		return 1;
	}
	list(RFS_ROOT);
	snprintf(from, sizeof from, "%s::%s", nodename(), c + 2);
	if ((ch = rfsmount(argv[i + 1], from)) < 0) {
		fprintf(stderr, "dnmount: %s: %s\n", argv[i + 1], strerror(errno));
		rmdir(cachedir);
		return 1;
	}
	if ((n = fork()) < 0) {
		perror("dnmount: fork");
		return 1;
	}
	if (n)
		return 0;		/* the mount stays; the child serves it */
	setpgrp();
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	chdir("/");
	quiet = !trace;
	if (trace) {			/* a daemon's trace goes to a file */
		int t = open("/tmp/dnmount.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (t >= 0) {
			dup2(t, 2);
			close(t);
		}
		fprintf(stderr, "serving %s on %s\n", from, argv[i + 1]);
	}
	serve();
	for (i = 2; i < NN; i++)
		uncache(i);
	rmdir(cachedir);
	return 0;
}
