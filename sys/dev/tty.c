/* Terminal line discipline.  Minors: see NTTY in kernel.h. */
#include "../kern/kernel.h"

#define QSZ 256			/* u8 indices wrap naturally */
#define EOT 4
#define T_LATE 0x8000		/* in flags: input waiting for ttytick */

struct tty {
	u8 ir, ic, iw;		/* read, committed, write */
	u8 or, ow;
	u8 carrier, stopped, gen;
	u8 present, master;	/* master: a pty whose other end is open */
	u16 flags, pgrp;
	u16 q;			/* a pty's queues: click of input, then output */
};
static struct tty tty[NTTY];
static u8 lq[PTY0][2][QSZ];	/* the queues of the real lines */

u8 ptyout;

/* Queue slot i.  A pty keeps its queues out of kernel data, reached through
 * the copy window, which interrupt handlers never use and which only ptys'
 * own process-time code (never an interrupt) maps here.  Valid until the next
 * call. */
#define KDSA4 (*(volatile u16 *)0172370)
static u8 *qp(struct tty *t, int out, u8 i)
{
	int m = t - tty;
	if (m < PTY0)
		return &lq[m][out][i];
	KDSA4 = t->q + (out ? QSZ / 64 : 0);
	return (u8 *)0100000u + i;
}
#define IQ(t, i) (*qp(t, 0, i))
#define OQ(t, i) (*qp(t, 1, i))

static void start(int m)
{
	if (m >= PTY0) {
		ptyout++;
		wakeup(&ptyout);
	} else if (m == 0 || m > 8)
		klstart(m ? m - 8 : 0);
	else
		dzstart(m - 1);
}

static int oroom(struct tty *t) { return QSZ - 1 - (u8)(t->ow - t->or); }

static void put(struct tty *t, int c)
{
	if (c == '\n' && t->flags & T_CRMOD && !(t->flags & T_RAW))
		OQ(t, t->ow++) = '\r';
	OQ(t, t->ow++) = c;
}

static void echo(int m, int c)
{
	struct tty *t = &tty[m];
	if (t->flags & T_ECHO && oroom(t) >= 4) {
		put(t, c);
		start(m);
	}
}

static void rubout(int m)
{
	struct tty *t = &tty[m];
	if (IQ(t, t->iw - 1) >= ' ') {
		echo(m, '\b');
		echo(m, ' ');
		echo(m, '\b');
	} else
		echo(m, '\b');
	t->iw--;
}

/* Can terminal m take another character without dropping it?  A cooked line
 * always says so: ^C must get through, and a line too long is cut. */
int ttyroom(int m)
{
	struct tty *t = &tty[m];
	return !(t->flags & T_RAW) || (u8)(t->iw - t->ir) < QSZ - 2;
}

/* A raw line without echo takes up to n characters at once, as many as there
 * is room for: how many.  -1: the line wants them one at a time.  At spl 7. */
int ttyfill(int m, const volatile u8 *p, int n)
{
	struct tty *t = &tty[m];
	int room = QSZ - 2 - (u8)(t->iw - t->ir), k;

	if ((t->flags & (T_RAW | T_ECHO)) != T_RAW || !t->carrier)
		return -1;
	if (n > room)
		n = room < 0 ? 0 : room;
	for (k = 0; k < n; k++)
		lq[m][0][t->iw++] = p[k];
	if (n) {
		t->ic = t->iw;
		t->flags |= T_LATE;
	}
	return n;
}

/* A received character, at interrupt level. */
void ttyinput(int m, int c)
{
	struct tty *t = &tty[m];
	int raw = t->flags & T_RAW;

	rndevent(c << 8 | m);
	c &= raw ? 0377 : 0177;
	if (!t->carrier)
		return;
	if (!raw) {
		if (c == 0)		/* telnet sends CR NUL */
			return;
		if (c == 023) {
			t->stopped = 1;
			return;
		}
		if (t->stopped) {
			t->stopped = 0;
			start(m);
		}
		if (c == 021)
			return;
		if (c == 3 || c == 034) {
			t->ir = t->ic = t->iw;
			echo(m, '^');
			echo(m, c == 3 ? 'C' : '\\');
			echo(m, '\n');
			pgsignal(t->pgrp, c == 3 ? SIGINT : SIGQUIT);
			return;
		}
		if (c == '\b' || c == 0177) {
			if (t->iw != t->ic)
				rubout(m);
			return;
		}
		if (c == 025) {
			while (t->iw != t->ic)
				rubout(m);
			return;
		}
		if (c == '\r' && t->flags & T_CRMOD)
			c = '\n';
	}
	/* Keep one slot so a full line can still be terminated. */
	if ((u8)(t->iw - t->ir) >= QSZ - 2 &&
	    (raw || (c != '\n' && c != EOT) || (u8)(t->iw - t->ir) >= QSZ - 1))
		return;
	IQ(t, t->iw++) = c;
	if (c != EOT || raw)
		echo(m, c);
	if (raw || c == '\n' || c == EOT) {
		t->ic = t->iw;
		/* A raw serial line: leave the reader asleep until ttywake(),
		 * except once as the queue reaches half full.  Waking it for
		 * every character costs more than a KL11, which holds only
		 * one, can wait. */
		if (raw && m < PTY0 && (u8)(t->iw - t->ir) != QSZ / 2)
			t->flags |= T_LATE;
		else
			wakeup(&t->ir);
	}
}

/* Every clock tick: wake the readers that ttyinput() left asleep. */
void ttywake(void)
{
	struct tty *t;
	for (t = tty; t < tty + PTY0; t++)
		if (t->flags & T_LATE) {
			t->flags &= ~T_LATE;
			wakeup(&t->ir);
		}
}

/* Next output character for the driver, or -1. */
int ttynext(int m)
{
	struct tty *t = &tty[m];
	int c;
	if (t->or == t->ow || t->stopped)
		return -1;
	c = OQ(t, t->or++);
	if ((u8)(t->ow - t->or) == 64 || t->or == t->ow)
		wakeup(&t->or);
	return c;
}

void ttyhup(int m)
{
	struct tty *t = &tty[m];
	pgsignal(t->pgrp, SIGHUP);
	t->pgrp = 0;
	t->gen++;		/* stale descriptors stop working */
	t->ir = t->ic = t->iw;
	if (!m || (m > 8 && m < PTY0))
		klflush(m ? m - 8 : 0);
	if (!t->carrier)		/* else let pending output drain */
		t->or = t->ow;
	t->stopped = 0;
	wakeup(&t->ir);
	wakeup(&t->or);
}

void ttycarrier(int m, int on)
{
	struct tty *t = &tty[m];
	t->present = 1;
	if (t->carrier == on)
		return;
	t->carrier = on;
	if (on)
		wakeup(&t->carrier);
	else
		ttyhup(m);
}

/* A session leader without a terminal acquires this one, revoking every
 * descriptor left over from the previous session. */
int ttyopen(int m, struct file *f, int nowait)
{
	struct tty *t = &tty[m];
	u16 s;
	if (m >= NTTY || !t->present)
		return -ENODEV;
	s = spl(0340);
	while (!t->carrier && !nowait)
		if (sleep(&t->carrier, 1) < 0) {
			spl(s);
			return -EINTR;
		}
	if (t->carrier && cur->pgrp == cur->pid && !cur->tty) {
		ttyhup(m);
		t->pgrp = cur->pgrp;
		t->flags = T_DEFAULT;
		cur->tty = m + 1;
	}
	f->gen = t->gen;
	spl(s);
	return 0;
}

/* Session leader exits or leaves: the terminal has no foreground group. */
void ttyrelease(struct proc *p)
{
	struct tty *t = &tty[p->tty - 1];
	if (p->tty && p->pgrp == p->pid && t->pgrp == p->pgrp) {
		t->pgrp = 0;
		if (p->tty > PTY0 && t->carrier) {	/* logged out: end the connection */
			ttyhup(p->tty - 1);
			t->carrier = 0;		/* after ttyhup, which so keeps the output */
			start(p->tty - 1);
		}
	}
}

int ttyread(int m, struct file *f, u32 pa, u16 n)
{
	struct tty *t = &tty[m];
	u8 b[64];
	u16 s = spl(0340), done = 0;
	int k = 0, c = -1;

	while (t->ir == t->ic) {
		if (f->gen != t->gen || !t->carrier) {
			spl(s);
			return 0;
		}
		if (f->mode & F_NONBLOCK) {
			spl(s);
			return -EAGAIN;
		}
		if (sleep(&t->ir, 1) < 0) {
			spl(s);
			return -EINTR;
		}
	}
	if (f->gen != t->gen) {
		spl(s);
		return 0;
	}
	while (done + k < n && t->ir != t->ic) {
		c = IQ(t, t->ir++);
		if (c == EOT && !(t->flags & T_RAW))
			break;
		b[k++] = c;
		if (k == sizeof b) {
			pcopy(pa + done, kpa(b), k);
			done += k;
			k = 0;
		}
		if (c == '\n' && !(t->flags & T_RAW))
			break;
	}
	if (m < PTY0)
		klkick();	/* there is room now for what waited */
	spl(s);
	if (k)
		pcopy(pa + done, kpa(b), k);
	return done + k;
}

int ttywrite(int m, struct file *f, u32 pa, u16 n)
{
	struct tty *t = &tty[m];
	u8 b[64];
	u16 done = 0, k, i, s;

	while (done < n) {
		k = n - done > sizeof b ? sizeof b : n - done;
		pcopy(kpa(b), pa + done, k);
		s = spl(0340);
		for (i = 0; i < k; i++) {
			while (f->gen == t->gen && t->carrier && oroom(t) < 2) {
				start(m);
				if (f->mode & F_NONBLOCK) {
					spl(s);
					return done + i ? (int)(done + i) : -EAGAIN;
				}
				if (sleep(&t->or, 1) < 0) {
					spl(s);
					return done + i ? (int)(done + i) : -EINTR;
				}
			}
			if (f->gen != t->gen || !t->carrier) {
				spl(s);
				return -EIO;
			}
			put(t, b[i]);
		}
		start(m);
		spl(s);
		done += k;
	}
	return done;
}

/* What a poller of terminal m is woken by (a pty's master also by ptyout) */
u16 ttymask(int m)
{
	struct tty *t = &tty[m];
	if (m >= NTTY)
		return SELALL;
	return SELBIT(&t->ir) | SELBIT(&t->or) | SELBIT(&t->carrier) | SELBIT(&ptyout);
}

int ttypoll(int m, struct file *f)
{
	struct tty *t = &tty[m];
	if (f->gen != t->gen || !t->carrier)
		return POLLIN | POLLOUT | POLLHUP;
	return (t->ir != t->ic ? POLLIN : 0) | (oroom(t) >= 2 ? POLLOUT : 0);
}

int ttyctl(int m, int set, u16 flags)
{
	struct tty *t = &tty[m];
	u16 s, i, n;

	if (m >= NTTY)
		return -ENODEV;
	if (set) {
		s = spl(0340);
		n = t->flags & T_RAW && !(flags & T_RAW) ? (u8)(t->iw - t->ir) : 0;
		t->flags = (flags & (T_ECHO | T_RAW | T_CRMOD)) | (t->flags & T_LATE);
		/* Back to cooked: what was typed ahead in raw mode, and not read,
		 * goes through again as if typed now, so a CR ends a line.  Other
		 * changes keep the queue as it is. */
		if (n) {	/* in place: it never grows on the way */
			t->iw = t->ic = t->ir;
			for (i = t->ir; n; n--)
				ttyinput(m, IQ(t, i++));
		}
		klkick();
		spl(s);
	}
	return t->flags & ~T_LATE;
}

/* ---- pseudo-terminals: ttyp0 and up, the other end held by a program
 * such as telnetd.  Opening /dev/ptmx takes any free one, a unit's own master
 * node that one; opening raises carrier, closing hangs up.  The queues are
 * allocated when a pty is first used and kept for the next. */

void ptyinit(void)
{
}

/* u: the unit, or PTMX for any.  Returns the unit taken. */
int ptyopen(int u)
{
	struct tty *t;
	u16 s;
	if (u == PTMX) {	/* one whose queues exist, else the first free */
		for (u = 0; u < NPTY; u++)
			if (!tty[PTY0 + u].master && tty[PTY0 + u].q)
				break;
		if (u == NPTY)
			for (u = 0; u < NPTY && tty[PTY0 + u].master; u++)
				;
		if (u == NPTY)
			return -EAGAIN;
	}
	if (u >= NPTY)
		return -ENODEV;
	t = &tty[PTY0 + u];
	if (t->master)
		return -EBUSY;
	if (!t->q && !(t->q = memalloc(2 * QSZ / 64)))
		return -EAGAIN;
	s = spl(0340);
	t->master = t->present = 1;
	t->or = t->ow;
	t->ir = t->ic = t->iw;
	ttycarrier(PTY0 + u, 1);
	spl(s);
	return u;
}

void ptyclose(int u)
{
	ttycarrier(PTY0 + u, 0);
	tty[PTY0 + u].master = 0;
}

/* What the terminal has to say.  Never waits: -EAGAIN if nothing, 0 once the
 * session is over and all its output has been read. */
int ptyread(int u, u32 pa, u16 n)
{
	u8 b[64];
	u16 k = 0, s = spl(0340);
	int c = 0;

	if (n > sizeof b)
		n = sizeof b;
	while (k < n && (c = ttynext(PTY0 + u)) >= 0)
		b[k++] = c;
	if (!k && tty[PTY0 + u].carrier) {
		spl(s);
		return -EAGAIN;
	}
	spl(s);
	if (k)
		pcopy(pa, kpa(b), k);
	return k;
}

int ptypoll(int u)
{
	struct tty *t = &tty[PTY0 + u];
	return (t->or != t->ow || !t->carrier ? POLLIN : 0) |
	       ((u8)(t->iw - t->ir) < QSZ - 2 ? POLLOUT : 0);
}

/* Typed characters.  Takes fewer than n if a reader has yet to make room; with
 * no reader due, a full queue loses them like any terminal. */
int ptywrite(int u, u32 pa, u16 n)
{
	struct tty *t = &tty[PTY0 + u];
	u8 b[64];
	u16 k, i, c, s;

	for (k = 0; k < n; k += c) {
		c = n - k < sizeof b ? n - k : sizeof b;
		pcopy(kpa(b), pa + k, c);
		s = spl(0340);
		for (i = 0; i < c; i++) {
			/* ^C goes ahead to interrupt, but on a raw line it is
			 * a byte like any other, which a full queue would lose */
			if ((u8)(t->iw - t->ir) >= QSZ - 2 && t->ic != t->ir &&
			    (b[i] != 3 || t->flags & T_RAW)) {
				spl(s);
				return k + i;
			}
			ttyinput(PTY0 + u, b[i]);
		}
		spl(s);
	}
	return k;
}
