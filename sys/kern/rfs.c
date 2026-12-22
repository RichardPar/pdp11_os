/* Remote mounts: directories whose files a user process serves, such as
 * dnmount for a DECnet node's files.  The server mounts with rfsmount and
 * holds the channel it returns.  fs.c sends the inode operations of a
 * remote device here, and each becomes a request on the channel: the
 * server reads the request (and a write's data), and writes the reply (and
 * a read's data), which goes straight to the asker's buffer.  One request
 * is outstanding at a time on each mount.  An asker interrupted by a
 * signal gives up its request; one that the server has taken is then
 * answered into nothing. */
#include "kernel.h"

/* request states */
#define S_IDLE 0
#define S_POSTED 1
#define S_TAKEN 2
#define S_DONE 3
#define S_LOST 4

static struct rfs {
	struct inode *on;	/* mounted here; 0 once unmounted */
	struct file *srv;	/* the server's channel; 0 once it closed */
	char name[32], from[48];
	u8 st, op;
	struct rfsmsg m;	/* the request, then the reply */
	u32 pa;			/* the asker's data */
	u16 pn;			/* and its length */
} rfs[NRFS];

#define R(dev) (&rfs[(dev) - NDISK])

struct inode *rfson(int dev) { return R(dev)->on; }

static int call(struct rfs *r, struct rfsmsg *m, u32 pa, u16 n)
{
	while (r->st != S_IDLE && r->srv)
		if (sleep(&r->st, 1) < 0)
			return -EINTR;
	if (!r->srv)
		return -EIO;
	r->m = *m;
	r->op = m->op;
	r->pa = pa;
	r->pn = n;
	r->st = S_POSTED;
	wakeup(r);
	while (r->st != S_DONE && r->srv)
		if (sleep(&r->m, 1) < 0) {
			if (r->st == S_POSTED)
				r->st = S_IDLE;
			else if (r->st == S_TAKEN)
				r->st = S_LOST;	/* the server's reply goes nowhere */
			wakeup(&r->st);
			return -EINTR;
		}
	if (r->st != S_DONE) {		/* the server went away */
		r->st = S_IDLE;
		wakeup(&r->st);
		return -EIO;
	}
	*m = r->m;
	r->st = S_IDLE;
	wakeup(&r->st);
	return -(int)m->err;
}

static void attrs(struct rfsmsg *m, struct inode *ip)
{
	memset(m, 0, sizeof *m);
	m->ino = ip->ino;
	m->mode = ip->d.mode;
	m->uid = ip->d.uid;
	m->gid = ip->d.gid;
	m->nlink = ip->d.nlink;
	m->size = ip->d.size;
	m->mtime = ip->d.mtime;
}

/* The name, as far as it fits (for servers that look only there); its
 * whole length, for the copy that goes after the request. */
static u16 name(struct rfsmsg *m, const char *s)
{
	u16 i;
	for (i = 0; s[i]; i++)
		if (i < DIRSIZ)
			m->name[i] = s[i];
	return i;
}

/* ---- from fs.c ---- */

void rfsgetattr(struct inode *ip)
{
	struct rfsmsg m;
	memset(&m, 0, sizeof m);
	m.op = RFS_GETATTR;
	m.ino = ip->ino;
	memset(&ip->d, 0, sizeof ip->d);
	if (call(R(ip->dev), &m, 0, 0) == 0) {
		ip->d.mode = m.mode;
		ip->d.uid = m.uid;
		ip->d.gid = m.gid;
		ip->d.nlink = m.nlink;
		ip->d.size = m.size;
		ip->d.mtime = m.mtime;
	}
}

int rfssetattr(struct inode *ip)
{
	struct rfsmsg m;
	attrs(&m, ip);
	m.op = RFS_SETATTR;
	return call(R(ip->dev), &m, 0, 0);
}

/* Read or write, RFSMAX at a time; what was done, or the error. */
int rfsio(struct inode *ip, int op, u32 pa, u32 off, u16 n)
{
	struct rfsmsg m;
	u16 done = 0, k;
	int err;
	if (op == RFS_WRITE)
		ip->dirty = 1;
	while (done < n) {
		k = n - done > RFSMAX ? RFSMAX : n - done;
		memset(&m, 0, sizeof m);
		m.op = op;
		m.ino = ip->ino;
		m.off = off + done;
		m.n = k;
		if ((err = call(R(ip->dev), &m, pa + done, k)) < 0)
			return done ? (int)done : err;
		ip->d.size = m.size;
		if (op == RFS_WRITE)
			ip->d.mtime = now;
		done += m.n;
		if (m.n < k)
			break;
	}
	return done;
}

u16 rfslookup(struct inode *dp, const char *s)
{
	struct rfsmsg m;
	memset(&m, 0, sizeof m);
	m.op = RFS_LOOKUP;
	m.ino = dp->ino;
	return call(R(dp->dev), &m, kpa(s), name(&m, s)) ? 0 : m.ino;
}

u16 rfsalloc(int dev)
{
	struct rfsmsg m;
	memset(&m, 0, sizeof m);
	m.op = RFS_ALLOC;
	return call(R(dev), &m, 0, 0) ? 0 : m.ino;
}

int rfslink(struct inode *dp, const char *s, u16 ino, u16 mode)
{
	struct rfsmsg m;
	if (s[0] == '.' && (!s[1] || (s[1] == '.' && !s[2])))
		return 0;		/* a new directory's own: the server's */
	memset(&m, 0, sizeof m);
	m.op = RFS_LINK;
	m.ino = dp->ino;
	m.off = ino;
	m.mode = mode;
	return call(R(dp->dev), &m, kpa(s), name(&m, s));
}

int rfsunlink(struct inode *dp, const char *s, u16 mode)
{
	struct rfsmsg m;
	memset(&m, 0, sizeof m);
	m.op = RFS_UNLINK;
	m.ino = dp->ino;
	m.mode = mode;
	return call(R(dp->dev), &m, kpa(s), name(&m, s));
}

/* The last reference has gone: a file written goes back now. */
void rfsrelease(struct inode *ip)
{
	struct rfsmsg m;
	if (!ip->dirty)
		return;
	ip->dirty = 0;
	memset(&m, 0, sizeof m);
	m.op = RFS_RELEASE;
	m.ino = ip->ino;
	call(R(ip->dev), &m, 0, 0);
}

/* ---- the server's side ---- */

int rfsread(struct file *f, u32 pa, u16 n)
{
	struct rfs *r = &rfs[f->gen];
	u16 k;
	while (r->st != S_POSTED) {
		if (!r->on)
			return 0;	/* unmounted: end of file */
		if (sleep(r, 1) < 0)
			return -EINTR;
	}
	k = r->op != RFS_READ ? r->pn : 0;	/* a write's data, or a name */
	if (n < sizeof r->m + k)
		return -EINVAL;
	pcopy(pa, kpa(&r->m), sizeof r->m);
	if (k)
		pcopy(pa + sizeof r->m, r->pa, k);
	r->st = S_TAKEN;
	return sizeof r->m + k;
}

int rfswrite(struct file *f, u32 pa, u16 n)
{
	struct rfs *r = &rfs[f->gen];
	u16 k;
	if (n < sizeof r->m || (r->st != S_TAKEN && r->st != S_LOST))
		return -EINVAL;
	if (r->st == S_LOST) {		/* the asker gave up */
		r->st = S_IDLE;
		wakeup(&r->st);
		return n;
	}
	pcopy(kpa(&r->m), pa, sizeof r->m);
	if (r->op == RFS_READ) {
		k = r->m.n;
		if (k > r->pn)
			k = r->pn;
		if (k > n - sizeof r->m)
			k = n - sizeof r->m;
		pcopy(r->pa, pa + sizeof r->m, k);
		r->m.n = k;
	}
	r->st = S_DONE;
	wakeup(&r->m);
	return n;
}

static void rfsfree(struct rfs *r)
{
	if (!r->on && !r->srv)
		memset(r, 0, sizeof *r);
}

/* The server closed its channel: what is waiting fails, and the mount goes
 * if nothing on it is in use. */
void rfsclose(struct file *f)
{
	struct rfs *r = &rfs[f->gen];
	r->srv = 0;
	wakeup(&r->st);
	wakeup(&r->m);
	if (r->on)
		rfsumount(r - rfs + NDISK);
	rfsfree(r);
}

/* Mount on a directory, taking over the caller's reference; the channel. */
int rfsmount(struct inode *on, const char *dir, const char *from, struct file **fp)
{
	struct rfs *r;
	struct file *f;
	for (r = rfs; r < rfs + NRFS && (r->on || r->srv); r++)
		;
	if (r == rfs + NRFS)
		return -EBUSY;
	if (on->ref != 1 || on->mnt || on->ino == 1 || REMOTE(on->dev))
		return -EBUSY;
	if (!(f = falloc()))
		return -ENFILE;
	memset(r, 0, sizeof *r);
	f->mode = 3 | F_RFS;
	f->gen = r - rfs;
	r->srv = f;
	r->on = on;
	memcpy(r->name, dir, sizeof r->name);
	memcpy(r->from, from, sizeof r->from);
	on->mnt = r - rfs + NDISK;
	*fp = f;
	return 0;
}

int rfsumount(int dev)
{
	struct rfs *r = R(dev);
	struct inode *on = r->on;
	if (!on)
		return -EINVAL;
	if (inuse(dev))
		return -EBUSY;
	on->mnt = 0;
	r->on = 0;
	wakeup(r);		/* the server reads end of file */
	iput(on);
	rfsfree(r);
	return 0;
}

int rfsinfo(int dev, struct mnt *m)
{
	struct rfs *r = R(dev);
	memset(m, 0, sizeof *m);
	if (r->on) {
		memcpy(m->on, r->name, sizeof m->on);
		memcpy(m->from, r->from, sizeof m->from);
	}
	return 0;
}
