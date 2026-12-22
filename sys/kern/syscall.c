/* System calls.  r0 = number; arguments sit above the stub's return
 * address on the user stack.  Errors: carry set, errno in r0. */
#include "kernel.h"
#include <sys/syscall.h>

static struct frame *uf[NPROC];		/* trap frame of each process */
#define FRAME (uf[cur - proc])

static struct file *getf(u16 fd)
{
	return fd < NOFILE ? U.of[fd] : 0;
}

static int fdalloc(struct file *f)
{
	int i;
	for (i = 0; i < NOFILE; i++)
		if (!U.of[i]) {
			U.of[i] = f;
			return i;
		}
	return -EMFILE;
}

static int owner(struct inode *ip)
{
	return cur->euid == 0 || cur->euid == ip->d.uid;
}

static long s_exit(u16 *a) { exit((a[0] & 0377) << 8); }
static long s_fork(u16 *a) { (void)a; return fork(FRAME); }
static long s_wait(u16 *a) { return wait(a[0], 0); }
static long s_waitnb(u16 *a) { return wait(a[0], 1); }
static long s_exec(u16 *a) { return exec(FRAME, a[0], a[1], 0); }
static long s_execve(u16 *a) { return exec(FRAME, a[0], a[1], a[2]); }
static long s_brk(u16 *a) { return setbrk(a[0]); }

static long s_read(u16 *a)
{
	struct file *f = getf(a[0]);
	return f ? fileread(f, a[1], a[2]) : -EBADF;
}
static long s_write(u16 *a)
{
	struct file *f = getf(a[0]);
	return f ? filewrite(f, a[1], a[2]) : -EBADF;
}

/* Create a node.  Returned inode is referenced and locked. */
static struct inode *create(const char *path, u16 mode, u16 rdev, int excl, int *err)
{
	char name[NAME_MAX + 1];
	struct inode *dp, *ip;
	u16 ino;

	if (!(dp = nameiparent(path, name, err)))
		return 0;
	ilock(dp);
	if ((ino = dirlookup(dp, name, 0))) {
		iunlock(dp);
		iput(dp);
		if (excl) {
			*err = -EEXIST;
			return 0;
		}
		if (!(ip = iget(dp->dev, ino)) || !(ip = cross(ip))) {
			*err = -ENFILE;
			return 0;
		}
		ilock(ip);
		return ip;
	}
	ip = 0;
	*err = -ENOENT;
	if (!dp->d.nlink)
		goto out;
	if ((*err = access(dp, 2)))
		goto out;
	*err = -ENOSPC;
	if (!(ip = ialloc(dp->dev, err)))
		goto out;
	ilock(ip);
	ip->d.mode = mode;
	ip->d.uid = cur->euid;
	ip->d.gid = cur->egid;
	ip->d.nlink = 1;
	ip->d.size = 0;
	ip->d.mtime = now;
	ip->d.addr[0] = rdev;
	*err = 0;
	if ((mode & S_IFMT) == S_IFDIR) {
		ip->d.nlink = 2;
		if ((*err = dirlink(ip, ".", ip->ino)) == 0)
			*err = dirlink(ip, "..", dp->ino);
	}
	if (!*err)
		*err = dirlink(dp, name, ip->ino);
	if (*err) {
		ip->d.nlink = 0;
		iupdate(ip);
		iunlock(ip);
		iput(ip);
		ip = 0;
		goto out;
	}
	iupdate(ip);
	if ((mode & S_IFMT) == S_IFDIR) {
		dp->d.nlink++;
		iupdate(dp);
	}
out:
	iunlock(dp);
	iput(dp);
	return ip;
}

/* Open an RL or RK pack itself.  Discards what was cached from an earlier pack.
 * past: O_PASTFS, writing only after a mounted filesystem (rawio sees to it). */
static int diskopen(int u, int write, int past)
{
	int err;
	if (u == 255)		/* the root disk */
		return write && !past && !fixable(rootdev) ? -EBUSY : 0;
	if (u >= NDISK - 1)
		return -ENODEV;
	if (fsbusy(u + 1))
		return write && !past ? -EBUSY : 0;
	bflush(u + 1);		/* before packopen accepts a changed pack */
	if ((err = packopen(u + 1, write)))
		return err;
	if (!fsbusy(u + 1))
		binval(u + 1);
	return 0;
}

static long s_open(u16 *a)
{
	char path[PATH_MAX];
	struct inode *ip;
	struct file *f = 0;
	int err, fd, acc = a[1] & 3;
	u16 type;

	if (acc == 3)
		return -EINVAL;
	if ((err = ustr(path, a[0], sizeof path)) < 0)
		return err;
	if (a[1] & O_CREAT)
		ip = create(path, S_IFREG | (a[2] & 07777 & ~cur->umask), 0, a[1] & O_EXCL, &err);
	else if ((ip = namei(path, &err)))
		ilock(ip);
	if (!ip)
		return err;
	type = ip->d.mode & S_IFMT;
	/* A file just created by us is writable whatever its mode says. */
	err = 0;
	if (!(a[1] & O_CREAT && a[1] & O_EXCL)) {
		if (acc != O_WRONLY)
			err = access(ip, 4);
		if (!err && (acc != O_RDONLY || a[1] & O_TRUNC))
			err = access(ip, 2);
	}
	if (!err && type == S_IFDIR && (acc || a[1] & O_TRUNC))
		err = -EISDIR;
	if (!err && ip->text && (acc || a[1] & O_TRUNC))
		err = -ETXTBSY;
	if (!err && !(f = falloc()))
		err = -ENFILE;
	if (err) {
		iunlock(ip);
		iput(ip);
		return err;
	}
	if (a[1] & O_TRUNC && type == S_IFREG)
		itrunc(ip);
	f->ip = ip;
	f->mode = (acc + 1) | (a[1] & O_APPEND ? 4 : 0) | (a[1] & O_NONBLOCK ? F_NONBLOCK : 0);
	iunlock(ip);
	if (type == S_IFCHR) {
		u16 dev = (u16)ip->d.addr[0];
		if (dev >> 8 == 1)
			err = ttyopen(dev & 0377, f, a[1] & O_NDELAY);
		else if (dev >> 8 == 3 && (dev & 0377) == 254)
			err = cur->euid ? -EPERM : tuattach(f);
		else if (dev >> 8 == 3)
			err = diskopen(dev & 0377, acc, a[1] & O_PASTFS);
		else if (dev >> 8 == 4) {
			if (!(err = netopen(f)))
				f->mode |= F_NET;
		} else if (dev >> 8 == 5) {
			if ((err = ptyopen(dev & 0377)) >= 0) {
				f->gen = err;	/* the unit, for /dev/ptmx */
				f->mode |= F_PTY;
				err = 0;
			}
		} else if (dev >> 8 != 2)
			err = -ENODEV;
	}
	if (err || (fd = err = fdalloc(f)) < 0) {
		fclose(f);
		return err;
	}
	return fd;
}

static long s_close(u16 *a)
{
	struct file *f = getf(a[0]);
	if (!f)
		return -EBADF;
	U.of[a[0]] = 0;
	fclose(f);
	return 0;
}

static long s_dup(u16 *a)
{
	struct file *f = getf(a[0]);
	int fd;
	if (!f)
		return -EBADF;
	if ((fd = fdalloc(f)) >= 0)
		f->ref++;
	return fd;
}

static long s_dup2(u16 *a)
{
	struct file *f = getf(a[0]), *o;
	if (!f || a[1] >= NOFILE)
		return -EBADF;
	if (a[0] != a[1]) {
		o = U.of[a[1]];
		f->ref++;
		U.of[a[1]] = f;
		if (o)
			fclose(o);
	}
	return a[1];
}

/* kpoll(fds, n, ms): ms is a long; -1 waits for ever */
static long s_kpoll(u16 *a)
{
	struct pollfd p;
	struct file *f;
	u16 i, n = a[1], s, last = ticks, el, due;
	long ms = (long)((u32)a[2] << 16 | a[3]);
	u32 left;
	int cnt, r;
	u16 mask;

	if (n > 2 * NOFILE)
		return -EINVAL;
	if (n && !upa(a[0], n * sizeof p))
		return -EFAULT;
	if (ms > 1000000000L)
		ms = 1000000000L;
	if (ms < 0)						/* ticks */
		left = ~0UL;
	else if (ms < 10000)		/* in 16 bits, signed: one DIV, not a call */
		left = mach.hz == 50 ? ((int)ms + 19) / 20 : ((int)ms * 3 + 49) / 50;
	else
		left = mach.hz == 50 ? ((u32)ms + 19) / 20 : ((u32)ms * 3 + 49) / 50;
	for (;;) {
		s = spl(0340);
		for (mask = cnt = i = 0; i < n; i++) {
			copyin(&p, a[0] + i * sizeof p, sizeof p);
			f = p.fd >= 0 ? getf(p.fd) : 0;
			p.revents = p.fd < 0 ? 0 : !f ? POLLNVAL :
				filepoll(f) & (p.events | POLLERR | POLLHUP);
			cnt += p.revents != 0;
			mask |= !f ? 0 : pollmask(f);
			copyout(a[0] + i * sizeof p + 4, &p.revents, 2);
		}
		if (cnt || !left) {
			spl(s);
			return cnt;
		}
		if (left != ~0UL) {
			due = ticks + (left > 30000 ? 30000 : (u16)left);
			if (!seltimed || (int)(due - seldue) < 0) {
				seldue = due;
				seltimed = 1;
			}
		}
		cur->poll = 1;
		r = sleep((const void *)mask, 1);	/* woken by what the files wake */
		cur->poll = 0;
		spl(s);
		if (r < 0)
			return -EINTR;
		if (left != ~0UL) {
			el = ticks - last;
			last += el;
			left = el >= left ? 0 : left - el;
		}
	}
}

static long s_clock(u16 *a)
{
	struct timespec t;
	u32 tk;
	u16 s = spl(0340);
	if (a[0] == CLOCK_REALTIME) {
		t.tv_sec = now;
		tk = subsec;
	} else {
		t.tv_sec = uptime;	/* no 32-bit divide on every call */
		tk = subsec;
	}
	spl(s);
	if (a[0] > CLOCK_MONOTONIC)
		return -EINVAL;
	t.tv_nsec = (long)tk * (mach.hz == 50 ? 20000000L : 16666666L);
	return copyout(a[1], &t, sizeof t);
}

static long s_fcntl(u16 *a)
{
	struct file *f = getf(a[0]);
	u16 fd;
	if (!f)
		return -EBADF;
	switch (a[1]) {
	case F_DUPFD:
		for (fd = a[2]; fd < NOFILE; fd++)
			if (!U.of[fd]) {
				U.of[fd] = f;
				f->ref++;
				return fd;
			}
		return -EMFILE;
	case F_GETFD:
	case F_SETFD:		/* close-on-exec is not kept */
		return 0;
	case F_GETFL:
		return ((f->mode & 3) - 1) | (f->mode & 4 ? O_APPEND : 0) |
		       (f->mode & F_NONBLOCK ? O_NONBLOCK : 0);
	case F_PTYUNIT:		/* which pty a master holds, for ptsname */
		return f->mode & F_PTY ? f->gen : -ENOTTY;
	case F_SETMAC: {	/* DECnet gives the card a new address */
		u8 m[6];
		if (!(f->mode & F_NET))
			return -ENOTTY;
		if (cur->euid)
			return -EPERM;
		if (copyin(m, a[2], 6) < 0)
			return -EFAULT;
		return netsetmac(m);
	}
	case F_SETFL:
		f->mode = (f->mode & ~(4 | F_NONBLOCK)) | (a[2] & O_APPEND ? 4 : 0) |
			  (a[2] & O_NONBLOCK ? F_NONBLOCK : 0);
		return 0;
	}
	return -EINVAL;
}

static long s_pipe(u16 *a)
{
	struct file *r, *w;
	int fd[2], err = mkpipe(&r, &w);
	if (err)
		return err;
	fd[0] = fdalloc(r);
	fd[1] = fd[0] < 0 ? -EMFILE : fdalloc(w);
	if (fd[1] < 0)
		err = -EMFILE;
	else
		err = copyout(a[0], fd, 4);
	if (err) {
		if (fd[0] >= 0)
			U.of[fd[0]] = 0;
		if (fd[1] >= 0)
			U.of[fd[1]] = 0;
		fclose(r);
		fclose(w);
	}
	return err;
}

static long s_link(u16 *a)
{
	char path[PATH_MAX], name[NAME_MAX + 1];
	struct inode *ip, *dp;
	int err;

	if ((err = ustr(path, a[0], sizeof path)) < 0)
		return err;
	if (!(ip = namei(path, &err)))
		return err;
	ilock(ip);
	if ((ip->d.mode & S_IFMT) == S_IFDIR || ip->d.nlink == 0 || ip->d.nlink >= 1000) {
		iunlock(ip);
		iput(ip);
		return -EPERM;
	}
	ip->d.nlink++;
	iupdate(ip);
	iunlock(ip);
	if ((err = ustr(path, a[1], sizeof path)) == 0 &&
	    (dp = nameiparent(path, name, &err))) {
		ilock(dp);
		if (!dp->d.nlink)
			err = -ENOENT;
		else if (dp->dev != ip->dev)
			err = -EXDEV;
		else if (!(err = access(dp, 2)))
			err = dirlookup(dp, name, 0) ? -EEXIST : dirlink(dp, name, ip->ino);
		iunlock(dp);
		iput(dp);
	}
	if (err) {
		ilock(ip);
		ip->d.nlink--;
		iupdate(ip);
		iunlock(ip);
	}
	iput(ip);
	return err;
}

static int remove(u16 upath, int dir)
{
	char path[PATH_MAX], name[NAME_MAX + 1];
	struct inode *ip, *dp;
	struct dirent de;
	u32 off;
	u16 ino;
	int err;

	if ((err = ustr(path, upath, sizeof path)) < 0)
		return err;
	if (!(dp = nameiparent(path, name, &err)))
		return err;
	ilock(dp);
	if ((err = access(dp, 2)))
		goto out;
	err = -EINVAL;
	if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))
		goto out;
	err = -ENOENT;
	if (!(ino = dirlookup(dp, name, &off)))
		goto out;
	err = -ENFILE;
	if (!(ip = iget(dp->dev, ino)))
		goto out;
	ilock(ip);
	err = 0;
	if (ip->mnt)
		err = -EBUSY;
	else if (dp->d.mode & S_ISVTX && !owner(dp) && !owner(ip))
		err = -EPERM;
	else if (dir && (ip->d.mode & S_IFMT) != S_IFDIR)
		err = -ENOTDIR;
	else if (!dir && (ip->d.mode & S_IFMT) == S_IFDIR)
		err = -EISDIR;
	else if (dir && !dirempty(ip))
		err = -ENOTEMPTY;
	if (!err && REMOTE(dp->dev)) {
		err = rfsunlink(dp, name, ip->d.mode);
		goto done;
	}
	if (!err) {
		memset(&de, 0, sizeof de);
		if (writei(dp, kpa(&de), off, sizeof de) != sizeof de)
			err = -EIO;
	}
	if (!err) {
		if (dir) {
			ip->d.nlink = 0;
			dp->d.nlink--;
			iupdate(dp);
		} else
			ip->d.nlink--;
		iupdate(ip);
	}
done:
	iunlock(ip);
	iput(ip);
out:
	iunlock(dp);
	iput(dp);
	return err;
}
static long s_unlink(u16 *a) { return remove(a[0], 0); }
static long s_rmdir(u16 *a) { return remove(a[0], 1); }

static int mknode(u16 upath, u16 mode, u16 rdev)
{
	char path[PATH_MAX];
	struct inode *ip;
	int err;
	if ((err = ustr(path, upath, sizeof path)) < 0)
		return err;
	if (!(ip = create(path, mode, rdev, 1, &err)))
		return err;
	iunlock(ip);
	iput(ip);
	return 0;
}
static long s_mkdir(u16 *a)
{
	return mknode(a[0], S_IFDIR | (a[1] & 01777 & ~cur->umask), 0);
}
static long s_mknod(u16 *a)
{
	if (cur->euid)
		return -EPERM;
	return mknode(a[0], S_IFCHR | (a[1] & 0777), a[2]);
}

static long s_chdir(u16 *a)
{
	char path[PATH_MAX];
	struct inode *ip;
	int err;
	if ((err = ustr(path, a[0], sizeof path)) < 0)
		return err;
	if (!(ip = namei(path, &err)))
		return err;
	ilock(ip);
	err = (ip->d.mode & S_IFMT) != S_IFDIR ? -ENOTDIR : access(ip, 1);
	iunlock(ip);
	if (err) {
		iput(ip);
		return err;
	}
	iput(cur->cwd);
	cur->cwd = ip;
	return 0;
}

static struct inode *owned(u16 upath, int rootonly, int *err)
{
	char path[PATH_MAX];
	struct inode *ip;
	if ((*err = ustr(path, upath, sizeof path)) < 0)
		return 0;
	if (!(ip = namei(path, err)))
		return 0;
	ilock(ip);
	if (rootonly ? cur->euid != 0 : !owner(ip)) {
		iunlock(ip);
		iput(ip);
		*err = -EPERM;
		return 0;
	}
	return ip;
}
/* An inode from owned(), changed: written and let go. */
static long changed(struct inode *ip)
{
	iupdate(ip);
	iunlock(ip);
	iput(ip);
	return 0;
}
static long s_chmod(u16 *a)
{
	int err;
	struct inode *ip = owned(a[0], 0, &err);
	if (!ip)
		return err;
	ip->d.mode = (ip->d.mode & S_IFMT) | (a[1] & 07777);
	/* only members may make a file set-gid */
	if (cur->euid && cur->egid != ip->d.gid)
		ip->d.mode &= ~S_ISGID;
	return changed(ip);
}
static long s_chown(u16 *a)
{
	int err;
	struct inode *ip = owned(a[0], 1, &err);
	if (!ip)
		return err;
	ip->d.uid = a[1];
	ip->d.gid = a[2];
	ip->d.mode &= ~(S_ISUID | S_ISGID);
	return changed(ip);
}
/* (path, long): when it was last modified */
static long s_utime(u16 *a)
{
	int err;
	struct inode *ip = owned(a[0], 0, &err);
	if (!ip)
		return err;
	ip->d.mtime = (u32)a[1] << 16 | a[2];
	return changed(ip);
}

static int statout(struct inode *ip, u16 va)
{
	struct stat st;
	memset(&st, 0, sizeof st);
	ilock(ip);
	st.st_dev = ip->dev;
	st.st_ino = ip->ino;
	st.st_mode = ip->d.mode;
	st.st_nlink = ip->d.nlink;
	st.st_uid = ip->d.uid;
	st.st_gid = ip->d.gid;
	st.st_size = ip->d.size;
	st.st_mtime = ip->d.mtime;
	if ((ip->d.mode & S_IFMT) == S_IFCHR)
		st.st_rdev = (u16)ip->d.addr[0];
	iunlock(ip);
	return copyout(va, &st, sizeof st);
}
static long s_stat(u16 *a)
{
	char path[PATH_MAX];
	struct inode *ip;
	int err;
	if ((err = ustr(path, a[0], sizeof path)) < 0)
		return err;
	if (!(ip = namei(path, &err)))
		return err;
	err = statout(ip, a[1]);
	iput(ip);
	return err;
}
static long s_fstat(u16 *a)
{
	struct file *f = getf(a[0]);
	if (!f)
		return -EBADF;
	return f->ip ? statout(f->ip, a[1]) : -EINVAL;
}

static long s_lseek(u16 *a)
{
	struct file *f = getf(a[0]);
	long off = (long)((u32)a[1] << 16 | a[2]);
	if (!f)
		return -EBADF;
	if (!f->ip || ((f->ip->d.mode & S_IFMT) == S_IFCHR && (u16)f->ip->d.addr[0] >> 8 != 3))
		return -EINVAL;
	if (a[3] == 1)
		off += f->off;
	else if (a[3] == 2)
		off += (f->ip->d.mode & S_IFMT) == S_IFCHR ?
			disksize(diskno((u16)f->ip->d.addr[0] & 0377)) << 9 : f->ip->d.size;
	else if (a[3])
		return -EINVAL;
	if (off < 0)
		return -EINVAL;
	f->off = off;
	return off;
}

static long s_time(u16 *a)
{
	u16 s = spl(0340);
	u32 t = now;
	(void)a;
	spl(s);
	return t;
}
static long s_stime(u16 *a)
{
	u16 s;
	if (cur->euid)
		return -EPERM;
	s = spl(0340);
	now = (u32)a[0] << 16 | a[1];
	spl(s);
	return 0;
}

static long s_sethz(u16 *a)
{
	if (cur->euid)
		return -EPERM;
	if (a[0] != 50 && a[0] != 60)
		return -EINVAL;
	if (a[0] != mach.hz)
		printf("\nclock: the line clock is %u Hz\n", a[0]);
	mach.hz = a[0];
	return 0;
}

static long s_getpid(u16 *a) { (void)a; return cur->pid; }
static long s_getppid(u16 *a) { (void)a; return cur->ppid; }
static long s_getuid(u16 *a) { (void)a; return cur->uid; }
static long s_geteuid(u16 *a) { (void)a; return cur->euid; }
static long s_getgid(u16 *a) { (void)a; return cur->gid; }
static long s_setuid(u16 *a)
{
	if (cur->euid && a[0] != cur->uid)
		return -EPERM;
	if (!cur->euid)
		cur->uid = a[0];
	cur->euid = a[0];
	return 0;
}
static long s_setgid(u16 *a)
{
	if (cur->euid && a[0] != cur->gid)
		return -EPERM;
	if (!cur->euid)
		cur->gid = a[0];
	cur->egid = a[0];
	return 0;
}
static long s_umask(u16 *a)
{
	u16 o = cur->umask;
	cur->umask = a[0] & 0777;
	return o;
}
static long s_setpgrp(u16 *a)
{
	(void)a;
	ttyrelease(cur);
	cur->pgrp = cur->pid;
	cur->tty = 0;
	return cur->pgrp;
}

static long s_alarm(u16 *a)
{
	u16 s = spl(0340), o = cur->alarm;
	cur->alarm = a[0];
	spl(s);
	return o;
}
static long s_pause(u16 *a)
{
	(void)a;
	while (sleep(&cur->alarm, 1) == 0)
		;
	return -EINTR;
}
static long s_sleep(u16 *a)
{
	u16 s = spl(0340);
	u16 left = a[0];
	int r = 0;
	/* counts clock seconds, so stime cannot disturb it */
	while (left && (r = sleep(&now, 1)) == 0)
		left--;
	spl(s);
	return r ? -EINTR : 0;
}
static long s_sync(u16 *a) { (void)a; bflush(-1); return 0; }

static long s_kill(u16 *a)
{
	struct proc *p;
	int pid = (int)a[0], n = 0, denied = 0;
	if (a[1] >= NSIG)
		return -EINVAL;
	if (pid == 0 || pid == -1)
		return -EINVAL;
	for (p = proc; p < proc + NPROC; p++) {
		if (p->state == P_FREE || p->state == P_ZOMBIE)
			continue;
		if (pid > 0 ? p->pid != (u16)pid : p->pgrp != (u16)-pid)
			continue;
		if (cur->euid && cur->euid != p->uid) {
			denied = 1;
			continue;
		}
		n++;
		if (a[1])
			psignal(p, a[1]);
	}
	return n ? 0 : denied ? -EPERM : -ESRCH;
}

static long s_ssig(u16 *a)
{
	u16 o, s;
	if (a[0] == 0 || a[0] >= NSIG || a[0] == SIGKILL)
		return -EINVAL;
	s = spl(0340);
	o = cur->sighand[a[0]];
	cur->sighand[a[0]] = a[1];
	if (a[1] == 1)
		cur->sigpend &= ~(1u << a[0]);
	spl(s);
	return o;
}

static int ttyof(u16 fd)
{
	struct file *f = getf(fd);
	if (!f || !f->ip || (f->ip->d.mode & S_IFMT) != S_IFCHR ||
	    (u16)f->ip->d.addr[0] >> 8 != 1)
		return -ENOTTY;
	return (u16)f->ip->d.addr[0] & 0377;
}
static long s_gtty(u16 *a)
{
	int t = ttyof(a[0]);
	return t < 0 ? t : ttyctl(t, 0, 0);
}
static long s_stty(u16 *a)
{
	int t = ttyof(a[0]);
	return t < 0 ? t : ttyctl(t, 1, a[1]);
}

static long s_nice(u16 *a)
{
	int n = (int)a[0];
	if (n < 0 && cur->euid)
		return -EPERM;
	n += cur->nice;
	cur->nice = n < 0 ? 0 : n > 7 ? 7 : n;
	return cur->nice;
}

static long s_getproc(u16 *a)
{
	struct pinfo pi;
	struct proc *p;
	if (a[0] >= NPROC)
		return -EINVAL;
	p = &proc[a[0]];
	memset(&pi, 0, sizeof pi);
	if ((pi.state = p->state) != P_FREE) {
		pi.pid = p->pid;
		pi.ppid = p->ppid;
		pi.pgrp = p->pgrp;
		pi.uid = p->uid;
		pi.tty = p->tty;
		if (p->state != P_ZOMBIE) {
			pi.kbytes = (p->text->size + p->dsize + CLICKS(USTKSZ)) >> 4;
			pi.tkb = (p->text->size + 15) >> 4;
			pi.dkb = (p->dsize + 15) >> 4;
			pi.skb = USTKSZ / 1024;
		}
		pi.ticks = p->ticks;
		memcpy(pi.comm, p->comm, DIRSIZ);
	}
	return copyout(a[1], &pi, sizeof pi);
}

static long s_machinfo(u16 *a)
{
	return copyout(a[0], &mach, sizeof mach);
}

static long s_getmem(u16 *a)
{
	struct minfo m;
	memset(&m, 0, sizeof m);
	meminfo(&m);
	binfo(&m);
	procinfo(&m);
	fileinfo(&m);
	inodeinfo(&m);
	return copyout(a[0], &m, sizeof m);
}

static long s_mount(u16 *a)
{
	char path[PATH_MAX], name[32];
	struct inode *ip;
	u16 rdev;
	int err;

	if (cur->euid)
		return -EPERM;
	if ((err = ustr(path, a[0], sizeof path)) < 0)
		return err;
	if (!(ip = namei(path, &err)))
		return err;
	ilock(ip);
	rdev = (ip->d.mode & S_IFMT) == S_IFCHR ? (u16)ip->d.addr[0] : 0;
	iunlock(ip);
	iput(ip);
	if (rdev >> 8 != 3 || (rdev & 0377) >= NDISK - 1)
		return -ENODEV;
	memset(name, 0, sizeof name);
	if ((err = ustr(name, a[1], sizeof name)) < 0)
		return err;
	if (name[0] != '/')
		return -EINVAL;
	if (!(ip = namei(name, &err)))
		return err;
	ilock(ip);
	err = (ip->d.mode & S_IFMT) != S_IFDIR ? -ENOTDIR : 0;
	iunlock(ip);
	if (!err)
		err = fsmount((rdev & 0377) + 1, ip, name);
	if (err)
		iput(ip);
	return err;
}
/* rfsmount(dir, from): mount a file server's files on dir, which must be
 * a full path; the server's channel. */
static long s_rfsmount(u16 *a)
{
	char dir[32], from[48];
	struct inode *ip;
	struct file *f;
	int err, fd;

	if (cur->euid)
		return -EPERM;
	memset(dir, 0, sizeof dir);
	memset(from, 0, sizeof from);
	if ((err = ustr(dir, a[0], sizeof dir)) < 0 || (err = ustr(from, a[1], sizeof from)) < 0)
		return err;
	if (dir[0] != '/')
		return -EINVAL;
	if (!(ip = namei(dir, &err)))
		return err;
	ilock(ip);
	err = (ip->d.mode & S_IFMT) != S_IFDIR ? -ENOTDIR : 0;
	iunlock(ip);
	if (!err)
		err = rfsmount(ip, dir, from, &f);
	if (err) {
		iput(ip);
		return err;
	}
	if ((fd = fdalloc(f)) < 0)
		fclose(f);		/* and so unmounts */
	return fd;
}

/* Units: the disks but the root, then the remote mounts. */
static long s_umount(u16 *a)
{
	if (cur->euid)
		return -EPERM;
	if (a[0] < NDISK - 1)
		return fsumount(a[0] + 1);
	return a[0] < NDISK - 1 + NRFS ? rfsumount(a[0] + 1) : -EINVAL;
}
static long s_getmnt(u16 *a)
{
	struct mnt m;
	if (a[0] >= NDISK - 1 + NRFS)
		return -EINVAL;
	if (a[0] < NDISK - 1)
		mntinfo(a[0] + 1, &m);
	else
		rfsinfo(a[0] + 1, &m);
	return copyout(a[1], &m, sizeof m);
}

static long s_getdf(u16 *a)
{
	struct dfree d;
	int err;
	if (a[0] >= NDISK)
		return -EINVAL;
	if ((err = dfinfo(a[0], &d)))
		return err;
	return copyout(a[1], &d, sizeof d);
}

static long s_modload(u16 *a)
{
	char path[PATH_MAX];
	int err;
	if (cur->euid)
		return -EPERM;
	if ((err = ustr(path, a[0], sizeof path)) < 0)
		return err;
	return modload(path);
}
static long s_modunload(u16 *a) { (void)a; return cur->euid ? -EPERM : modunload(); }
static long s_getmod(u16 *a)
{
	struct modinfo m;
	int err = modstat(&m);
	return err ? err : copyout(a[0], &m, sizeof m);
}

/* Stop every process but this one and put the disks away. */
static int stop(void)
{
	if (cur->euid)
		return -EPERM;
	if (halting)
		return -EBUSY;
	if (quiesce())
		fsclean();
	else
		printf("\nhalt: a process will not stop; the disk will be checked at boot\n");
	bflush(-1);
	rpwait();
	rlwait();
	rkwait();
	tuwait();
	return 0;
}

static void __attribute__((noreturn)) halted(void)
{
	spl(0340);
	printf("\nsystem halted\n");
	for (;;)
		cpuhalt();
}

static long s_halt(u16 *a)
{
	int err = stop();
	(void)a;
	if (err)
		return err;
	halted();
}

/* Read the second-stage loader (blocks 1-14) off the boot disk again and
 * start it, as the boot block did: no ROM is needed. */
static long s_reboot(u16 *a)
{
	struct buf *b;
	u16 click, i;
	int err = stop();

	(void)a;
	if (err)
		return err;
	if (!(click = memalloc(14 * (BLK / 64))))
		halted();
	for (i = 0; i < 14; i++) {
		b = bread(rootdev, (u32)(i + 1) - FSBASE);
		if (badbuf(b))
			halted();
		pcopy(CPA(click) + (u32)i * BLK, CPA(b->click), BLK);
		brelse(b);
	}
	printf("\nrebooting\n");
	spl(0340);
	cpuboot(click, rootdev);
	halted();
}

static long (*const sysent[NSYSCALL])(u16 *) = {
	0, s_exit, s_fork, s_read, s_write, s_open, s_close, s_wait, s_link,
	s_unlink, s_exec, s_chdir, s_time, s_stime, s_mknod, s_chmod, s_chown,
	s_brk, s_stat, s_fstat, s_lseek, s_getpid, s_getppid, s_getuid,
	s_geteuid, s_getgid, s_setuid, s_setgid, s_alarm, s_pause, s_sleep,
	s_sync, s_kill, s_dup, s_dup2, s_pipe, s_ssig, s_gtty, s_stty, s_umask,
	s_mkdir, s_rmdir, s_setpgrp, s_getproc, s_halt,
	s_getmem, s_mount, s_umount, s_getmnt,
	s_execve, s_getdf, s_modload, s_modunload, s_getmod,
	s_kpoll, s_fcntl, s_sock, s_clock, s_machinfo, s_rfsmount, s_nice,
	s_waitnb, s_sethz, s_reboot, s_utime,
};

void syscall(struct frame *f)
{
	u16 a[6], va = f->usp + 2, n = sizeof a;
	long r = -EINVAL;
	u16 no = f->r0;

	if (!cur->cwd) {		/* first call of process 1 */
		fsinit();
		cur->cwd = iget(rootdev, 1);
	}
	FRAME = f;
	if (f->usp & 1)
		r = -EFAULT;
	else {
		/* The arguments are nearly always wholly inside the stack
		 * page, which is always mapped: read them straight from user
		 * space instead of translating and copying through windows. */
		if (va >= USTACK && va <= 0200000u - sizeof a)
			ufetch6(a, va);
		else {
			memset(a, 0, sizeof a);
			if (va >= (u16)-sizeof a)	/* may abut the stack top */
				n = 0 - va;
			if (copyin(a, va, n) < 0)
				n = 0;
			if (!n)
				goto fault;
		}
		if (no < NSYSCALL && sysent[no])
			r = sysent[no](a);
	}
	goto done;
fault:
	r = -EFAULT;
done:
	if (r < 0) {
		f->r0 = (u16)-r;
		f->ps |= 1;
	} else {
		f->ps &= ~1;
		f->r0 = (u16)r;
		if (no == SYS_lseek || no == SYS_ktime) {	/* 32-bit */
			f->r0 = (u16)(r >> 16);
			f->r1 = (u16)r;
		}
	}
}
