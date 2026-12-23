/**
 * @file proc.c
 * @brief Processes: scheduling, sleep/wakeup, signals, fork/exec/exit/wait.
 */
#include "kernel.h"

#define KDSA6 (*(volatile u16 *)0172374)
#define KTOP 0160000u
#define UFP (&U.fp)	/* the current process's FP11 registers */

struct proc proc[NPROC], *cur;
u8 nproc_hi;
static struct text text[NTEXT];
static u16 schedsp, schedseg, lastpid;
u8 resched;
u8 halting;
static struct proc *only;	/* at halt: the one process still run */

/* ---- scheduling ---- */

/**
 * @brief Give up the CPU; the caller has already set cur->state.
 *
 * Switches to the scheduler's stack, so it returns when something has made
 * this process runnable again and the scheduler has picked it.  The FP11
 * state, if there is one, is saved and restored around the switch.
 */
void sched(void)
{
	u16 s = spl(0340);
	/* What this process left the others, unless it only waits for a disk:
	 * that is no sign it has finished writing.  The clock delivers those. */
	if (sockpend && !(cur->state == P_SLEEP && !cur->intr))
		sockflush();
	if (mach.fpu)
		fpsave(UFP);
	swtch(&cur->ksp, schedsp, schedseg);
	if (mach.fpu)
		fprestore(UFP);
	spl(s);
}

/**
 * @brief The scheduler loop.  Runs on its own stack and never returns.
 *
 * Picks the runnable process with the lowest pri + nice.  Ties go round
 * robin: the scan starts after whoever ran last.  When nothing is runnable
 * the CPU waits for an interrupt.
 */
u32 nswitch;			/* to another process: mem */

void scheduler(void)
{
	static int rr;
	static struct proc *last;	/* run last: a change is a switch */
	int i, best, bp, e;

	schedseg = KDSA6;
	for (;;) {
		spl(0340);
		resched = 0;
		/* The runnable process with the lowest pri + nice; those equal
		 * take turns, the scan starting after the last one run. */
		for (best = -1, bp = 99, i = 0; i < nproc_hi; i++) {
			if (++rr >= nproc_hi)
				rr = 0;
			if (proc[rr].state == P_RUN && (!only || only == &proc[rr]) &&
			    (e = proc[rr].pri + proc[rr].nice) < bp) {
				best = rr;
				if (!(bp = e))
					break;
			}
		}
		if (best < 0) {
			spl(0);
			/* Only wake() or psignal() can change the answer, and
			 * both set resched.  Scanning again after every other
			 * interrupt would keep the next one waiting: long
			 * enough for a KL11 to lose a character.  One that
			 * gets in just before the wait is seen at the next
			 * tick. */
			while (!resched)
				cpuwait();
			continue;
		}
		rr = best;
		cur = &proc[rr];
		if (cur != last)
			nswitch++;
		last = cur;
		if (segown != cur)
			usegs(cur);
		swtch(&schedsp, cur->ksp, cur->kstk - KSTKCL);
		cur = 0;
		spl(0);
	}
}

/**
 * @brief Sleep on a channel until wakeup(chan).
 * @param chan  any address; only compared, never dereferenced
 * @param intr  non-zero if a signal may cut the sleep short
 * @return 0 normally, -1 if interrupted by a signal (intr only)
 *
 * Callers loop and recheck their condition; a wakeup only means "look again".
 */
int sleep(const void *chan, int intr)
{
	u16 s = spl(0340);
	int r = 0;

	if (intr && issig())
		r = -1;
	else {
		cur->chan = chan;
		cur->intr = intr != 0;
		cur->state = P_SLEEP;
		sched();
		cur->chan = 0;
		if (intr && issig())
			r = -1;
	}
	spl(s);
	return r;
}

/* A process polling is woken by the channels of the files it polls (see
 * SELBIT in kernel.h), by &selwait, a deadline, and by &now, once a second in
 * case a file's channel is missing from its mask.  wakeup_io is for disk and
 * buffer events, which a poll cannot wait on. */
static void wake(const void *chan, int polled)
{
	struct proc *p;
	u16 s = spl(0340);
	for (p = proc; p < proc + nproc_hi; p++) {
		if (p->state != P_SLEEP)
			continue;
		if (p->poll ? polled && (chan == &selwait || chan == &now ||
					 ((u16)p->chan & SELBIT(chan))) : p->chan == chan) {
			p->state = P_RUN;
			p->pri = 0;	/* it slept, so it is likely to again */
			resched = 1;
		}
	}
	spl(s);
}

/** @brief Wake everything asleep on chan, and pollers whose mask has it. */
void wakeup(const void *chan) { wake(chan, 1); }
/** @brief wakeup() for disk and buffer events; pollers cannot be waiting on those. */
void wakeup_io(const void *chan) { wake(chan, 0); }

/* ---- signals ---- */

/**
 * @brief Post a signal to a process.
 *
 * Ignored signals are dropped here rather than at delivery, except SIGKILL,
 * and init never dies from one it has not caught.  An interruptible sleeper
 * is made runnable so it notices.
 */
void psignal(struct proc *p, int sig)
{
	u16 s;
	if (p->state == P_FREE || p->state == P_ZOMBIE)
		return;
	if (p->pid == 1 && p->sighand[sig] == 0)	/* init survives */
		return;
	if (p->sighand[sig] == 1 && sig != SIGKILL)
		return;
	s = spl(0340);
	p->sigpend |= 1u << sig;
	if (p->state == P_SLEEP && p->intr) {
		p->state = P_RUN;
		p->pri = 0;
		resched = 1;
	}
	spl(s);
}

/** @brief psignal() to every process in a process group. */
void pgsignal(u16 pgrp, int sig)
{
	struct proc *p;
	if (pgrp)
		for (p = proc; p < proc + NPROC; p++)
			if (p->state != P_FREE && p->pgrp == pgrp)
				psignal(p, sig);
}

int issig(void)
{
	return cur->sigpend != 0;
}

/**
 * @brief Deliver pending signals on the way back to user mode.
 *
 * A caught signal pushes three words (signo, pc, ps) on the user stack and
 * points the frame at the handler; the handler returns through them.
 * A default action is exit(sig), so the wait status is the signal number.
 */
void dosig(struct frame *f)
{
	int sig;
	u16 s, h, w[3];

	while (cur->sigpend) {
		for (sig = 1; !(cur->sigpend & 1u << sig); sig++)
			;
		s = spl(0340);
		cur->sigpend &= ~(1u << sig);
		spl(s);
		h = sig == SIGKILL ? 0 : cur->sighand[sig];
		if (h == 1)
			continue;
		if (h == 0)
			exit(sig);
		w[0] = sig;
		w[1] = f->pc;
		w[2] = f->ps;
		f->usp -= 6;
		if (f->usp & 1 || copyout(f->usp, w, 6) < 0)
			exit(SIGSEGV);
		f->pc = h;
	}
}

int nlive(void)
{
	struct proc *p;
	int n = 0;
	for (p = proc; p < proc + NPROC; p++)
		n += p->state != P_FREE && p->state != P_ZOMBIE;
	return n;
}

/**
 * @brief Before halting: kill everything but init, and stop init between
 *        system calls.
 * @return 1 when quiet, 0 if something is still busy after 10 seconds.
 *
 * A process whose last sleep was interruptible is not in the middle of
 * changing a disk.
 */
int quiesce(void)
{
	struct proc *p;
	int t, busy;

	halting = 1;		/* no more forks */
	for (t = 0; t < 10; t++) {
		busy = 0;
		for (p = proc; p < proc + NPROC; p++)
			if (p != cur && p->state != P_FREE && p->state != P_ZOMBIE) {
				if (p->pid != 1)
					psignal(p, SIGKILL);
				if (p->pid != 1 || !p->intr)
					busy = 1;
			}
		if (!busy) {
			only = cur;
			return 1;
		}
		sleep(&now, 0);
	}
	return 0;
}

/* ---- text segments ---- */

static void textfree(struct text *t)
{
	struct inode *ip;
	if (t && --t->ref == 0) {
		memfree(t->click, t->size);
		ip = t->ip;
		t->ip = 0;	/* slot is reusable once iput sleeps */
		ip->text = 0;
		iput(ip);
	}
}

/* readi of a whole program segment, which may be larger than an int. */
static __attribute__((noinline)) int readall(struct inode *ip, u32 pa, u32 off, u32 n)
{
	u16 k;
	while (n) {
		k = n > 16384 ? 16384 : n;
		if (readi(ip, pa, off, k) != (int)k)
			return -1;
		pa += k;
		off += k;
		n -= k;
	}
	return 0;
}

/* Find or load the shared text of locked inode ip: size bytes from foff in
 * the file.  An overlaid program's, with n overlays, ends with one click
 * more for tab[]: tab[0] the base's clicks, tab[k] where overlay k ends. */
static struct text *textget(struct inode *ip, u32 size, u16 foff, u16 *tab, u16 n, int *err)
{
	struct text *t, *f = 0;
	u16 c;

	for (t = text; t < text + NTEXT; t++) {
		if (t->ref && t->ip == ip) {
			t->ref++;
			return t;
		}
		if (!t->ref)
			f = t;
	}
	*err = -ENOMEM;
	if (!f)
		return 0;
	f->size = c = CLICKS(size) + (n != 0);
	f->nov = n;
	f->base = tab[0];
	f->ovpage = (tab[0] + 127) >> 7;
	f->click = memalloc(c);
	if (!f->click)
		return 0;
	f->ref = 1;		/* claim before sleeping in readi */
	f->ip = ip;
	if (n)
		pcopy(CPA(f->click + c - 1), kpa(tab), 2 * (n + 1));
	if (readall(ip, CPA(f->click), foff, size)) {
		f->ref = 0;
		f->ip = 0;
		memfree(f->click, f->size);
		*err = -ENOEXEC;
		return 0;
	}
	idup(ip);
	ip->text = 1;
	return f;
}

/* ---- fork, exec, exit, wait ---- */

static struct proc *palloc(void)
{
	struct proc *p, *q;

	for (p = proc; p < proc + NPROC; p++)
		if (p->state == P_FREE)
			goto found;
	return 0;
found:
	memset(p, 0, sizeof *p);
	segown = 0;		/* the slot may have held another process */
	if (p - proc >= nproc_hi)
		nproc_hi = p - proc + 1;
	p->kstk = memalloc(KSTKCL);
	if (!p->kstk)
		return 0;
again:
	if (++lastpid > 30000)
		lastpid = 2;
	for (q = proc; q < proc + NPROC; q++)
		if (q->state != P_FREE && (q->pid == lastpid || q->pgrp == lastpid))
			goto again;
	p->pid = lastpid;
	p->state = P_NEW;
	return p;
}

/* Build the new kernel stack: user frame on top, switch context below, so the
 * first swtch() into p "returns" to forkret and then out to user mode. */
static void kstart(struct proc *p, struct frame *f)
{
	u16 ctx[5];
	u32 top = CPA(p->kstk + KSTKCL);

	memset(ctx, 0, sizeof ctx);
	ctx[4] = (u16)forkret;
	pzero(CPA(p->kstk), sizeof(struct user));	/* fp: for forkret */
	pcopy(top - sizeof *f, kpa(f), sizeof *f);
	pcopy(top - sizeof *f - sizeof ctx, kpa(ctx), sizeof ctx);
	p->ksp = KTOP - sizeof *f - sizeof ctx;
}

/**
 * @brief fork(2).  The child gets copies of data and stack, and shares text.
 * @return the child's pid; in the child it comes back as 0.
 */
int fork(struct frame *f)
{
	struct proc *p = halting ? 0 : palloc();
	struct frame cf;
	u16 pid, kstk;
	int i;

	if (!p)
		return -EAGAIN;
	pid = p->pid;
	kstk = p->kstk;
	*p = *cur;
	p->state = P_NEW;
	p->pid = pid;
	p->kstk = kstk;
	p->ppid = cur->pid;
	p->sigpend = p->alarm = 0;
	p->ticks = 0;
	p->dclick = memalloc(p->dsize);
	p->sclick = p->dclick ? memalloc(CLICKS(USTKSZ)) : 0;
	if (!p->sclick) {
		if (p->dclick)
			memfree(p->dclick, p->dsize);
		memfree(kstk, KSTKCL);
		p->state = P_FREE;
		return -ENOMEM;
	}
	pcopy(CPA(p->dclick), CPA(cur->dclick), CPA(p->dsize));
	pcopy(CPA(p->sclick), CPA(cur->sclick), USTKSZ);
	p->text->ref++;
	idup(p->cwd);
	for (i = 0; i < NOFILE; i++)
		if (U.of[i])
			U.of[i]->ref++;
	cf = *f;
	cf.r0 = 0;
	cf.ps &= ~1;
	kstart(p, &cf);
	if (mach.fpu)		/* the child starts with the same registers */
		fpsave(UFP);
	pcopy(CPA(p->kstk), kpa(&U), sizeof U);		/* and files */
	p->state = P_RUN;
	return pid;
}

/* Count a user string list (0: empty), adding its size to *strs. */
static int countv(u16 uv, u16 *strs)
{
	u16 va;
	int n, len;
	if (!uv)
		return 0;
	for (n = 0;; n++) {
		if (copyin(&va, uv + 2 * n, 2) < 0)
			return -EFAULT;
		if (!va)
			return n;
		if ((len = ustrlen(va, 2048)) < 0)
			return -EFAULT;
		*strs += len + 1;
		if (*strs > 4096 || n >= 255)
			return -E2BIG;
	}
}

/* "#!/path [argument]" on the first line, of at most 63 characters: splits
 * line into the interpreter and the one argument, or returns -1. */
static int klen(const char *s)
{
	int n = 0;
	while (s[n])
		n++;
	return n;
}

static int hashbang(struct inode *ip, char *line, char **av)
{
	char *p;

	memset(line, 0, 64);
	if (readi(ip, kpa(line), 0, 63) < 2 || line[0] != '#' || line[1] != '!')
		return -1;
	for (p = line + 2; *p && *p != '\n'; p++)
		;
	if (!*p && p == line + 63)
		return -1;	/* too long */
	while (p > line + 2 && (p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\r' || p[-1] == '\n' || !p[-1]))
		p--;
	*p = 0;
	for (p = line + 2; *p == ' ' || *p == '\t'; p++)
		;
	if (!*p)
		return -1;
	av[0] = p;
	while (*p && *p != ' ' && *p != '\t')
		p++;
	if (!*p)
		return 1;
	*p++ = 0;
	while (*p == ' ' || *p == '\t')
		p++;
	av[1] = p;
	return 2;
}

/**
 * @brief execve(2): replace the current image.
 * @param uenvp  user address of the environment, 0 for the old two-argument call
 *
 * Understands the a.out header and "#!" scripts (one level; see hashbang()).
 * The old image is only thrown away once the new one is built, so a failure
 * leaves the caller intact.
 */
int exec(struct frame *f, u16 upath, u16 uargv, u16 uenvp)
{
	char path[PATH_MAX], line[64], *extra[3];
	int nextra = 0, skip = 0, n;
	u16 hdr[8], ov[16], argc, i, sp, va, need, strs, uv, slot, dsz, sclick = 0, dclick = 0, c, nov;
	u32 sz, spa, tbytes;
	struct inode *ip;
	struct text *t = 0;
	int err, len, envc;

	if ((err = ustr(path, upath, sizeof path)) < 0)
		return err;
	if (!(ip = namei(path, &err)))
		return err;
again:
	ilock(ip);
	err = -EACCES;
	if ((ip->d.mode & S_IFMT) != S_IFREG || access(ip, 1) || !(ip->d.mode & 0111))
		goto bad;
	err = -ENOEXEC;
	/* a script: run its interpreter, which must be a program, with the
	 * script's name in place of argv[0] */
	if (!nextra && (n = hashbang(ip, line, extra)) > 0) {
		iunlock(ip);
		iput(ip);
		extra[n] = path;
		nextra = n + 1;
		if (!(ip = namei(extra[0], &err)))
			return err;
		goto again;
	}
	if (readi(ip, kpa(hdr), 0, 16) != 16 || (hdr[0] != 0411 && hdr[0] != 0431) || !hdr[1])
		goto bad;
	ov[0] = c = hdr[1] >> 6;
	nov = 0;
	if (hdr[0] == 0431) {	/* overlaid: 2.11BSD's struct ovlhdr follows,
				 * each part a whole number of clicks (ld) */
		u16 most = 0, k;
		if (readi(ip, kpa(ov), 16, 32) != 32 || (nov = ov[0]) - 1 > 14 || hdr[1] & 63)
			goto bad;
		ov[0] = c;
		for (i = 1; i <= nov; i++) {
			if ((k = ov[i] >> 6) > most)
				most = k;
			ov[i] = c += k;
		}
		/* the base's pages, then room for the biggest overlay */
		if (((ov[0] + 127) >> 7) + ((most + 127) >> 7) > 8)
			goto bad;
	}
	tbytes = nov ? CPA(c) : hdr[1];
	sz = (u32)hdr[2] + hdr[3];
	err = -ENOMEM;
	if (sz > USTACK)
		goto bad;
	dsz = CLICKS(sz ? sz : 1);
	if (!(t = textget(ip, tbytes, nov ? 48 : 16, ov, nov, &err)))
		goto bad;
	err = -ENOMEM;
	if (!(dclick = memalloc(dsz)) || !(sclick = memalloc(CLICKS(USTKSZ))))
		goto bad;
	pzero(CPA(dclick) + hdr[2], CPA(dsz) - hdr[2]);	/* the rest is read in */
	pzero(CPA(sclick), USTKSZ);
	err = -ENOEXEC;
	if (readall(ip, CPA(dclick), (nov ? 48 : 16) + tbytes, hdr[2]))
		goto bad;

	/* Strings at the top; below them argc, argv[], 0, envp[], 0. */
	strs = 0;
	if ((err = countv(uargv, &strs)) < 0)
		goto bad;
	argc = err;
	if (nextra) {
		if (argc) {	/* argv[0] gives way to the script's name */
			u16 src;
			if (copyin(&src, uargv, 2) < 0 || (len = ustrlen(src, 2048)) < 0) {
				err = -EFAULT;
				goto bad;
			}
			strs -= len + 1;
			argc--;
			skip = 1;
		}
		for (n = 0; n < nextra; n++)
			strs += klen(extra[n]) + 1;
		argc += nextra;
	}
	if ((err = envc = countv(uenvp, &strs)) < 0)
		goto bad;
	strs = (strs + 1) & ~1;
	need = strs + 2 * (argc + envc + 3);
	sp = 0 - need;
	spa = CPA(sclick) + USTKSZ;
	pcopy(spa - need, kpa(&argc), 2);
	va = 0 - strs;
	err = -EFAULT;
	for (i = 0; i < argc + envc; i++) {
		u16 src;
		uv = i < argc ? uargv + 2 * (i - nextra + skip) : uenvp + 2 * (i - argc);
		slot = 2 + 2 * i + (i < argc ? 0 : 2);
		if (i < (u16)nextra)
			len = klen(extra[i]);
		else if (copyin(&src, uv, 2) < 0 || (len = ustrlen(src, 2048)) < 0)
			goto bad;
		pcopy(spa - need + slot, kpa(&va), 2);
		pcopy(spa - (u16)(0 - va), i < (u16)nextra ? kpa(extra[i]) : upa(src, len + 1), len + 1);
		va += len + 1;
	}

	/* Commit. */
	if (mach.fpu) {		/* a new program: clean FP registers */
		memset(UFP, 0, sizeof *UFP);
		/* in double mode, as compiled code expects: it saves
		 * registers before it could set the mode itself */
		UFP->fps = 0200;
		fprestore(UFP);
	}
	memfree(cur->dclick, cur->dsize);
	memfree(cur->sclick, CLICKS(USTKSZ));
	if (ip->d.mode & S_ISUID)
		cur->euid = ip->d.uid;
	if (ip->d.mode & S_ISGID)
		cur->egid = ip->d.gid;
	iunlock(ip);
	iput(ip);
	textfree(cur->text);
	cur->text = t;
	cur->dclick = dclick;
	cur->dsize = dsz;
	cur->sclick = sclick;
	cur->ovclick = cur->ovsize = 0;
	for (i = 1; i < NSIG; i++)
		if (cur->sighand[i] != 1)
			cur->sighand[i] = 0;
	for (i = len = 0; path[i]; i++)
		if (path[i] == '/')
			len = i + 1;
	memset(cur->comm, 0, DIRSIZ);
	for (i = 0; i < DIRSIZ - 1 && path[len + i]; i++)
		cur->comm[i] = path[len + i];
	usegs(cur);
	f->r1 = f->r2 = f->r3 = f->r4 = f->r5 = 0;
	f->pc = 0;
	f->usp = sp;
	return 0;
bad:
	if (dclick)
		memfree(dclick, dsz);
	if (sclick)
		memfree(sclick, CLICKS(USTKSZ));
	iunlock(ip);
	textfree(t);
	iput(ip);
	return err;
}

/** @brief EMT in an overlaid program: map overlay n (0: none). */
int overlay(u16 n)
{
	struct text *t = cur->text;
	u16 e[2] = { 0, 0 };

	if (n > t->nov)
		return -1;
	if (n)		/* where overlays n - 1 and n end */
		pcopy(kpa(e), CPA(t->click + t->size - 1) + 2 * (n - 1), 4);
	cur->ovclick = t->click + e[0];
	cur->ovsize = e[1] - e[0];
	usegs(cur);
	return 0;
}

/** @brief Move the break to end, reallocating the data segment (sbrk/brk). */
int setbrk(u16 end)
{
	u16 n = CLICKS(end), c, k;

	if (end > USTACK || !n)
		return -ENOMEM;
	if (n == cur->dsize)
		return 0;
	if (!(c = memalloc(n)))
		return -ENOMEM;
	k = n < cur->dsize ? n : cur->dsize;
	pcopy(CPA(c), CPA(cur->dclick), CPA(k));
	pzero(CPA(c + k), CPA(n - k));
	memfree(cur->dclick, cur->dsize);
	cur->dclick = c;
	cur->dsize = n;
	usegs(cur);
	return 0;
}

/**
 * @brief Terminate the current process.  Does not return.
 *
 * Frees what it can now; the kernel stack and slot stay until the parent
 * waits.  Orphans are handed to init.
 */
void exit(u16 status)
{
	struct proc *p;
	int i;

	if (cur->pid == 1)
		panic("init died");
	for (i = 0; i < NOFILE; i++)
		if (U.of[i]) {
			fclose(U.of[i]);
			U.of[i] = 0;
		}
	ttyrelease(cur);
	iput(cur->cwd);
	textfree(cur->text);
	memfree(cur->dclick, cur->dsize);
	memfree(cur->sclick, CLICKS(USTKSZ));
	for (p = proc; p < proc + NPROC; p++) {
		if (p->state != P_FREE && p->ppid == cur->pid) {
			p->ppid = 1;
			if (p->state == P_ZOMBIE)
				wakeup(&proc[0]);
		}
		if (p->state != P_FREE && p->pid == cur->ppid)
			wakeup(p);
	}
	cur->status = status;
	spl(0340);
	cur->state = P_ZOMBIE;
	sched();
	panic("zombie ran");
}

/**
 * @brief wait(2): reap a zombie child.  -ECHILD with none, -EINTR on a signal.
 * @param nohang  return 0 at once if there are children but none has exited
 */
int wait(u16 ustatus, int nohang)
{
	struct proc *p;
	int kids, pid;

	for (;;) {
		kids = 0;
		for (p = proc; p < proc + NPROC; p++) {
			if (p->state == P_FREE || p->ppid != cur->pid || p == cur)
				continue;
			kids = 1;
			if (p->state != P_ZOMBIE)
				continue;
			if (ustatus && copyout(ustatus, &p->status, 2) < 0)
				return -EFAULT;
			pid = p->pid;
			memfree(p->kstk, KSTKCL);
			p->state = P_FREE;
			return pid;
		}
		if (!kids)
			return -ECHILD;
		if (nohang)
			return 0;
		if (sleep(cur, 1) < 0)
			return -EINTR;
	}
}

/* Process 1 starts as a hand-assembled stub that execs /etc/init: there is no
 * filesystem to load it from yet when it is made. */
static const u16 icode[] = {
	0012700, 10,		/* mov $SYS_exec, r0 */
	0104400,		/* trap 0 */
	0000777,		/* br . */
};
static const struct { u16 argv[2]; char path[12]; } idata = {
	{ 4, 0 }, "/etc/init"
};
void proc0(void)
{
	struct proc *p = palloc();
	struct frame f;
	u16 args[3];

	/* Runs before any filesystem access: cwd is set on first run. */
	text[0].click = memalloc(1);
	text[0].size = 1;
	text[0].ref = 2;	/* never freed: has no inode */
	p->text = &text[0];
	p->dclick = memalloc(1);
	p->dsize = 1;
	p->sclick = memalloc(CLICKS(USTKSZ));
	pzero(CPA(p->dclick), 64);
	pcopy(CPA(text[0].click), kpa(icode), sizeof icode);
	pcopy(CPA(p->dclick), kpa(&idata), sizeof idata);
	args[0] = 0;		/* return address slot */
	args[1] = 4;		/* path */
	args[2] = 0;		/* argv */
	pcopy(CPA(p->sclick) + USTKSZ - 16, kpa(args), sizeof args);
	memset(&f, 0, sizeof f);
	f.usp = 0 - 16;
	f.ps = 0170000;
	kstart(p, &f);
	p->umask = 022;
	p->state = P_RUN;
}

void procinfo(struct minfo *m)
{
	struct proc *p;
	struct text *t;
	m->nproc = NPROC;
	m->nswitch = nswitch;
	m->ntext = NTEXT;
	for (p = proc; p < proc + NPROC; p++)
		m->procs += p->state != P_FREE;
	for (t = text; t < text + NTEXT; t++)
		m->texts += t->ref != 0;
}
