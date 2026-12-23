/* /lib/nfsmount: serve a directory another machine exports by NFS (version 3,
 * over TCP), for mount, which runs it for a source of the form host:/path.
 *
 *	mount [-t] [-o options] host:/path /mnt
 *	umount /mnt
 *
 * Options, separated by commas:
 *	uid=N,gid=N		who we are to the server (AUTH_SYS); 0 and 0 if not given,
 *				which most servers take for "nobody"
 *	owner=NAME		whose the files are here (a name, or a number):
 *				root's if not given, so that others may only read
 *	port=N			the server's NFS port, if not asked of its portmapper
 *	mountport=N		and its mount daemon's
 *
 * The kernel sends what is done to files under /mnt here (see sys/kern/rfs.c),
 * and this does it there: reads and writes go to the server as they come,
 * written through to its disk.  Directories are listed when looked in (and
 * again after a while, to see changes), and can be made and removed; mv is a
 * link and an unlink, which NFS does as they are, or as a rename where the
 * server cannot link.  Names are the server's, whole, to 255 characters: the
 * kernel sends a name after its request, and a listing is in the long form
 * readdir() knows (lib/libc/dir.c), as for extmount.  Files here
 * belong to root, or to owner=, with the permissions the server gives; the
 * server decides what may be done.
 *
 * It runs as a daemon from the mount until umount; -t writes what it does to
 * /tmp/nfsmount.log. */
#include <libc.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <setjmp.h>
#include <ctype.h>

#define NN 270			/* files and directories known */
#define FHMAX 64		/* an NFS version 3 file handle, at most */
#define NPOOL 12288		/* the names, each where its node's name says */
#define RELIST 30		/* seconds before a listing is looked at again */
#define ATTRAGE 3		/* and attributes */

#define T_FILE 1
#define T_DIR 2
#define T_NEW 3			/* allocated, not yet named */

static struct node {
	u8 fh[FHMAX];
	u8 fhlen;		/* 0: not known yet; LOOKUP finds it */
	u8 type, gone;		/* gone: 2 while a listing has not seen it again */
	u16 name;		/* its name, at npool + name; 0: "" */
	u16 parent, mode, nlink;
	u32 size, mtime;
	long got, listed;	/* when the attributes and (a directory) the listing came */
} nd[NN];

static jmp_buf failed;
#define STALE 1000		/* a handle the server no longer knows: not an errno */
static int failerr, trace;
#define REFUSE(e) (failerr = (e), longjmp(failed, 1))

static int ch = -1, nfsfd = -1;
static char host[48], path[80], from[48];
static struct sockaddr_in srv;
static u16 nfsport, mntport;
static u32 cuid, cgid, xid;
static u16 ouid, ogid;			/* owner= */
static int aliasino, aliasparent;	/* the old name of a file mv renamed */
static char aliasname[NAME_MAX + 1];
static u8 nolink;			/* the server cannot link: mv renames */

static long mono(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec;
}

static void say(const char *f, const char *a, long b)
{
	if (trace) {
		fprintf(stderr, f, a, b);
		fputc('\n', stderr);
	}
}

/* ---- XDR ---- */

static u8 cb[1500];		/* a call, after its record mark */
static u8 rb[4700];		/* a reply */
static u8 *rp, *re;		/* reading the reply */

static u8 *put(u8 *p, u32 v)
{
	p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v;
	return p + 4;
}
static u8 *put64(u8 *p, u32 v) { return put(put(p, 0), v); }
static u8 *putb(u8 *p, const void *b, u16 n)
{
	p = put(p, n);
	memcpy(p, b, n);
	p += n;
	while (n & 3)
		*p++ = 0, n++;
	return p;
}
static u8 *puts_(u8 *p, const char *s) { return putb(p, s, strlen(s)); }

static u32 get(void)
{
	u32 v;
	if (re - rp < 4)
		REFUSE(EIO);
	v = (u32)rp[0] << 24 | (u32)rp[1] << 16 | (u32)rp[2] << 8 | rp[3];
	rp += 4;
	return v;
}
static u32 get64(void)		/* what fits in 32 bits */
{
	u32 hi = get(), lo = get();
	return hi ? 0xffffffffUL : lo;
}
static u8 *getb(u16 *n, u16 max)	/* opaque<>: where it is; its length in *n */
{
	u32 k = get();
	u8 *p = rp;
	if (k > max || (u32)(re - rp) < ((k + 3) & ~3UL))
		REFUSE(EIO);
	rp += (k + 3) & ~3UL;
	*n = k;
	return p;
}
static void skip(u16 words)
{
	if ((u32)(re - rp) < 4UL * words)
		REFUSE(EIO);
	rp += 4 * words;
}

/* ---- RPC over TCP ---- */

static void hangup(void)
{
	if (nfsfd >= 0)
		close(nfsfd);
	nfsfd = -1;
}

static int dial(u16 port)
{
	struct sockaddr_in me, to = srv;
	int s, p;
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0)
		return -1;
	/* servers may want a port below 1024, as root has */
	memset(&me, 0, sizeof me);
	me.sin_family = AF_INET;
	for (p = 1023; p >= 600; p--) {
		me.sin_port = htons(p);
		if (bind(s, (struct sockaddr *)&me, sizeof me) == 0)
			break;
		if (errno != EADDRINUSE)
			break;
	}
	to.sin_port = htons(port);
	if (connect(s, (struct sockaddr *)&to, sizeof to) < 0) {
		close(s);
		return -1;
	}
	return s;
}

static int sendall(int s, const u8 *b, u16 n)
{
	int k;
	while (n) {
		if ((k = write(s, b, n)) <= 0)
			return -1;
		b += k, n -= k;
	}
	return 0;
}

static int readall(int s, u8 *b, u16 n, long ms)
{
	struct pollfd p;
	int k;
	while (n) {
		p.fd = s, p.events = POLLIN, p.revents = 0;
		if (kpoll(&p, 1, ms) <= 0)
			return -1;
		if ((k = read(s, b, n)) <= 0)
			return -1;
		b += k, n -= k;
	}
	return 0;
}

/* The call's header, for program prog: where its arguments go. */
static u8 *begin(u32 prog, u32 vers, u32 proc)
{
	u8 *p = cb, *len;
	p = put(p, ++xid);
	p = put(p, 0);		/* a call */
	p = put(p, 2);
	p = put(p, prog);
	p = put(p, vers);
	p = put(p, proc);
	p = put(p, 1);		/* AUTH_SYS */
	len = p;
	p = put(p, 0);
	p = put(p, 0);		/* stamp */
	p = puts_(p, "pdp11");
	p = put(p, cuid);
	p = put(p, cgid);
	p = put(p, 0);		/* no more groups */
	put(len, p - len - 4);
	p = put(p, 0);		/* verifier: none */
	return put(p, 0);
}

#define RETRYSECS 600L		/* how long to try again a call the connection lost */
static u8 resent;		/* the last call was sent more than once */
static u8 patient;		/* mounted: try again; before, a mount fails at once */

/* Send the call that ends at end, on s (a connection of its own) or on the
 * NFS connection.  If that goes, or the server stops answering, a new one is
 * made and the call sent again, after 1, 2, 4... and then every 30 seconds,
 * for RETRYSECS.  The results are then in rp..re; 0, or an errno for the
 * transport. */
static int callon(int s, u8 *end)
{
	u8 mark[4];
	u16 n = end - cb;
	u32 m, k, at;
	int own = s >= 0, sent = 0;
	long start = mono(), wait = 1;

	resent = 0;
	for (;;) {
		if (!own && nfsfd < 0 && (nfsfd = dial(nfsport)) < 0)
			goto lost;
		if (!own)
			s = nfsfd;
		put(mark, 0x80000000UL | n);
		if (sendall(s, mark, 4) < 0 || sendall(s, cb, n) < 0)
			goto lost;
		resent = sent;
		sent = 1;
		for (;;) {		/* replies, until the one to this */
			at = 0;
			do {
				if (readall(s, mark, 4, 60000L) < 0)
					goto lost;
				m = (u32)mark[0] << 24 | (u32)mark[1] << 16 | (u32)mark[2] << 8 | mark[3];
				k = m & 0x7fffffffUL;
				if (at + k > sizeof rb) {
					say("%s: reply too long", "rpc", 0);
					goto lost;
				}
				if (readall(s, rb + at, k, 60000L) < 0)
					goto lost;
				at += k;
			} while (!(m & 0x80000000UL));
			rp = rb, re = rb + at;
			if (at >= 4 && get() == xid)
				break;
		}
		if (get() != 1 || get() != 0)	/* a reply, accepted */
			return EACCES;
		get();				/* the verifier */
		skip((get() + 3) / 4);
		switch (get()) {
		case 0: return 0;
		case 1: case 2: return EPROTONOSUPPORT;
		default: return EINVAL;
		}
lost:
		if (own)
			return EIO;
		hangup();
		if (!patient)
			return ECONNREFUSED;
		if (mono() - start >= RETRYSECS)
			return ETIMEDOUT;
		say("%s: connection lost; again in %ld s", "rpc", wait);
		sleep(wait);
		if ((wait *= 2) > 30)
			wait = 30;
	}
}

/* ---- NFS ---- */

#define NFS_PROG 100003UL
#define MNT_PROG 100005UL
#define PMAP_PROG 100000UL

enum { GETATTR = 1, SETATTR, LOOKUP, READ = 6, WRITE, CREATE, MKDIR, REMOVE = 12, RMDIR,
	RENAME, LINK, READDIRPLUS = 17 };

static int errno_of(u32 st)
{
	switch (st) {
	case 1: return EPERM;
	case 2: return ENOENT;
	case 6: return ENXIO;
	case 13: return EACCES;
	case 17: return EEXIST;
	case 18: return EXDEV;
	case 19: return ENODEV;
	case 20: return ENOTDIR;
	case 21: return EISDIR;
	case 22: return EINVAL;
	case 27: return EFBIG;
	case 28: case 69: return ENOSPC;
	case 30: return EROFS;
	case 66: return ENOTEMPTY;
	case 70: return STALE;
	case 10004: return EOPNOTSUPP;
	default: return EIO;
	}
}

/* An NFS call: the status's errno refused, else 1 with the results at rp.
 * A call the server may have done already, before the connection was lost,
 * gets done (ENOENT or EEXIST) when sent again: that is taken as done, and
 * 0 returned, with no results. */
static int nfsdone(u8 *end, int done)
{
	int e;
	u32 st;
	if ((e = callon(-1, end)))
		REFUSE(e);
	if ((st = get())) {
		say("%s: status %ld", "nfs", st);
		if (resent && done && errno_of(st) == done)
			return 0;
		/* the failure's attributes and the like are not read */
		REFUSE(errno_of(st));
	}
	return 1;
}
static void nfs(u8 *end) { nfsdone(end, 0); }

/* fattr3, into node i (0: read and drop). */
static void fattr(int i)
{
	u32 type = get(), mode = get(), nlink = get(), size, mtime;
	get(), get();			/* uid, gid */
	size = get64();
	skip(2 + 2 + 2 + 2 + 2);	/* used, rdev, fsid, fileid, atime */
	mtime = get();
	skip(1 + 2);			/* nanoseconds, ctime */
	if (!i)
		return;
	nd[i].type = type == 2 ? T_DIR : T_FILE;
	nd[i].mode = (type == 2 ? S_IFDIR : S_IFREG) | (mode & 07777);
	nd[i].nlink = nlink;
	if (type != 2)
		nd[i].size = size;
	nd[i].mtime = mtime;
	nd[i].got = mono();
}
static void postattr(int i)		/* post_op_attr */
{
	if (get())
		fattr(i);
}
static void wcc(int i)			/* wcc_data */
{
	if (get())
		skip(2 + 2 + 2);
	postattr(i);
}
static void fhinto(int i, u8 *p, u16 n)
{
	memcpy(nd[i].fh, p, n);
	nd[i].fhlen = n;
}

static u8 *putfh(u8 *p, int i);

/* ---- the files known ---- */

/* The names: one after another in npool, as they come; when it is full,
 * those of nodes still known are moved down together, and the rest go. */
static char npool[NPOOL];
static u16 ntop = 1;			/* npool[0] is "", every new node's name */
#define NAME(i) (npool + nd[i].name)

/* Gone from the server: itself, or a directory it was in. */
static int dead(int i)
{
	int d;
	if (nd[i].type == T_NEW)
		return 0;
	for (d = 0; d < NN; d++) {
		if (nd[i].gone == 1)
			return 1;
		if (i == RFS_ROOT)
			return 0;
		if (!(i = nd[i].parent) || !nd[i].type)
			return 1;
	}
	return 1;
}

static void compact(void)
{
	static u8 ord[NN];
	int i, j, k = 0;
	u16 at = 1, len, was = 0, now = 0;
	for (i = 0; i < NN; i++)	/* the dead's go */
		if (nd[i].type && nd[i].name && dead(i))
			nd[i].name = 0;
	for (i = 0; i < NN; i++)	/* in the order they lie, so each moves down */
		if (nd[i].type && nd[i].name) {
			for (j = k++; j > 0 && nd[ord[j - 1]].name > nd[i].name; j--)
				ord[j] = ord[j - 1];
			ord[j] = i;
		}
	for (j = 0; j < k; j++) {
		i = ord[j];
		if (nd[i].name == was) {	/* the same name as the last, shared */
			nd[i].name = now;
			continue;
		}
		was = nd[i].name;
		len = strlen(npool + was) + 1;
		memmove(npool + at, npool + was, len);
		nd[i].name = now = at;
		at += len;
	}
	ntop = at;
}

/* Node i's name is now s (which may be in the pool): 0, or -1 if there is
 * no room for it. */
static int named(int i, const char *s)
{
	static char t[NAME_MAX + 1];
	u16 n = strlen(s);
	if (n > NAME_MAX)
		return -1;
	strcpy(t, s);
	nd[i].name = 0;
	if (ntop + n + 1 > NPOOL)
		compact();
	if (ntop + n + 1 > NPOOL)
		return -1;
	memcpy(npool + ntop, t, n + 1);
	nd[i].name = ntop;
	ntop += n + 1;
	return 0;
}

static void setname(int i, const char *s)
{
	if (named(i, s) < 0)
		REFUSE(ENFILE);
}

static int sibling(int parent, const char *name, int but)
{
	int i;
	for (i = 2; i < NN; i++)
		if (i != but && nd[i].type && nd[i].type != T_NEW && !nd[i].gone &&
		    (int)nd[i].parent == parent && !strcmp(NAME(i), name))
			return i;
	return 0;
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
		if (nd[i].type && dead(i) && i != aliasino) {
			memset(&nd[i], 0, sizeof nd[i]);
			return i;
		}
	/* still full: forget the file looked at longest ago; its directory is
	 * listed again when next looked in, and finds it then */
	{
		int old = 0;
		for (i = 2; i < NN; i++)
			if (nd[i].type == T_FILE && i != aliasino && (!old || nd[i].got < nd[old].got))
				old = i;
		if (old) {
			if (nd[old].parent && nd[old].parent < NN)
				nd[nd[old].parent].listed = 0;
			memset(&nd[old], 0, sizeof nd[old]);
			return old;
		}
	}
	REFUSE(ENFILE);
	return 0;
}

static int valid(int ino)
{
	return ino >= 1 && ino < NN && nd[ino].type && !nd[ino].gone;
}

/* Its handle, asked for by name if a listing did not give it. */
static u8 *putfh(u8 *p, int i)
{
	if (!nd[i].fhlen) {
		u8 *q = begin(NFS_PROG, 3, LOOKUP);
		u8 *h;
		u16 n;
		if (i == 1 || !valid(nd[i].parent))
			REFUSE(EIO);
		q = putfh(q, nd[i].parent);
		q = puts_(q, NAME(i));
		nfs(q);
		h = getb(&n, FHMAX);
		fhinto(i, h, n);
		postattr(i);
	}
	return putb(p, nd[i].fh, nd[i].fhlen);
}

/* ---- listing ---- */

/* List directory dir now, with READDIRPLUS: names, attributes, handles. */
static void list(int dir)
{
	u32 c0 = 0, c1 = 0, v[2] = { 0, 0 };
	int hide;
	u8 *p, *name, *h;
	u16 n, hn;
	int i;
	static char nm[NAME_MAX + 1];

	for (i = 2; i < NN; i++)	/* what is not listed again has gone */
		if (nd[i].type && nd[i].type != T_NEW && (int)nd[i].parent == dir && !nd[i].gone)
			nd[i].gone = 2;
	for (;;) {
		p = begin(NFS_PROG, 3, READDIRPLUS);
		p = putfh(p, dir);
		p = put(p, c0);
		p = put(p, c1);
		p = put(p, v[0]);
		p = put(p, v[1]);
		p = put(p, 1024);	/* names and cookies */
		p = put(p, sizeof rb - 200);
		nfs(p);
		postattr(dir);
		v[0] = get(), v[1] = get();
		while (get()) {
			get64();			/* fileid */
			name = getb(&n, 255);
			c0 = get(), c1 = get();
			hide = 0;
			memcpy(nm, name, n);
			nm[n] = 0;
			for (i = 2; i < NN; i++)
				if (nd[i].type && nd[i].type != T_NEW && (int)nd[i].parent == dir &&
				    nd[i].gone != 1 && !strcmp(NAME(i), nm))
					break;
			if (!nm[0] || !strcmp(nm, ".") || !strcmp(nm, "..")) {
				hide = 1;	/* not shown: still read past */
				i = 0;
			} else if (i == NN) {
				i = newnode();
				if (named(i, nm) < 0) {
					hide = 1;	/* no room for its name: not shown */
					i = 0;
				} else {
					nd[i].parent = dir;
					nd[i].type = T_FILE;
				}
			}
			if (get()) {
				if (i)
					fattr(i);
				else
					fattr(0);
			}
			if (get()) {
				h = getb(&hn, FHMAX);
				if (i)
					fhinto(i, h, hn);
			}
			if (i && !hide)
				nd[i].gone = 0;
		}
		if (get())		/* eof */
			break;
	}
	for (i = 2; i < NN; i++)
		if (nd[i].gone == 2)
			nd[i].gone = 1;
	nd[dir].listed = mono();
}

static void fresh(int dir, int stale)
{
	if (!nd[dir].listed || mono() - nd[dir].listed >= stale)
		list(dir);
}

static void attrs(int i)
{
	u8 *p;
	if (nd[i].got && mono() - nd[i].got < ATTRAGE)
		return;
	p = begin(NFS_PROG, 3, GETATTR);
	p = putfh(p, i);
	nfs(p);
	fattr(i);
}

/* A listing, the long form: a 16-byte head (a struct dirent of inode 0,
 * "\377L"), then for each entry its inode (2 bytes), the name's length (1)
 * and the name, to an even length. */
#define LHEAD 16
static u16 lsize(const char *name) { return (3 + strlen(name) + 1) & ~1; }

static int listed(int dir, int i)
{
	return nd[i].type && nd[i].type != T_NEW && !nd[i].gone && (int)nd[i].parent == dir && i != dir;
}

static u32 lsizeof(int dir)
{
	u32 k = LHEAD + 4 + 4;		/* . and .. */
	int i;
	for (i = 2; i < NN; i++)
		if (listed(dir, i))
			k += lsize(NAME(i));
	return k;
}

/* ---- requests ---- */

static u8 buf[sizeof(struct rfsmsg) + RFSMAX];
static u8 rep[sizeof(struct rfsmsg) + RFSMAX];

/* A new file or directory, name in directory dir, as node i. */
static void make(int dir, int i, const char *name, u16 mode)
{
	u8 *p, *h;
	u16 n;
	int isdir = (mode & S_IFMT) == S_IFDIR, k;
	p = begin(NFS_PROG, 3, isdir ? MKDIR : CREATE);
	p = putfh(p, dir);
	p = puts_(p, name);
	if (!isdir)
		p = put(p, 1);		/* GUARDED: not over one there */
	p = put(p, 1);			/* sattr3: the mode */
	p = put(p, mode & 07777);
	p = put(p, 0), p = put(p, 0), p = put(p, 0);	/* uid, gid, size */
	p = put(p, 0), p = put(p, 0);	/* atime, mtime: as the server likes */
	k = nfsdone(p, EEXIST);
	setname(i, name);
	nd[i].parent = dir;
	nd[i].type = isdir ? T_DIR : T_FILE;
	nd[i].mode = mode;
	nd[i].fhlen = 0;		/* if not given, LOOKUP finds it */
	if (k && get()) {
		h = getb(&n, FHMAX);
		fhinto(i, h, n);
	}
	if (k)
		postattr(i);
	nd[i].gone = 0;
	nd[i].got = 0;
}

/* Answer q into r, with data after it; the length of the data. */
static int handle(struct rfsmsg *q, u8 *data, u16 nd_, struct rfsmsg *r, u8 *rd)
{
	struct node *n;
	static char nm[NAME_MAX + 1];
	u8 *p, *d;
	u16 k;
	int i;

	if (q->op != RFS_WRITE && nd_ && nd_ <= NAME_MAX) {	/* the whole name */
		memcpy(nm, data, nd_);
		nm[nd_] = 0;
	} else {
		memcpy(nm, q->name, DIRSIZ);
		nm[DIRSIZ] = 0;
	}
	if (q->op != RFS_ALLOC && !valid(q->ino))
		REFUSE(ENOENT);
	n = &nd[q->ino];
	switch (q->op) {
	case RFS_GETATTR:
		if (n->type == T_NEW) {
			r->mode = S_IFREG | 0644;
			r->nlink = 1;
			return 0;
		}
		attrs(q->ino);
		r->mode = n->mode;
		r->nlink = n->nlink;
		r->uid = ouid, r->gid = ogid;
		r->size = n->size;
		if (n->type == T_DIR) {
			fresh(q->ino, RELIST);
			r->size = lsizeof(q->ino);
		}
		r->mtime = n->mtime;
		return 0;
	case RFS_SETATTR:
		if (n->type == T_NEW)
			return 0;
		attrs(q->ino);
		{
			int mode = (q->mode & 07777) != (n->mode & 07777);
			int size = n->type == T_FILE && q->size != n->size;
			int mtime = q->mtime != n->mtime;
			if (!mode && !size && !mtime)
				return 0;
			p = begin(NFS_PROG, 3, SETATTR);
			p = putfh(p, q->ino);
			p = put(p, mode);
			if (mode)
				p = put(p, q->mode & 07777);
			p = put(p, 0), p = put(p, 0);	/* uid, gid: the server's */
			p = put(p, size);
			if (size)
				p = put64(p, q->size);
			p = put(p, 0);			/* atime */
			p = put(p, mtime ? 2 : 0);	/* mtime: ours */
			if (mtime)
				p = put(put(p, q->mtime), 0);
			p = put(p, 0);			/* no guard */
			nfs(p);
			n->got = 0;
			wcc(q->ino);
		}
		return 0;
	case RFS_LOOKUP:
		if (n->type != T_DIR)
			REFUSE(ENOTDIR);
		if (!strcmp(nm, ".") || !strcmp(nm, "..")) {
			r->ino = nm[1] && q->ino != RFS_ROOT ? n->parent : q->ino;
			return 0;
		}
		fresh(q->ino, RELIST);
		if (!(i = sibling(q->ino, nm, 0)) && mono() - n->listed >= 3) {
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
		if (n->type == T_DIR) {		/* the long form: ., .., then each file */
			u32 at = LHEAD;
			u16 z;
			const char *s;
			fresh(q->ino, RELIST);
			k = 0;
			if (!q->off) {
				if (q->n < LHEAD)
					REFUSE(EINVAL);
				memset(rd, 0, LHEAD);
				rd[2] = 0377, rd[3] = 'L';
				k = LHEAD;
			}
			for (i = 0; i < NN; i++) {
				int e = i < 2 ? (i && n->parent ? (int)n->parent : (int)q->ino) : i;
				if (i >= 2 && !listed(q->ino, i))
					continue;
				s = i < 2 ? (i ? ".." : ".") : NAME(i);
				z = lsize(s);
				if (at >= q->off) {
					if (k + z > q->n)
						break;
					rd[k] = e, rd[k + 1] = e >> 8;
					rd[k + 2] = strlen(s);
					memcpy(rd + k + 3, s, rd[k + 2]);
					if (z > (u16)(3 + rd[k + 2]))
						rd[k + z - 1] = 0;
					k += z;
				}
				at += z;
			}
			r->n = k;
			r->size = lsizeof(q->ino);
			return k;
		}
		if (n->type == T_NEW) {
			r->n = 0;
			return 0;
		}
		p = begin(NFS_PROG, 3, READ);
		p = putfh(p, q->ino);
		p = put64(p, q->off);
		p = put(p, q->n);
		nfs(p);
		postattr(q->ino);
		get();				/* count */
		get();				/* eof */
		d = getb(&k, RFSMAX);
		if (k > q->n)
			k = q->n;
		memcpy(rd, d, k);
		r->n = k;
		r->size = n->size;
		return k;
	case RFS_WRITE:
		if (n->type == T_DIR)
			REFUSE(EISDIR);
		if (n->type == T_NEW)
			REFUSE(EIO);
		p = begin(NFS_PROG, 3, WRITE);
		p = putfh(p, q->ino);
		p = put64(p, q->off);
		p = put(p, q->n);
		p = put(p, 2);			/* FILE_SYNC: on its disk before we answer */
		p = putb(p, data, q->n);
		nfs(p);
		wcc(q->ino);
		k = get();
		if (q->off + k > n->size)
			n->size = q->off + k;
		r->n = k;
		r->size = n->size;
		return 0;
	case RFS_ALLOC:
		i = newnode();
		nd[i].type = T_NEW;
		nd[i].mode = S_IFREG | 0644;
		r->ino = i;
		return 0;
	case RFS_LINK:
		if (!valid(q->off))
			REFUSE(ENOENT);
		i = q->off;
		if (n->type == T_NEW)
			return 0;		/* . and .. in a directory being made: NFS makes them */
		if (n->type != T_DIR)
			REFUSE(ENOTDIR);
		if (nd[i].type == T_NEW) {
			make(q->ino, i, nm, q->mode);
			n->listed = 0;
			return 0;
		}
		if (nd[i].type == T_DIR)
			REFUSE(EPERM);
		if (!nolink) {			/* ln, or the first half of mv */
			jmp_buf outer;
			int j = newnode();
			p = begin(NFS_PROG, 3, LINK);
			p = putfh(p, i);
			p = putfh(p, q->ino);
			p = puts_(p, nm);
			memcpy(outer, failed, sizeof outer);
			if (!setjmp(failed)) {	/* NOTSUPP: rename instead */
				k = nfsdone(p, EEXIST);
				memcpy(failed, outer, sizeof outer);
				if (k)
					postattr(i);
				nd[j] = nd[i];
				nd[j].parent = q->ino;
				setname(j, nm);
				return 0;
			}
			memcpy(failed, outer, sizeof outer);
			if (failerr != EOPNOTSUPP && failerr != EPERM && failerr != EXDEV)
				REFUSE(failerr);
			nolink = 1;
		}
		p = begin(NFS_PROG, 3, RENAME);
		p = putfh(p, nd[i].parent);
		p = puts_(p, NAME(i));
		p = putfh(p, q->ino);
		p = puts_(p, nm);
		nfsdone(p, ENOENT);
		aliasino = i;
		aliasparent = nd[i].parent;
		strcpy(aliasname, NAME(i));
		nd[i].parent = q->ino;
		setname(i, nm);
		return 0;
	case RFS_UNLINK:
		if (aliasino && aliasparent == (int)q->ino && !strcmp(aliasname, nm)) {
			aliasino = 0;		/* mv's second half: done already */
			return 0;
		}
		if (!(i = sibling(q->ino, nm, 0)))
			REFUSE(ENOENT);
		p = begin(NFS_PROG, 3, nd[i].type == T_DIR ? RMDIR : REMOVE);
		p = putfh(p, q->ino);
		p = puts_(p, NAME(i));
		nfsdone(p, ENOENT);
		nd[i].gone = 1;
		n->got = 0;
		return 0;
	case RFS_RELEASE:
		return 0;
	}
	REFUSE(EINVAL);
	return 0;
}

static int mnt(int umnt);
static u16 getport(u32 prog);
static u8 mntfixed;		/* mountport= given */

/* The server has forgotten our handles, as after a restart where they were
 * not made to last: forget them all, ask the mount daemon for the root's
 * again, and find the rest again by name as they are wanted. */
static int restale(void)
{
	int i;
	u16 port;
	say("%s: stale handles: looking everything up again", "nfs", 0);
	for (i = 1; i < NN; i++) {
		if (i != RFS_ROOT)
			nd[i].fhlen = 0;
		nd[i].got = 0;
	}
	if (!mntfixed && (port = getport(MNT_PROG)))
		mntport = port;
	return mnt(0) == 0;
}

static void serve(void)
{
	struct rfsmsg *q = (struct rfsmsg *)buf, *r = (struct rfsmsg *)rep;
	int n, k;
	volatile int tries;
	for (;;) {
		if ((n = read(ch, buf, sizeof buf)) <= 0)
			return;		/* unmounted */
		if (trace)
			fprintf(stderr, "request %d on %d, %.*s\n", q->op, q->ino,
				q->op == RFS_WRITE ? 0 : n - (int)sizeof *q, (char *)(q + 1));
		tries = 0;
again:
		*r = *q;
		r->err = r->n = 0;
		if (setjmp(failed)) {
			if (failerr == STALE && !tries++ && restale())
				goto again;
			if (failerr == STALE)
				failerr = EIO;
			r->err = failerr;
			r->n = 0;
			k = 0;
			if (trace)
				fprintf(stderr, "request %d on %d: error %d\n", q->op, q->ino, failerr);
		} else
			k = handle(q, buf + sizeof *q, n - sizeof *q, r, rep + sizeof *r);
		write(ch, rep, sizeof *r + k);
	}
}

/* ---- starting ---- */

/* The port of program prog, version 3, over TCP, from the portmapper. */
static u16 getport(u32 prog)
{
	int s = dial(111), e;
	u8 *p;
	u32 port = 0;
	if (s < 0)
		return 0;
	if (setjmp(failed)) {
		close(s);
		return 0;
	}
	p = begin(PMAP_PROG, 2, 3);
	p = put(p, prog);
	p = put(p, 3);
	p = put(p, 6);			/* TCP */
	p = put(p, 0);
	if (!(e = callon(s, p)))
		port = get();
	close(s);
	return port;
}

/* MOUNT version 3: the root's handle (0), or an errno. */
static int mnt(int umnt)
{
	int s = dial(mntport), e;
	u8 *p, *h;
	u16 n;
	u32 st;
	if (s < 0)
		return errno ? errno : ECONNREFUSED;
	if (setjmp(failed)) {
		close(s);
		return failerr;
	}
	p = begin(MNT_PROG, 3, umnt ? 3 : 1);
	p = puts_(p, path);
	e = callon(s, p);
	close(s);
	if (e || umnt)
		return e;
	if ((st = get()))
		return errno_of(st);
	h = getb(&n, FHMAX);
	fhinto(RFS_ROOT, h, n);
	return 0;
}

static int option(char *o)
{
	char *v;
	for (o = strtok(o, ","); o; o = strtok(0, ",")) {
		if (!(v = strchr(o, '=')))
			return -1;
		*v++ = 0;
		if (!strcmp(o, "uid"))
			cuid = atol(v);
		else if (!strcmp(o, "gid"))
			cgid = atol(v);
		else if (!strcmp(o, "owner")) {
			struct passwd pw;
			if (getpwnam(v, &pw))
				ouid = pw.uid, ogid = pw.gid;
			else if (isdigit((unsigned char)*v))
				ouid = ogid = atoi(v);
			else {
				fprintf(stderr, "nfsmount: owner=%s: no such user\n", v);
				return -1;
			}
		} else if (!strcmp(o, "port"))
			nfsport = atoi(v);
		else if (!strcmp(o, "mountport"))
			mntport = atoi(v), mntfixed = 1;
		else
			return -1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct addrinfo hints, *ai;
	char *c;
	int i = 1, e, n;

	for (; i < argc && argv[i][0] == '-'; i++)
		if (!strcmp(argv[i], "-t"))
			trace = 1;
		else if (!strcmp(argv[i], "-o") && i + 1 < argc) {
			if (option(argv[++i]) < 0)
				goto usage;
		} else
			goto usage;
	if (argc - i != 2 || !(c = strchr(argv[i], ':')) || c[1] != '/') {
usage:
		fprintf(stderr, "usage: mount [-t] [-o uid=N,gid=N,owner=NAME,port=N,mountport=N] host:/path /dir\n");
		return 2;
	}
	if (argv[i + 1][0] != '/') {
		fprintf(stderr, "nfsmount: %s: give the directory's full path\n", argv[i + 1]);
		return 2;
	}
	n = c - argv[i];
	if (n >= (int)sizeof host || strlen(c + 1) >= sizeof path) {
		fprintf(stderr, "nfsmount: %s: too long\n", argv[i]);
		return 1;
	}
	memcpy(host, argv[i], n);
	host[n] = 0;
	strcpy(path, c + 1);
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if ((e = getaddrinfo(host, "111", &hints, &ai))) {
		fprintf(stderr, "nfsmount: %s: %s\n", host, gai_strerror(e));
		return 1;
	}
	memcpy(&srv, ai->ai_addr, sizeof srv);
	freeaddrinfo(ai);
	if (!nfsport && !(nfsport = getport(NFS_PROG)))
		nfsport = 2049;
	if (!mntport && !(mntport = getport(MNT_PROG))) {
		fprintf(stderr, "nfsmount: %s: no mount daemon (give mountport=)\n", host);
		return 1;
	}
	if ((e = mnt(0))) {
		fprintf(stderr, "nfsmount: %s: %s\n", argv[i], strerror(e));
		return 1;
	}
	nd[RFS_ROOT].type = T_DIR;
	nd[RFS_ROOT].mode = S_IFDIR | 0755;
	if (setjmp(failed)) {		/* the first listing failed */
		fprintf(stderr, "nfsmount: %s: %s\n", argv[i], strerror(failerr));
		hangup();
		mnt(1);
		return 1;
	}
	attrs(RFS_ROOT);
	list(RFS_ROOT);
	snprintf(from, sizeof from, "%s", argv[i]);
	if ((ch = rfsmount(argv[i + 1], from)) < 0) {
		fprintf(stderr, "nfsmount: %s: %s\n", argv[i + 1], strerror(errno));
		hangup();
		mnt(1);
		return 1;
	}
	patient = 1;
	if ((n = fork()) < 0) {
		perror("nfsmount: fork");
		return 1;
	}
	if (n)
		return 0;		/* the mount stays; the child serves it */
	setpgrp();
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	chdir("/");
	if (trace) {			/* a daemon's trace goes to a file */
		int t = open("/tmp/nfsmount.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (t >= 0) {
			dup2(t, 2);
			close(t);
		}
		fprintf(stderr, "serving %s on %s\n", from, argv[i + 1]);
	}
	serve();
	hangup();
	mnt(1);
	return 0;
}
