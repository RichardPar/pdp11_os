/* The BBS's files: locks, records, settings, users, messages, nodes. */
#include "bbs.h"
#include <poll.h>

struct cfg cfg;

/* ---- locks ----
 * lock/NAME is a link to lock/pPID, which holds the pid, so it appears with
 * its contents.  The system has no flock().  A lock is held only for a few
 * file operations, never while waiting for a person.  One whose owner is no
 * longer a program of ours, or that is minutes old, is broken. */

static char mine[24];

int alive(u16 pid)
{
	struct pinfo p;
	int i;
	if (!pid)
		return 0;
	for (i = 0; getproc(i, &p) == 0; i++)
		if (p.pid == pid && p.state != P_FREE && p.state != P_ZOMBIE)
			return !strncmp(p.comm, "bbs", 3);
	return 0;
}

static unsigned owner(const char *path)
{
	char b[8];
	int fd = open(path, O_RDONLY), n;
	if (fd < 0)
		return 0;
	n = read(fd, b, sizeof b - 1);
	close(fd);
	b[n > 0 ? n : 0] = 0;
	return (unsigned)atol(b);
}

static int stale(const char *path)
{
	struct stat st;
	unsigned pid = owner(path);
	if (stat(path, &st) < 0)
		return 0;
	return !pid || pid == (unsigned)getpid() || !alive(pid) ||
		(time(0) - (long)st.st_mtime > 600 && (long)st.st_mtime > 0);
}

static void unmine(void) { if (mine[0]) unlink(mine); }

int lock(const char *name)
{
	char path[32];
	int fd, i;

	if (!mine[0]) {
		sprintf(mine, BBSDIR "/lock/p%u", (unsigned)getpid());
		atexit(unmine);
	}
	sprintf(path, BBSDIR "/lock/%s", name);
	/* made new each time: its date is the lock's */
	unlink(mine);
	if ((fd = open(mine, O_WRONLY | O_CREAT | O_EXCL, 0600)) < 0)
		return 0;
	fdprintf(fd, "%u", (unsigned)getpid());
	close(fd);
	for (i = 0; i < 1200; i++) {
		if (link(mine, path) == 0)
			return 1;
		if (errno != EEXIST)
			return 0;
		if (i % 10 == 5 && stale(path)) {
			/* one at a time, and look again: it may have been broken */
			if (link(mine, BBSDIR "/lock/break") == 0) {
				if (stale(path))
					unlink(path);
				unlink(BBSDIR "/lock/break");
			} else if (stale(BBSDIR "/lock/break"))
				unlink(BBSDIR "/lock/break");
		}
		usleep(50000L);
	}
	return 0;
}

void unlock(const char *name)
{
	char path[32];
	sprintf(path, BBSDIR "/lock/%s", name);
	unlink(path);
}

/* ---- records ---- */

int rget(const char *file, unsigned n, void *rec, unsigned size)
{
	int fd = open(file, O_RDONLY), ok;
	if (fd < 0)
		return 0;
	ok = lseek(fd, (long)n * size, SEEK_SET) >= 0 && read(fd, rec, size) == (int)size;
	close(fd);
	return ok;
}

int rput(const char *file, unsigned n, const void *rec, unsigned size)
{
	int fd = open(file, O_WRONLY | O_CREAT, 0600), ok;
	if (fd < 0)
		return 0;
	ok = lseek(fd, (long)n * size, SEEK_SET) >= 0 && write(fd, rec, size) == (int)size;
	close(fd);
	return ok;
}

/* Put the new file in the place of the old; undone() finishes it after a crash. */
static int replace(const char *new, const char *path)
{
	unlink(path);
	if (link(new, path) < 0)
		return 0;
	unlink(new);
	return 1;
}
static void undone(const char *new, const char *path)
{
	if (access(path, F_OK) < 0 && access(new, F_OK) == 0)
		link(new, path), unlink(new);
}

/* ---- settings ---- */

static const struct { const char *key; void *v; char type; } keys[] = {
	{"name", cfg.name, sizeof cfg.name}, {"sysop", cfg.sysop, sizeof cfg.sysop},
	{"newusers", &cfg.newusers, 0}, {"newlevel", &cfg.newlevel, 0},
	{"minutes", &cfg.mins, 0}, {"idle", &cfg.idle, 0}, {"maxfail", &cfg.maxfail, 0},
	{"minfree", &cfg.minfree, 1}, {"maxupload", &cfg.maxup, 1},
};
#define NKEY ((int)(sizeof keys / sizeof keys[0]))

static void fmigrate(void);

void cfgload(void)
{
	char b[80], *p;
	int fd, i;
	fmigrate();
	strcpy(cfg.name, "TeleHog 2");
	strcpy(cfg.sysop, "Sysop");
	cfg.newusers = 1, cfg.newlevel = 10, cfg.mins = 60, cfg.idle = 5, cfg.maxfail = 5;
	cfg.minfree = 500, cfg.maxup = 0;
	if ((fd = open("config", O_RDONLY)) < 0 && (fd = open("config.new", O_RDONLY)) < 0)
		return;
	while (fdgetline(fd, b, sizeof b) >= 0) {
		if (b[0] == '#' || !(p = strchr(b, ' ')))
			continue;
		*p++ = 0;
		for (i = 0; i < NKEY; i++)
			if (!strcmp(b, keys[i].key)) {
				if (keys[i].type == 0)
					*(int *)keys[i].v = atoi(p);
				else if (keys[i].type == 1)
					*(long *)keys[i].v = atol(p);
				else {
					strncpy(keys[i].v, p, keys[i].type - 1);
					((char *)keys[i].v)[keys[i].type - 1] = 0;
				}
			}
	}
	close(fd);
}

int cfgsave(void)
{
	char b[80];
	int fd, i, ok = 1;
	if (!lock("config"))
		return 0;
	if ((fd = open("config.new", O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0)
		ok = 0;
	for (i = 0; ok && i < NKEY; i++) {
		if (keys[i].type == 0)
			sprintf(b, "%s %d", keys[i].key, *(int *)keys[i].v);
		else if (keys[i].type == 1)
			sprintf(b, "%s %ld", keys[i].key, *(long *)keys[i].v);
		else
			sprintf(b, "%s %s", keys[i].key, (char *)keys[i].v);
		ok = putline(fd, b) >= 0;
	}
	if (fd >= 0)
		close(fd);
	ok = ok && replace("config.new", "config");
	unlock("config");
	return ok;
}

/* ---- the log ---- */

void logmsg(const char *fmt, ...)
{
	char b[160];
	struct tm *t;
	time_t now = time(0);
	va_list a;
	int n, fd;
	t = gmtime(&now);
	n = strftime(b, sizeof b, "%Y-%m-%d %H:%M ", t);
	va_start(a, fmt);
	n += vsnprintf(b + n, sizeof b - n - 1, fmt, a);
	va_end(a);
	if (n > (int)sizeof b - 2)
		n = sizeof b - 2;
	b[n++] = '\n';
	if ((fd = open("log", O_WRONLY | O_APPEND | O_CREAT, 0600)) >= 0) {
		write(fd, b, n);	/* one write: lines do not mix */
		close(fd);
	}
}

void clean(char *s)
{
	char *d = s, *p = s;
	while (*p == ' ')
		p++;
	for (; *p; p++)
		if (*p >= ' ' && *p <= '~')
			*d++ = *p;
	while (d > s && d[-1] == ' ')
		d--;
	*d = 0;
}

/* ---- users ---- */

u16 today(void) { return (u16)(time(0) / 86400L); }

int finduser(const char *name, struct user *u)
{
	int fd = open("users.dat", O_RDONLY), i;
	if (fd < 0)
		return -1;
	for (i = 0; read(fd, u, sizeof *u) == sizeof *u; i++)
		if (u->flags & U_USED && !strcasecmp(u->name, name)) {
			close(fd);
			return i;
		}
	close(fd);
	return -1;
}

int shut(const struct user *u) { return cfg.maxfail > 0 && u->fails >= cfg.maxfail; }

int adduser(struct user *u)
{
	static struct user x;
	int i, a;
	if (!lock("users"))
		return -1;
	if (finduser(u->name, &x) >= 0) {
		unlock("users");
		return -1;
	}
	for (i = 0; rget("users.dat", i, &x, sizeof x) && x.flags & U_USED; i++)
		;
	u->flags |= U_USED;
	u->first = time(0);
	for (a = 0; a < MAXAREA; a++)	/* old messages are not new, but for the last few */
		u->read[a] = a && mlast(a) > 10 ? mlast(a) - 10 : 0;
	if (!rput("users.dat", i, u, sizeof *u))
		i = -1;
	unlock("users");
	return i;
}

void setpass(struct user *u, const char *pw)
{
	u8 r[8];
	int fd, i;
	u32 x = (u32)time(0) * 69069UL + (unsigned)getpid();
	for (i = 0; i < 8; i++)
		r[i] = (x = x * 69069UL + 1) >> 24;
	if ((fd = open("/dev/urandom", O_RDONLY)) >= 0) {
		read(fd, r, sizeof r);
		close(fd);
	}
	for (i = 0; i < 8; i++)
		u->salt[i] = "0123456789abcdefghijklmnopqrstuv"[r[i] & 31];
	u->salt[8] = 0;
	pwhash(u->hash, u->salt, pw);
}

int chkpass(const struct user *u, const char *pw)
{
	char h[66];
	int i, d = 0;
	pwhash(h, u->salt, pw);
	for (i = 0; i < 64; i++)
		d |= h[i] ^ u->hash[i];
	return !d;
}

/* Remove a user and their mail: the name may be somebody else's one day. */
void deluser(int n)
{
	static struct user u;
	struct msg m;
	u32 num = 0;
	if (!rget("users.dat", n, &u, sizeof u))
		return;
	while (mget(0, num, 1, &m, u.name)) {
		mflag(0, m.num, M_DEL);
		num = m.num;
	}
	if (!lock("users"))
		return;
	memset(&u, 0, sizeof u);
	rput("users.dat", n, &u, sizeof u);
	unlock("users");
}

/* ---- messages ---- */

int canread(const struct area *a, int area, const struct user *u)
{
	return a->used && (!area || u->level >= a->rd);
}

static char *mpath(int area, const char *ext)
{
	static char p[20];
	sprintf(p, "msg/%02d.%s", area, ext);
	return p;
}
static char *tpath(int area, unsigned gen)
{
	char e[4];
	sprintf(e, "t%u", gen % 10);
	return mpath(area, e);
}
static char *mlock(int area)
{
	static char b[8];
	sprintf(b, "m%02d", area);
	return b;
}

static int idxopen(int area, int mode)
{
	char new[20], path[20];
	strcpy(new, mpath(area, "new"));
	strcpy(path, mpath(area, "idx"));
	undone(new, path);
	return open(path, mode, 0600);
}

/* May who (0: the sysop) see this one? */
static int sees(int area, const struct msg *m, const char *who)
{
	if (m->flags & M_DEL)
		return 0;
	return area || !who || !strcasecmp(m->to, who) || !strcasecmp(m->from, who);
}

/* The next message after num (dir 1), before it (-1), or itself (0). */
int mget(int area, u32 num, int dir, struct msg *m, const char *who)
{
	long n, lo, hi, mid;
	int fd, ok = 0;

	if (!lock(mlock(area)))
		return 0;
	if ((fd = idxopen(area, O_RDONLY)) >= 0) {
		n = lseek(fd, 0L, SEEK_END) / (long)sizeof *m;	/* records 1 to n - 1 */
		for (lo = 1, hi = n; lo < hi;) {	/* the first not below num */
			mid = (lo + hi) / 2;
			lseek(fd, mid * sizeof *m, SEEK_SET);
			if (read(fd, m, sizeof *m) != sizeof *m)
				break;
			if (m->num < num)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (dir < 0)
			lo--;
		for (; lo >= 1 && lo < n; lo += dir < 0 ? -1 : 1) {
			lseek(fd, lo * sizeof *m, SEEK_SET);
			if (read(fd, m, sizeof *m) != sizeof *m)
				break;
			if (dir > 0 && m->num == num)
				continue;
			if (!dir && m->num != num)
				break;
			if (sees(area, m, who)) {
				ok = 1;
				break;
			}
			if (!dir)
				break;
		}
		close(fd);
	}
	unlock(mlock(area));
	return ok;
}

/* Its text, into buf of MAXTEXT + 1: the length.  Found again by number, as
 * a purge may have moved it. */
int mtext(int area, const struct msg *m, char *buf)
{
	struct mhead h;
	struct msg x;
	int fd, n = 0;

	buf[0] = 0;
	if (!mget(area, m->num, 0, &x, 0) || !lock(mlock(area)))
		return 0;
	if ((fd = idxopen(area, O_RDONLY)) >= 0) {
		if (read(fd, &h, sizeof h) == sizeof h) {
			close(fd);
			if ((fd = open(tpath(area, h.gen), O_RDONLY)) >= 0) {
				lseek(fd, x.off, SEEK_SET);
				if ((n = read(fd, buf, x.len > MAXTEXT ? MAXTEXT : x.len)) < 0)
					n = 0;
			}
		}
		if (fd >= 0)
			close(fd);
	}
	unlock(mlock(area));
	buf[n] = 0;
	return n;
}

int mpost(int area, struct msg *m, const char *text, int len)
{
	struct mhead h;
	int fd, t = -1, ok = 0;
	long at;

	if (!lock(mlock(area)))
		return 0;
	if ((fd = idxopen(area, O_RDWR | O_CREAT)) >= 0) {
		if (read(fd, &h, sizeof h) != sizeof h) {
			memset(&h, 0, sizeof h);
			h.next = 1;
		}
		if ((t = open(tpath(area, h.gen), O_WRONLY | O_CREAT, 0600)) >= 0) {
			m->off = lseek(t, 0L, SEEK_END);
			m->len = len;
			m->num = h.next;
			m->date = time(0);
			ok = write(t, text, len) == len;
			close(t);
		}
		if (ok) {
			/* the number is used up first, then the message appears */
			h.next++;
			lseek(fd, 0L, SEEK_SET);
			ok = write(fd, &h, sizeof h) == sizeof h;
			at = lseek(fd, 0L, SEEK_END) / (long)sizeof *m;
			lseek(fd, at * sizeof *m, SEEK_SET);
			ok = ok && write(fd, m, sizeof *m) == sizeof *m;
		}
		close(fd);
	}
	unlock(mlock(area));
	return ok;
}

int mflag(int area, u32 num, int flag)
{
	struct msg m;
	int fd, ok = 0;
	long lo, hi, mid;
	if (!lock(mlock(area)))
		return 0;
	if ((fd = idxopen(area, O_RDWR)) >= 0) {
		for (lo = 1, hi = lseek(fd, 0L, SEEK_END) / (long)sizeof m; lo < hi;) {
			mid = (lo + hi) / 2;
			lseek(fd, mid * sizeof m, SEEK_SET);
			if (read(fd, &m, sizeof m) != sizeof m)
				break;
			if (m.num == num) {
				m.flags |= flag;
				lseek(fd, mid * sizeof m, SEEK_SET);
				ok = write(fd, &m, sizeof m) == sizeof m;
				break;
			}
			if (m.num < num)
				lo = mid + 1;
			else
				hi = mid;
		}
		close(fd);
	}
	unlock(mlock(area));
	return ok;
}

u32 mlast(int area)
{
	struct mhead h;
	return rget(mpath(area, "idx"), 0, &h, sizeof h) && h.next ? h.next - 1 : 0;
}

/* Write the area anew without what was deleted, and without the oldest
 * beyond keep (0: keep all).  Numbers stay as they are. */
int mpurge(int area, unsigned keep)
{
	static char buf[512];
	struct mhead h;
	struct msg m;
	int in, outf = -1, ti = -1, to = -1, ok = 1, went = 0;
	unsigned live = 0, left, n, gen;
	u32 off = 0;
	char new[20], path[20];

	if (!lock(mlock(area)))
		return -1;
	strcpy(path, mpath(area, "idx"));
	strcpy(new, mpath(area, "new"));
	if ((in = idxopen(area, O_RDONLY)) < 0) {
		unlock(mlock(area));
		return 0;
	}
	if (read(in, &h, sizeof h) != sizeof h)
		goto done;
	while (read(in, &m, sizeof m) == sizeof m)
		if (m.flags & M_DEL)
			went++;
		else
			live++;
	if (!went && (!keep || live <= keep))
		goto done;
	went = 0;
	gen = h.gen;
	h.gen = (h.gen + 1) % 10;
	ti = open(tpath(area, gen), O_RDONLY);
	to = open(tpath(area, h.gen), O_WRONLY | O_CREAT | O_TRUNC, 0600);
	outf = open(new, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	ok = ti >= 0 && to >= 0 && outf >= 0 && write(outf, &h, sizeof h) == sizeof h;
	lseek(in, (long)sizeof h, SEEK_SET);
	while (ok && read(in, &m, sizeof m) == sizeof m) {
		if (m.flags & M_DEL || (keep && live > keep)) {
			if (!(m.flags & M_DEL))
				live--;
			went++;
			continue;
		}
		lseek(ti, m.off, SEEK_SET);
		for (left = m.len; ok && left; left -= n) {
			n = left < sizeof buf ? left : sizeof buf;
			ok = read(ti, buf, n) == (int)n && write(to, buf, n) == (int)n;
		}
		m.off = off;
		off += m.len;
		ok = ok && write(outf, &m, sizeof m) == sizeof m;
	}
	if (outf >= 0)
		close(outf);
	if (ok) {
		ok = replace(new, path);	/* it names the new text */
		unlink(tpath(area, gen));
	} else {
		unlink(new);
		unlink(tpath(area, h.gen));
	}
	if (ti >= 0)
		close(ti);
	if (to >= 0)
		close(to);
done:
	close(in);
	unlock(mlock(area));
	return ok ? went : -1;
}

/* An area is gone: its messages too. */
void mdrop(int area)
{
	struct mhead h;
	if (!lock(mlock(area)))
		return;
	if (rget(mpath(area, "idx"), 0, &h, sizeof h)) {
		unlink(tpath(area, h.gen));
		unlink(mpath(area, "idx"));
	}
	unlock(mlock(area));
}

/* ---- nodes ---- */

int nodeget(int n, struct node *d)
{
	return rget("nodes.dat", n, d, sizeof *d) && d->pid && alive(d->pid);
}

int nodeflag(int n, int flag)
{
	struct node d;
	int ok;
	if (!lock("nodes"))
		return 0;
	if ((ok = nodeget(n, &d))) {
		d.flags |= flag;
		ok = rput("nodes.dat", n, &d, sizeof d);
	}
	unlock("nodes");
	return ok;
}

int nodepage(int n, const char *from, const char *text)
{
	char b[160], path[16];
	int fd, len, ok = 0;
	sprintf(path, "node/%02d.msg", n);
	len = snprintf(b, sizeof b, "%s: %s\n", from, text);
	if (len >= (int)sizeof b)
		len = sizeof b - 1;
	if (!lock("page"))
		return 0;
	if ((fd = open(path, O_WRONLY | O_APPEND | O_CREAT, 0600)) >= 0) {
		ok = write(fd, b, len) == len;
		close(fd);
	}
	unlock("page");
	return ok && nodeflag(n, N_PAGE);
}

/* ---- files ---- */

int fileok(const char *s)
{
	int n;
	if (*s == '.' || *s == '-')
		return 0;
	for (n = 0; s[n]; n++)
		if (!((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= 'A' && s[n] <= 'Z') ||
		      (s[n] >= '0' && s[n] <= '9') || strchr("._-+#~=,@()", s[n])))
			return 0;
	return n >= 1 && n < FNAME;
}

/* Does the disk dir is on keep names of more than 14 characters?  The system's
 * own does not: it cuts them, so two names that differ later are one file.  A
 * file is made there and asked for by another name that agrees to 14. */
int longnames(const char *dir)
{
	char a[PATHSZ], b[PATHSZ];
	int fd, ok;
	snprintf(a, sizeof a, "%s/.longname-test-0", dir);
	snprintf(b, sizeof b, "%s/.longname-test-1", dir);
	if ((fd = open(a, O_WRONLY | O_CREAT | O_EXCL, 0600)) < 0)
		return 0;
	close(fd);
	ok = access(b, F_OK) < 0;
	unlink(a);
	return ok;
}

int copy(const char *from, const char *to)
{
	int a = open(from, O_RDONLY), b, ok;
	if (a < 0)
		return 0;
	if ((b = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0) {
		close(a);
		return 0;
	}
	ok = copyfd(a, b) >= 0;
	close(a);
	close(b);
	return ok;
}

/* Uploads wait for the sysop out of reach, in hold/NN for area NN. */
char *holdpath(int area, const char *name)
{
	static char p[32];
	u32 h = 2166136261UL;
	if (strlen(name) > DIRSIZ) {	/* this disk keeps 14: a long name waits under a short one */
		for (; *name; name++)
			h = (h ^ (u8)*name) * 16777619UL;
		sprintf(p, "hold/%02d/h%08lx", area, h);
		return p;
	}
	sprintf(p, "hold/%02d%s%.14s", area, *name ? "/" : "", name);
	return p;
}

const char *release(int area, const char *dir, const char *name)
{
	char to[PATHSZ], *from = holdpath(area, name);
	if (access(from, R_OK) < 0)
		return "it is not in the holding directory";
	sprintf(to, "%s/%s", dir, name);
	if (access(to, F_OK) == 0)
		return "the area's directory has one of that name";
	if (link(from, to) < 0 && !copy(from, to)) {	/* a copy, to another disk */
		unlink(to);
		return "it cannot be written to the area's directory";
	}
	unlink(from);
	return 0;
}

int special(const char *s)
{
	return !strcasecmp(s, "FILE_ID.DIZ") || !strcasecmp(s, "FILEID.DIZ") || !strcasecmp(s, "FILES.BBS");
}

int infile(char *path, const char *dir, const char *name)
{
	char *p;
	sprintf(path, "%s/%s", dir, name);
	if (access(path, R_OK) == 0)
		return 1;
	for (p = strrchr(path, '/'); *p; p++)
		if (*p >= 'A' && *p <= 'Z')
			*p += 'a' - 'A';
	return access(path, R_OK) == 0;
}

/* What is not ASCII stays: such files are in the PC's characters. */
void plain(char *s, int max)
{
	char *d = s;
	int w = 0;
	for (; *s; s++) {
		if (*s == 033 && s[1] == '[') {
			for (s += 2; *s && (u8)*s < '@'; s++)
				;
			if (!*s)
				break;
			continue;
		}
		if (*s == '\t')
			*s = ' ';
		if ((u8)*s >= ' ' && *s != 127 && w < max)
			d[w++] = *s;
	}
	while (w && d[w - 1] == ' ')
		w--;
	d[w] = 0;
}

char *aboutdat(int area)
{
	static char p[16];
	sprintf(p, "files/%02d.ab", area);
	return p;
}
char *fdat(int area)
{
	static char p[16];
	sprintf(p, "files/%02d.fl", area);
	return p;
}

/* Before names could be 63 characters, an area's files were in files/NN.dat, 96 bytes
 * each, and what FILES.BBS said at more length in files/NN.txt, 256: they are made
 * over, once, into NN.fl and NN.ab, and then a mark is left. */
static void fmigrate(void)
{
	struct { char name[16], by[NAMESZ], desc[44]; u32 size, date; u16 downs; u8 flags, pad; } o;
	struct { char name[16], text[ABOUTSZ]; } oa;
	struct fent f;
	struct about a;
	char old[16];
	int area, i, fd;

	if (access("files/v2", F_OK) == 0 || access("files", F_OK) < 0 || !lock("files"))
		return;
	if (access("files/v2", F_OK) < 0) {
		for (area = 0; area < MAXFAREA; area++) {
			sprintf(old, "files/%02d.dat", area);
			for (i = 0; rget(old, i, &o, sizeof o); i++) {
				memset(&f, 0, sizeof f);
				memcpy(f.name, o.name, sizeof o.name);
				memcpy(f.by, o.by, sizeof f.by);
				memcpy(f.desc, o.desc, sizeof f.desc);
				f.size = o.size, f.date = o.date, f.downs = o.downs, f.flags = o.flags;
				if (!rput(fdat(area), i, &f, sizeof f))
					goto out;
			}
			if (i)
				unlink(old);
			sprintf(old, "files/%02d.txt", area);
			for (i = 0; rget(old, i, &oa, sizeof oa); i++) {
				memset(&a, 0, sizeof a);
				memcpy(a.name, oa.name, sizeof oa.name);
				memcpy(a.text, oa.text, ABOUTSZ);
				if (!rput(aboutdat(area), i, &a, sizeof a))
					goto out;
			}
			if (i)
				unlink(old);
		}
		if ((fd = open("files/v2", O_WRONLY | O_CREAT, 0600)) >= 0)
			close(fd);
	}
out:
	unlock("files");
}
int aboutget(int area, int n, const struct fent *f, char *text)
{
	struct about a;
	if (!rget(aboutdat(area), n, &a, sizeof a) || strncmp(a.name, f->name, sizeof a.name) || !a.text[0])
		return 0;
	memcpy(text, a.text, ABOUTSZ);
	return 1;
}
void aboutput(int area, int n, const struct fent *f, const char *text)
{
	struct about a;
	if (!*text && !aboutget(area, n, f, a.text))
		return;
	memset(&a, 0, sizeof a);
	strcpy(a.name, f->name);
	strncpy(a.text, text, ABOUTSZ - 1);
	rput(aboutdat(area), n, &a, sizeof a);
}

int fadd(int area, struct fent *f)
{
	char path[16];
	struct fent x;
	int i;
	strcpy(path, fdat(area));
	if (!lock("files"))
		return -1;
	for (i = 0; rget(path, i, &x, sizeof x) && x.flags & F_USED; i++)
		;
	if (!rput(path, i, f, sizeof *f))
		i = -1;
	unlock("files");
	return i;
}

/* Count an area's files again, for the menu. */
void fcount(int area)
{
	char path[16];
	struct farea a;
	struct fent f;
	unsigned i, n = 0, w = 0;
	strcpy(path, fdat(area));
	if (!lock("files"))
		return;
	for (i = 0; rget(path, i, &f, sizeof f); i++)
	{
		n += (f.flags & (F_USED | F_NEW)) == F_USED;
		w += (f.flags & (F_USED | F_NEW)) == (F_USED | F_NEW);
	}
	if (rget("fareas.dat", area, &a, sizeof a)) {
		a.nfiles = n;
		a.pend = w > 255 ? 255 : w;
		rput("fareas.dat", area, &a, sizeof a);
	}
	unlock("files");
}

long diskfree(const char *path)
{
	struct stat st;
	struct dfree d;
	if (stat(path, &st) < 0)
		return 0;
	if (getdf(st.st_dev, &d) < 0)
		return 1000000L;	/* a remote mount: its server says when */
	return d.nfree / 2;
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

/* A line of a FILES.BBS that starts with a file's name: "NAME  description", with
 * perhaps a count of downloads in brackets, or a size and a date, between them.
 * The name is ended there; the description is what is returned. */
char *fbdesc(char *l)
{
	char *q, *d;
	if ((q = strchr(l, ' ')))
		*q++ = 0;
	else
		q = l + strlen(l);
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
	return q;
}
