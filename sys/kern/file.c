/**
 * @file file.c
 * @brief Open files and pipes.
 */
#include "kernel.h"

#define MAXIO 30720u	/* counts must fit a positive int */

static struct file file[NFILE];
static struct pipe pipes[NPIPE];
u8 selwait, seltimed;
u16 seldue;

/** @brief Take a free slot from the system file table, zeroed, ref 1.  0 if full. */
struct file *falloc(void)
{
	struct file *f;
	for (f = file; f < file + NFILE; f++)
		if (!f->ref) {
			memset(f, 0, sizeof *f);
			f->ref = 1;
			return f;
		}
	return 0;
}

/** @brief Drop a reference; the last one tears down whatever the file was. */
void fclose(struct file *f)
{
	struct pipe *p;
	struct inode *ip;
	if (--f->ref)
		return;
	if (f->mode & F_RFS) {
		rfsclose(f);
		return;
	}
	if (f->mode & F_TU) {
		tuclose(f);
		return;
	}
	ip = f->ip;
	p = f->mode & (F_SOCK | F_SOCKCTL) ? 0 : f->pipe;
	if (f->mode & F_SOCK)
		sockclose(f->sock);
	if (f->mode & F_SOCKCTL)
		sockserverclose(f);
	if (p) {
		if (f->mode & 1)
			p->readers--;
		else
			p->writers--;
		wakeup(p);
		if (!p->readers && !p->writers) {
			memfree(p->click, PIPSIZ / 64);
			p->used = 0;
		}
	}
	if (f->mode & F_NET)
		netclose(f);
	if (f->mode & F_PTY)
		ptyclose(f->gen);
	if (ip) {
		/* a pack may be removed once it is closed */
		if (f->mode & 2 && (ip->d.mode & S_IFMT) == S_IFCHR && (u16)ip->d.addr[0] >> 8 == 3) {
			int d = diskno((u16)ip->d.addr[0] & 0377);
			if (d < NDISK && !fsbusy(d))
				bflush(d);
			else if (d < NDISK && fixable(d))
				fsreload();
		}
		iput(ip);
	}
}

/**
 * @brief Make a pipe: a PIPSIZ ring buffer and a read and a write file.
 * @return 0, -ENFILE or -ENOMEM
 */
int mkpipe(struct file **r, struct file **w)
{
	struct pipe *p;
	for (p = pipes; p < pipes + NPIPE && p->used; p++)
		;
	if (p == pipes + NPIPE || !(*r = falloc()))
		return -ENFILE;
	if (!(*w = falloc())) {
		(*r)->ref = 0;
		return -ENFILE;
	}
	if (!(p->click = memalloc(PIPSIZ / 64))) {
		(*r)->ref = (*w)->ref = 0;
		return -ENOMEM;
	}
	p->used = p->readers = p->writers = 1;
	p->rd = p->count = 0;
	(*r)->pipe = (*w)->pipe = p;
	(*r)->mode = 1;
	(*w)->mode = 2;
	return 0;
}

static int piperead(struct pipe *p, u32 pa, u16 n, int nb)
{
	u16 done = 0, k;
	while (!p->count) {
		if (!p->writers)
			return 0;
		if (nb)
			return -EAGAIN;
		if (sleep(p, 1) < 0)
			return -EINTR;
	}
	while (done < n && p->count) {
		k = PIPSIZ - p->rd;
		if (k > p->count)
			k = p->count;
		if (k > n - done)
			k = n - done;
		pcopy(pa + done, CPA(p->click) + p->rd, k);
		p->rd = (p->rd + k) & (PIPSIZ - 1);
		p->count -= k;
		done += k;
	}
	wakeup(p);
	return done;
}

static int pipewrite(struct pipe *p, u32 pa, u16 n, int nb)
{
	u16 done = 0, k, wr;
	while (done < n) {
		if (!p->readers) {
			psignal(cur, SIGPIPE);
			return -EPIPE;
		}
		if (p->count == PIPSIZ) {
			if (nb)
				return done ? (int)done : -EAGAIN;
			if (sleep(p, 1) < 0)
				return done ? (int)done : -EINTR;
			continue;
		}
		wr = (p->rd + p->count) & (PIPSIZ - 1);
		k = PIPSIZ - p->count;
		if (k > PIPSIZ - wr)
			k = PIPSIZ - wr;
		if (k > n - done)
			k = n - done;
		pcopy(CPA(p->click) + wr, pa + done, k);
		p->count += k;
		done += k;
		wakeup(p);
	}
	return done;
}

/**
 * @brief read(2) on any kind of open file.
 * @param va  user buffer
 * @return bytes read, 0 at end of file, or -errno
 */
int fileread(struct file *f, u16 va, u16 n)
{
	u32 pa;
	u16 dev;
	int r;
	if (n > MAXIO)
		n = MAXIO;
	if (!(f->mode & 1))
		return -EBADF;
	if (!(pa = upa(va, n)))
		return -EFAULT;
	if (!n)
		return 0;
	if (f->mode & F_RFS)
		return rfsread(f, pa, n);
	if (f->mode & F_TU)
		return turead(f, pa, n);
	if (f->mode & F_SOCK)
		return sockread(f, pa, n, 0);
	if (f->mode & F_SOCKCTL)
		return -EINVAL;
	if (f->pipe)
		return piperead(f->pipe, pa, n, f->mode & F_NONBLOCK);
	if ((f->ip->d.mode & S_IFMT) == S_IFCHR) {
		dev = (u16)f->ip->d.addr[0];
		if (dev >> 8 == 3) {
			if ((r = rawio(diskno(dev & 0377), pa, f->off, n, 0)) > 0)
				f->off += r;
			return r;
		}
		if (dev >> 8 == 4) {
			if (f->mode & F_NONBLOCK && !netready(f))
				return -EAGAIN;
			return netread(f, pa, n);
		}
		if (dev >> 8 == 5)
			return ptyread(f->gen, pa, n);
		if (dev >> 8 == 2)
			return devmem(dev & 0377, pa, n);
		return dev >> 8 == 1 ? ttyread(dev & 0377, f, pa, n) : 0;
	}
	ilock(f->ip);
	r = readi(f->ip, pa, f->off, n);
	if (r > 0)
		f->off += r;
	iunlock(f->ip);
	return r;
}

/** @brief write(2) on any kind of open file.  See fileread(). */
int filewrite(struct file *f, u16 va, u16 n)
{
	u32 pa;
	u16 dev;
	int r;
	if (n > MAXIO)
		n = MAXIO;
	if (!(f->mode & 2))
		return -EBADF;
	if (!(pa = upa(va, n)))
		return -EFAULT;
	if (!n)
		return 0;
	if (f->mode & F_RFS)
		return rfswrite(f, pa, n);
	if (f->mode & F_TU)
		return tuwrite(f, pa, n);
	if (f->mode & F_SOCK)
		return sockwrite(f, pa, n, 0);
	if (f->mode & F_SOCKCTL)
		return -EINVAL;
	if (f->pipe)
		return pipewrite(f->pipe, pa, n, f->mode & F_NONBLOCK);
	if ((f->ip->d.mode & S_IFMT) == S_IFCHR) {
		dev = (u16)f->ip->d.addr[0];
		if (dev >> 8 == 3) {
			if ((r = rawio(diskno(dev & 0377), pa, f->off, n, 1)) > 0)
				f->off += r;
			return r;
		}
		if (dev >> 8 == 4)
			return netwrite(pa, n);
		if (dev >> 8 == 5)
			return ptywrite(f->gen, pa, n);
		if (dev >> 8 == 2)
			return (dev & 0377) == 4 ? crywrite(pa, n) : (dev & 0377) >= 2 ? rndwrite(pa, n) : (int)n;
		return dev >> 8 == 1 ? ttywrite(dev & 0377, f, pa, n) : (int)n;
	}
	ilock(f->ip);
	if (cur->euid)
		f->ip->d.mode &= ~(S_ISUID | S_ISGID);
	if (f->mode & 4)
		f->off = f->ip->d.size;
	r = writei(f->ip, pa, f->off, n);
	if (r > 0)
		f->off += r;
	iunlock(f->ip);
	return r;
}

/**
 * @brief What poll may report for f right now (POLLIN, POLLOUT, ...).
 * @note  Called at spl 7, so it must not sleep.
 */
int filepoll(struct file *f)
{
	struct pipe *p;
	u16 dev;
	if (f->mode & F_RFS)
		return 0;
	if (f->mode & F_SOCK)
		return sockpoll(f);
	if (f->mode & F_SOCKCTL)
		return sockctlpoll(f);
	if ((p = f->pipe)) {
		if (f->mode & 1)
			return (p->count || !p->writers ? POLLIN : 0) | (p->writers ? 0 : POLLHUP);
		return p->readers ? (p->count < PIPSIZ ? POLLOUT : 0) : POLLOUT | POLLERR;
	}
	if ((f->ip->d.mode & S_IFMT) == S_IFCHR) {
		dev = (u16)f->ip->d.addr[0];
		if (dev >> 8 == 1)
			return ttypoll(dev & 0377, f);
		if (dev >> 8 == 4)
			return netready(f) ? POLLIN | POLLOUT : POLLOUT;
		if (dev >> 8 == 5)
			return ptypoll(f->gen);
	}
	return POLLIN | POLLOUT;
}

/**
 * @brief The wakeup channels that can change what filepoll(f) says, as SELBITs.
 *
 * What is not known to be a waiter gets them all: slower, never stuck.
 */
u16 pollmask(struct file *f)
{
	struct pipe *p;
	u16 dev;
	if (f->mode & F_RFS)
		return SELALL;
	if (f->mode & F_SOCK)
		return SELBIT(f->sock);
	if (f->mode & F_SOCKCTL)
		return sockctlmask(f);
	if ((p = f->pipe))
		return SELBIT(p);
	if ((f->ip->d.mode & S_IFMT) == S_IFCHR) {
		dev = (u16)f->ip->d.addr[0];
		if (dev >> 8 == 1)
			return ttymask(dev & 0377);
		if (dev >> 8 == 4)
			return SELBIT(&ptyout);
		if (dev >> 8 == 5)
			return ttymask(PTY0 + f->gen);
	}
	return SELALL;
}

void fileinfo(struct minfo *m)
{
	struct file *f;
	m->nfile = NFILE;
	for (f = file; f < file + NFILE; f++)
		m->files += f->ref != 0;
}
