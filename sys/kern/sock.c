/* Sockets.  The protocols live in user processes, the socket servers: netd
 * for the Internet, dnetd for DECnet.  The kernel only holds each socket's
 * queues and passes requests to its server.
 *
 * A socket has a queue each way (SQ bytes, outside kernel data) and a
 * mailbox.  read and write move data through the queues; the other calls
 * (connect, bind, accept, ...) post a request in the mailbox and wait for
 * the server's reply.  The server holds a control descriptor; through it it
 * learns which sockets want attention, takes requests and outgoing data,
 * and delivers replies and incoming data.  A datagram socket's queues hold
 * records: length, address, data.
 *
 * Data does not wake the other side at once.  Telling the server there is
 * data to send, or room for more it was refused, and telling the owner
 * there is data to read, or room to write, are left pending until whoever
 * moved the data gives up the CPU (sched) other than to wait for a disk, or
 * the next clock tick.  A
 * program writing a little at a time so fills the queue before the server
 * runs, rather than costing two context switches for every write; one that
 * writes and then waits for the answer has it sent as it starts to wait.
 * The server is told of room only if it was refused some, and the owner of
 * room only where there was too little to poll. */
#include "kernel.h"

#define NSOCK 16
#define SQ 2048u		/* a power of two */
#define MBOX 128u		/* request or reply: header and data */
#define IN 0			/* offsets in the socket's memory */
#define OUT SQ
#define BOX (2 * SQ)
#define SCLICKS CLICKS(2 * SQ + MBOX)
#define WROOM 1536		/* room for POLLOUT */

/* state */
#define FREE 0
#define OPEN 1			/* a descriptor refers to it */
#define SPARE 2			/* made by the server, not yet accepted */
#define GONE 3			/* closed by its owner; the server finishes */
/* req */
#define R_POST 1		/* for the server to take */
#define R_TAKEN 2
#define R_DONE 3		/* replied */
#define R_LOST 4		/* the asker gave up */

struct sock {
	u16 click, ird, icnt, ord, ocnt;
	u8 state, flags, req, err;
	u8 srv;			/* its server */
	u8 pend;		/* P_*: what it is to be told, and a refusal */
};
#define P_WANT 1		/* the server: data to send, or room */
#define P_WAKE 2		/* the owner: data to read, or room */
#define P_REFUSED 4		/* the server had more than the queue took */
static struct sock sock[NSOCK];
static struct file *server[NSRV];
static u16 attn[NSRV];		/* sockets wanting each server */

#define SN(s) ((s) - sock)
#define SPA(s, off) (CPA((s)->click) + (off))

/* Tell the server.  Also from the clock (sockflush), so at spl 7. */
static void want(struct sock *s)
{
	u16 s0 = spl(0340);
	attn[s->srv] |= 1u << SN(s);
	spl(s0);
	wakeup(&attn[s->srv]);
}

u16 sockpend;			/* sockets with something pending */

/* Leave a want() or a wakeup() for sockflush(), or (what 0) note a refusal. */
static void later(struct sock *s, u8 what)
{
	u16 s0 = spl(0340);
	if (what)
		sockpend |= 1u << SN(s);
	else
		what = P_REFUSED;
	s->pend |= what;
	spl(s0);
}

/** @brief Deliver what later() left: from sched() and the clock. */
void sockflush(void)
{
	struct sock *s;
	u16 s0 = spl(0340);
	u8 p;

	for (s = sock; sockpend; s++)
		if (sockpend & 1u << SN(s)) {
			sockpend &= ~(1u << SN(s));
			p = s->pend;
			s->pend &= ~(P_WANT | P_WAKE);
			if (s->state == FREE)
				continue;
			if (p & P_WANT)
				want(s);
			if (p & P_WAKE)
				wakeup(s);
		}
	spl(s0);
}

static struct sock *salloc(int state, int srv)
{
	struct sock *s;
	for (s = sock; s < sock + NSOCK; s++)
		if (s->state == FREE) {
			if (!(s->click = memalloc(SCLICKS)))
				return 0;
			s->ird = s->icnt = s->ord = s->ocnt = 0;
			s->flags = s->req = s->err = s->pend = 0;
			s->state = state;
			s->srv = srv;
			return s;
		}
	return 0;
}

static void sfree(struct sock *s)
{
	u16 s0;

	memfree(s->click, SCLICKS);
	s0 = spl(0340);
	s->state = FREE;
	s->pend = 0;
	sockpend &= ~(1u << SN(s));
	attn[s->srv] &= ~(1u << SN(s));
	spl(s0);
	wakeup(s);
}

/* Copy n bytes into the ring at base (size SQ) after the cnt bytes from rd,
 * or out of it from rd. */
static void rput(struct sock *s, u16 base, u16 rd, u16 cnt, u32 from, u16 n)
{
	u16 at = (rd + cnt) & (SQ - 1), k = SQ - at < n ? SQ - at : n;
	pcopy(SPA(s, base + at), from, k);
	if (k < n)
		pcopy(SPA(s, base), from + k, n - k);
}
/* An empty stream queue can start anywhere: start it on the parity of what
 * comes in, so memcpy moves words both in and (to an even buffer) out, not
 * bytes. */
#define RSTART(cnt, rd, from) do { if (!(cnt)) (rd) = (u16)(from) & 1; } while (0)
static void rget(struct sock *s, u16 base, u16 rd, u32 to, u16 n)
{
	u16 k = SQ - rd < n ? SQ - rd : n;
	pcopy(to, SPA(s, base + rd), k);
	if (k < n)
		pcopy(to + k, SPA(s, base), n - k);
}

/* ---- the owner's side ---- */

static int down(struct sock *s)
{
	return !server[s->srv] || s->err == ENETDOWN;
}

/* Post a request: op, the asker's uid, then n bytes from pa.  Sleeps for the
 * reply; its data (at most max bytes) goes back to rpa.  A reply may hand
 * over a new socket (accept), which gets a descriptor. */
static int ask(struct sock *s, u32 pa, u16 n, u32 rpa, u16 max, struct sock **made)
{
	u16 h[3], s0;
	int r;

	*made = 0;
	if (n > MBOX - 6)
		return -EINVAL;
	s0 = spl(0340);
	while (s->req && !down(s)) {	/* another asker, or a lost reply due */
		if (sleep(s, 1) < 0) {
			spl(s0);
			return -EINTR;
		}
	}
	if (down(s)) {
		spl(s0);
		return -ENETDOWN;
	}
	h[0] = 0;
	h[1] = cur->euid;
	h[2] = n;
	pcopy(SPA(s, BOX), kpa(h), 6);
	if (n)
		pcopy(SPA(s, BOX + 6), pa, n);
	s->req = R_POST;
	want(s);
	while (s->req != R_DONE && !down(s)) {
		if (sleep(s, 1) < 0) {
			if (s->req == R_POST)
				s->req = 0;
			else if (s->req == R_TAKEN)
				s->req = R_LOST;
			spl(s0);
			wakeup(s);
			return -EINTR;
		}
	}
	spl(s0);
	if (s->req != R_DONE) {
		s->req = 0;
		wakeup(s);
		return -ENETDOWN;
	}
	/* reply: rval, new socket + 1 or 0, length, data */
	pcopy(kpa(h), SPA(s, BOX), 6);
	r = (int)h[0];
	if (h[2] > max)
		h[2] = max;
	if (h[2] > MBOX - 6)
		h[2] = MBOX - 6;
	if (h[2] && rpa)
		pcopy(rpa, SPA(s, BOX + 6), h[2]);
	if (h[1] && h[1] <= NSOCK && sock[h[1] - 1].state == SPARE)
		*made = &sock[h[1] - 1];
	s->req = 0;
	wakeup(s);
	return r;
}

static int newfd(struct sock *s)
{
	struct file *f;
	int fd;
	if (!(f = falloc())) {
		s->state = GONE;
		want(s);
		return -ENFILE;
	}
	f->sock = s;
	f->mode = 3 | F_SOCK;
	s->state = OPEN;
	for (fd = 0; fd < NOFILE; fd++)
		if (!U.of[fd]) {
			U.of[fd] = f;
			return fd;
		}
	fclose(f);
	return -EMFILE;
}

void sockclose(struct sock *s)
{
	if (!server[s->srv])
		sfree(s);
	else {
		s->state = GONE;
		want(s);
	}
}

int sockread(struct file *f, u32 pa, u16 n, u32 apa)
{
	struct sock *s = f->sock;
	u16 h[5], k, s0 = spl(0340);
	int r;

	while (!s->icnt) {
		if (s->err) {
			r = -s->err;
			if (s->err != ENETDOWN)
				s->err = 0;	/* reported once, like SO_ERROR */
			goto out;
		}
		if (s->flags & SF_EOF || down(s)) {
			r = 0;
			goto out;
		}
		if (f->mode & F_NONBLOCK) {
			r = -EAGAIN;
			goto out;
		}
		if (sleep(s, 1) < 0) {
			r = -EINTR;
			goto out;
		}
	}
	if (s->flags & SF_DGRAM) {
		rget(s, IN, s->ird, kpa(h), 10);	/* length, address */
		k = h[0] < n ? h[0] : n;
		rget(s, IN, (s->ird + 10) & (SQ - 1), pa, k);
		if (apa)
			pcopy(apa, kpa(&h[1]), 8);
		r = k;
		k = 10 + ((h[0] + 1) & ~1);
	} else {
		k = s->icnt < n ? s->icnt : n;
		rget(s, IN, s->ird, pa, k);
		r = k;
	}
	s->ird = (s->ird + k) & (SQ - 1);
	s->icnt -= k;
	if (s->pend & P_REFUSED) {	/* room for what it had */
		s->pend &= ~P_REFUSED;
		later(s, P_WANT);
	}
out:
	spl(s0);
	return r;
}

int sockwrite(struct file *f, u32 pa, u16 n, u32 apa)
{
	struct sock *s = f->sock;
	u16 done = 0, k, need, h[5], s0 = spl(0340);
	int dgram = s->flags & SF_DGRAM;
	int r = 0;

	if (dgram && n > 1472) {
		r = -EMSGSIZE;
		goto out;
	}
	while (done < n || (dgram && !done)) {
		if (s->err) {
			r = -s->err;
			if (s->err == EPIPE)
				psignal(cur, SIGPIPE);
			goto out;
		}
		if (down(s)) {
			r = -ENETDOWN;
			goto out;
		}
		if (!dgram && !(s->flags & SF_CONN)) {
			r = -ENOTCONN;
			goto out;
		}
		if (s->flags & SF_WSHUT) {
			psignal(cur, SIGPIPE);
			r = -EPIPE;
			goto out;
		}
		need = dgram ? 10 + ((n + 1) & ~1) : 1;
		if (SQ - s->ocnt < need) {
			if (f->mode & F_NONBLOCK) {
				r = -EAGAIN;
				goto out;
			}
			if (sleep(s, 1) < 0) {
				r = -EINTR;
				goto out;
			}
			continue;
		}
		if (dgram) {
			h[0] = n;
			if (apa)
				pcopy(kpa(&h[1]), apa, 8);
			else
				memset(&h[1], 0, 8);
			rput(s, OUT, s->ord, s->ocnt, kpa(h), 10);
			rput(s, OUT, s->ord, s->ocnt + 10, pa, n);
			s->ocnt += need;
			done = n;
			if (!n)
				break;
		} else {
			k = SQ - s->ocnt < n - done ? SQ - s->ocnt : n - done;
			RSTART(s->ocnt, s->ord, pa + done);
			rput(s, OUT, s->ord, s->ocnt, pa + done, k);
			s->ocnt += k;
			done += k;
		}
		later(s, P_WANT);
	}
	later(s, P_WANT);
out:
	spl(s0);
	return done ? (int)done : r;
}

int sockpoll(struct file *f)
{
	struct sock *s = f->sock;
	int r = 0;
	if (s->icnt || s->flags & (SF_EOF | SF_ACCEPT) || s->err || down(s))
		r |= POLLIN;
	if (s->err || down(s) || s->flags & SF_WSHUT ||
	    ((s->flags & (SF_CONN | SF_DGRAM)) && SQ - s->ocnt >= WROOM))
		r |= POLLOUT;
	if (s->flags & SF_EOF && s->flags & SF_WSHUT)
		r |= POLLHUP;
	if (s->err || down(s))
		r |= POLLERR;
	return r;
}

/* ---- the server's side ---- */

static int srvof(struct file *f)
{
	int i;
	for (i = 0; i < NSRV; i++)
		if (f && server[i] == f)
			return i;
	return -1;
}

void sockserverclose(struct file *f)
{
	struct sock *s;
	int i = srvof(f);
	if (i < 0)
		return;
	server[i] = 0;
	for (s = sock; s < sock + NSOCK; s++)
		if (s->srv != i || s->state == FREE)
			;
		else if (s->state == SPARE || s->state == GONE)
			sfree(s);
		else if (s->state == OPEN) {
			s->err = ENETDOWN;
			wakeup(s);
		}
}

u16 sockctlmask(struct file *f)
{
	int i = srvof(f);
	return i >= 0 ? SELBIT(&attn[i]) : SELALL;
}

int sockctlpoll(struct file *f)
{
	int i = srvof(f);
	return i >= 0 && attn[i] ? POLLIN : 0;
}

/* sock(op, fd or socket, buf, n, addr or arg, flags) */
long s_sock(u16 *a)
{
	struct file *f = a[1] < NOFILE ? U.of[a[1]] : 0;
	struct sock *s = 0, *made;
	u16 op = a[0], n = a[3], h[5], k;
	u32 pa = 0, apa = 0;
	int r, fd, i;

	if (op == SOCK_EVENTS)		/* (op, ctl): the rest are not looked at */
		n = a[2] = 0;
	if (n > 30720u)
		return -EINVAL;
	if (a[2] && !(pa = upa(a[2], n)))
		return -EFAULT;
	if (op < SOCK_SERVE) {		/* asked by a socket's owner */
		if (op == SOCK_NEW) {	/* a[1]: SF_DGRAM, server << 8; buf: request */
			i = a[1] >> 8;
			if (i >= NSRV || !server[i])
				return -ENETDOWN;
			if (!(s = salloc(OPEN, i)))
				return -ENOBUFS;
			s->flags = a[1] & SF_DGRAM;
			if ((fd = newfd(s)) < 0)
				return fd;
			if ((r = ask(s, pa, n, 0, 0, &made)) < 0) {
				f = U.of[fd];
				U.of[fd] = 0;
				fclose(f);
				return r;
			}
			return fd;
		}
		if (!f)
			return -EBADF;
		if (!(f->mode & F_SOCK))
			return -ENOTSOCK;
		s = f->sock;
		if (a[4] && !(apa = upa(a[4], 8)))
			return -EFAULT;
		switch (op) {
		case SOCK_ASK:		/* buf: request in, reply out; a[5]: room */
			r = ask(s, pa, n, pa, a[5], &made);
			if (made) {
				if (r < 0) {
					made->state = GONE;
					want(made);
				} else
					r = newfd(made);
			}
			return r;
		case SOCK_RECV:
			return sockread(f, pa, n, apa);
		case SOCK_SEND:
			return sockwrite(f, pa, n, apa);
		case SOCK_NREAD:	/* bytes queued; a datagram's length */
			if (s->flags & SF_DGRAM && s->icnt) {
				rget(s, IN, s->ird, kpa(h), 2);
				return h[0];
			}
			return s->icnt;
		}
		return -EINVAL;
	}
	if (op == SOCK_SERVE) {		/* a[4]: which server */
		if (cur->euid)
			return -EPERM;
		if ((i = a[4]) >= NSRV)
			return -EINVAL;
		if (server[i])
			return -EBUSY;
		if (!(f = falloc()))
			return -ENFILE;
		f->mode = 3 | F_SOCKCTL;
		for (fd = 0; fd < NOFILE && U.of[fd]; fd++)
			;
		if (fd == NOFILE) {
			f->ref = 0;
			return -EMFILE;
		}
		U.of[fd] = f;
		server[i] = f;
		return fd;
	}
	if ((i = srvof(f)) < 0)
		return -EBADF;
	if (op == SOCK_EVENTS) {	/* which sockets want attention */
		k = spl(0340);		/* not to lose one the clock gives */
		h[0] = attn[i];
		attn[i] = 0;
		spl(k);
		return (long)h[0];
	}
	if (op == SOCK_SPARE) {		/* a[4]: SF_DGRAM or 0 */
		if (!(s = salloc(SPARE, i)))
			return -ENOBUFS;
		s->flags = a[4] & SF_DGRAM;
		return SN(s);
	}
	if (a[4] >= NSOCK || (s = &sock[a[4]])->state == FREE || s->srv != i)
		return -EINVAL;
	r = 0;
	switch (op) {
	case SOCK_STAT:		/* buf: struct sockstat */
		h[0] = s->state | s->req << 8;
		h[1] = s->ocnt;
		h[2] = SQ - s->icnt;
		h[3] = s->flags;
		if (s->flags & SF_DGRAM && s->ocnt) {	/* next record's length */
			rget(s, OUT, s->ord, kpa(&h[4]), 2);
			h[4] += 10;
		} else
			h[4] = s->ocnt;
		if (n > 10)
			n = 10;
		pcopy(pa, kpa(h), n);
		return 0;
	case SOCK_TAKE:		/* the request: op, uid, length, data */
		if (s->req != R_POST)
			return -EAGAIN;
		if (n > MBOX)
			n = MBOX;
		pcopy(pa, SPA(s, BOX), n);
		s->req = R_TAKEN;
		return n;
	case SOCK_REPLY:	/* rval, new socket + 1, length, data */
		if (n > MBOX || n < 6)
			return -EINVAL;
		if (s->req == R_LOST) {		/* nobody to hear it */
			pcopy(kpa(h), pa, 4);
			if (h[1] && h[1] <= NSOCK && sock[h[1] - 1].state == SPARE) {
				sock[h[1] - 1].state = GONE;
				want(&sock[h[1] - 1]);
			}
			s->req = 0;
			wakeup(s);
			return 0;
		}
		if (s->req != R_TAKEN)
			return -EINVAL;
		pcopy(SPA(s, BOX), pa, n);
		s->req = R_DONE;
		wakeup(s);
		return 0;
	case SOCK_PULL:		/* outgoing: up to n bytes, or one record; a[5]: */
		if (!s->ocnt)	/* 1 only look, 2 only drop */
			return 0;
		if (s->flags & SF_DGRAM) {
			rget(s, OUT, s->ord, kpa(h), 2);
			k = 10 + ((h[0] + 1) & ~1);
			r = 10 + h[0];
			if (n < (u16)r && !(a[5] & 2))
				return -EMSGSIZE;
		} else
			r = k = s->ocnt < n ? s->ocnt : n;
		if (!(a[5] & 2))
			rget(s, OUT, s->ord, pa, r);
		if (!(a[5] & 1)) {
			if (SQ - s->ocnt < WROOM && SQ - (s->ocnt - k) >= WROOM)
				later(s, P_WAKE);	/* room enough to write */
			s->ord = (s->ord + k) & (SQ - 1);
			s->ocnt -= k;
		}
		return r;
	case SOCK_PUSH:		/* incoming: what fits, or a whole record */
		if (s->flags & SF_DGRAM) {
			pcopy(kpa(h), pa, 2);
			if (n < 10 || h[0] != n - 10)
				return -EINVAL;
			if (SQ - s->icnt < 10 + ((n - 10 + 1) & ~1)) {
				later(s, 0);
				return 0;
			}
			k = 10 + ((n - 10 + 1) & ~1);
			r = n;
		} else {
			r = k = SQ - s->icnt < n ? SQ - s->icnt : n;
			if ((u16)r < n)
				later(s, 0);
			if (!r)
				return 0;
			RSTART(s->icnt, s->ird, pa);
		}
		rput(s, IN, s->ird, s->icnt, pa, r);
		later(s, P_WAKE);	/* data to read */
		s->icnt += k;
		return r;
	case SOCK_FLAGS:	/* a[5]: flags to set, error << 8; n: flags to clear */
		s->flags = (s->flags | (a[5] & 0377)) & ~(n & 0377 & ~SF_DGRAM);
		if (a[5] >> 8)
			s->err = a[5] >> 8;
		wakeup(s);
		return 0;
	case SOCK_FREE:
		if (s->state == OPEN)
			return -EBUSY;
		sfree(s);
		return 0;
	}
	return -EINVAL;
}
