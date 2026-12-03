/* Terminal line discipline.  Minors: see NTTY in kernel.h. */
#include "../kern/kernel.h"

#define QSZ 256			/* u8 indices wrap naturally */
#define EOT 4

struct tty {
	u8 iq[QSZ], oq[QSZ];
	u8 ir, ic, iw;		/* read, committed, write */
	u8 or, ow;
	u8 carrier, stopped, gen;
	u8 present;
	u16 flags, pgrp;
};
static struct tty tty[NTTY];

u8 ptyout;
static u8 ptyused[NPTY];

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
		t->oq[t->ow++] = '\r';
	t->oq[t->ow++] = c;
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
	if ((u8)t->iq[(u8)(t->iw - 1)] >= ' ') {
		echo(m, '\b');
		echo(m, ' ');
		echo(m, '\b');
	} else
		echo(m, '\b');
	t->iw--;
}

/* A received character, at interrupt level. */
void ttyinput(int m, int c)
{
	struct tty *t = &tty[m];
	int raw = t->flags & T_RAW;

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
	t->iq[t->iw++] = c;
	if (c != EOT || raw)
		echo(m, c);
	if (raw || c == '\n' || c == EOT) {
		t->ic = t->iw;
		wakeup(&t->iq);
	}
}

/* Next output character for the driver, or -1. */
int ttynext(int m)
{
	struct tty *t = &tty[m];
	int c;
	if (t->or == t->ow || t->stopped)
		return -1;
	c = t->oq[t->or++];
	if ((u8)(t->ow - t->or) == 64 || t->or == t->ow)
		wakeup(&t->oq);
	return c;
}

void ttyhup(int m)
{
	struct tty *t = &tty[m];
	pgsignal(t->pgrp, SIGHUP);
	t->pgrp = 0;
	t->gen++;		/* stale descriptors stop working */
	t->ir = t->ic = t->iw;
	if (!t->carrier)		/* else let pending output drain */
		t->or = t->ow;
	t->stopped = 0;
	wakeup(&t->iq);
	wakeup(&t->oq);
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
		if (sleep(&t->iq, 1) < 0) {
			spl(s);
			return -EINTR;
		}
	}
	if (f->gen != t->gen) {
		spl(s);
		return 0;
	}
	while (done + k < n && t->ir != t->ic) {
		c = t->iq[t->ir++];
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
				if (sleep(&t->oq, 1) < 0) {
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

int ttyctl(int m, int set, u16 flags)
{
	if (m >= NTTY)
		return -ENODEV;
	if (set)
		tty[m].flags = flags & (T_ECHO | T_RAW | T_CRMOD);
	return tty[m].flags;
}

/* ---- pseudo-terminals: the other end of ttyp0-ttyp3, for netd ----
 * Opening the master raises carrier, closing it hangs up. */

void ptyinit(void)
{
	int u;
	for (u = 0; u < NPTY; u++)
		tty[PTY0 + u].present = 1;
}

int ptyopen(int u)
{
	struct tty *t = &tty[PTY0 + u];
	u16 s;
	if (u >= NPTY)
		return -ENODEV;
	if (ptyused[u])
		return -EBUSY;
	s = spl(0340);
	ptyused[u] = 1;
	t->or = t->ow;
	t->ir = t->ic = t->iw;
	ttycarrier(PTY0 + u, 1);
	spl(s);
	return 0;
}

void ptyclose(int u)
{
	ttycarrier(PTY0 + u, 0);
	ptyused[u] = 0;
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

/* Typed characters.  Takes fewer than n if a reader has yet to make room; with
 * no reader due, a full queue loses them like any terminal. */
int ptywrite(int u, u32 pa, u16 n)
{
	struct tty *t = &tty[PTY0 + u];
	u8 c;
	u16 k, s;

	for (k = 0; k < n; k++) {
		pcopy(kpa(&c), pa + k, 1);
		if ((u8)(t->iw - t->ir) >= QSZ - 2 && t->ic != t->ir && c != 3)
			break;
		s = spl(0340);
		ttyinput(PTY0 + u, c);
		spl(s);
	}
	return k;
}
