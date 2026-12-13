/* ctermd: SET HOST to this system from other DECnet nodes.
 *
 *	ctermd [-f]
 *
 * Listens on object 42 for CTERM (Command Terminal over Terminal
 * Foundation Services), as VMS's SET HOST, PathNoWorks's pnw-sethost and
 * this system's sethost speak it.  Each connection takes a pseudo terminal
 * and starts getty on it, as telnetd does.  This end is the host, and asks
 * the terminal for one character at a time, unechoed and unedited, so the
 * terminal behaves as a plain one: echo, line editing and ^C are the pseudo
 * terminal's.  What the session writes goes back as Write messages.
 * Logging out unbinds; losing the link hangs the session up.  -f stays in
 * the foreground.  The same as cppdecnet's CTERM gate does. */
#include <sys/socket.h>
#include <netdnet/dn.h>
#include <signal.h>
#include <poll.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/abi.h>		/* struct utmp */

#define MSGMAX 1472

/* Foundation messages */
#define F_BIND 1
#define F_UNBIND 2
#define F_REBIND 3		/* PathNoWorks takes this one as unbind too */
#define F_BIND_ACCEPT 4
#define F_COMMON_DATA 9

/* CTERM messages */
#define M_INITIATE 1
#define M_START_READ 2
#define M_READ_DATA 3
#define M_OOB 4
#define M_WRITE 7
#define M_READ_CHAR 10
#define M_CHARACTERISTICS 11

/* Start Read: no raising, no editing, no echo, these terminators (all),
 * no escape sequences */
#define RD_FLAGS (1UL << 6 | 2UL << 8 | 1UL << 11 | 1UL << 14 | 1UL << 16)
/* Write: the whole message (0x30), stop discarding (0x08), transparent */
#define WR_FLAGS 0x0838

static int net, pty, maxmsg = 512, bound, ready;

static void tonet(const u8 *m, int n)
{
	if (write(net, m, n) != n)
		_exit(0);	/* the link is gone: closing the pty hangs up */
}

/* CTERM messages, each in a Foundation common data message. */
static void cterm(const u8 *m, int n)
{
	static u8 f[MSGMAX];
	if (n > MSGMAX - 4)
		n = MSGMAX - 4;
	f[0] = F_COMMON_DATA;
	f[1] = 0;
	f[2] = n;
	f[3] = n >> 8;
	memcpy(f + 4, m, n);
	tonet(f, n + 4);
}

/* Ask for the next character. */
static void readchar(void)
{
	u8 m[17 + 32];
	memset(m, 0, sizeof m);
	m[0] = M_START_READ;
	m[1] = (u8)RD_FLAGS;
	m[2] = (u8)(RD_FLAGS >> 8);
	m[3] = (u8)(RD_FLAGS >> 16);
	m[4] = 80;		/* the most characters: any will end it */
	/* end of data, timeout, end of prompt, start of display, low water: 0 */
	m[16] = 32;		/* the terminator set: everything */
	memset(m + 17, 0xff, 32);
	cterm(m, sizeof m);
}

static void output(const u8 *b, int n)
{
	static u8 m[MSGMAX];
	int chunk = maxmsg - 16, k;
	if (chunk > MSGMAX - 16)
		chunk = MSGMAX - 16;
	if (chunk < 48)
		chunk = 48;
	while (n > 0) {
		k = n < chunk ? n : chunk;
		m[0] = M_WRITE;
		m[1] = (u8)WR_FLAGS;
		m[2] = WR_FLAGS >> 8;
		m[3] = m[4] = 0;	/* no prefix or postfix */
		memcpy(m + 5, b, k);
		cterm(m, k + 5);
		b += k, n -= k;
	}
}

static u16 get16(const u8 *m, int at) { return m[at] | m[at + 1] << 8; }

/* The terminal has introduced itself: its message size.  ^C, ^Y and ^O are
 * made ordinary characters, so they reach the pseudo terminal as typed. */
static void initiated(const u8 *m, int n)
{
	static const u8 set[] = { M_CHARACTERISTICS, 0,
		0x02, 0x02, 3, 0xff, 0, 0x02, 0x02, 0x19, 0xff, 0, 0x02, 0x02, 0x0f, 0xff, 0 };
	int at;
	for (at = 13; at + 2 <= n; at += 2 + m[at + 1])
		if (m[at] == 1 && m[at + 1] == 2 && at + 4 <= n) {
			maxmsg = get16(m, at + 2);
			if (maxmsg < 64)
				maxmsg = 64;
		}
	cterm(set, sizeof set);
	ready = 1;
	readchar();
}

/* A message from the terminal end; 0 when it is done with us. */
static int fromnet(const u8 *m, int n)
{
	static const u8 init[] = { M_INITIATE, 0, 1, 4, 0, 'P', 'D', 'P', '1', '1', 'O', 'S', ' ',
		1, 2, 0x00, 0x02,	/* the largest message: 512 */
		2, 2, 0xf4, 0x03,	/* input buffer: 1012 */
		3, 4, 0xfe, 0x7f, 0, 0 };	/* messages 1-14 */
	int at, len;
	if (n < 1)
		return 1;
	switch (m[0]) {
	case F_BIND_ACCEPT:
		if (!bound) {
			bound = 1;
			cterm(init, sizeof init);
		}
		break;
	case F_UNBIND:
	case F_REBIND:
		return 0;
	case F_COMMON_DATA:
		for (at = 2; at + 2 <= n; at += len) {
			len = get16(m, at);
			at += 2;
			if (at + len > n || len < 1)
				break;
			switch (m[at]) {
			case M_INITIATE:
				if (!ready)
					initiated(m + at, len);
				break;
			case M_READ_DATA:		/* what was typed */
				if (len > 8 && write(pty, m + at + 8, len - 8) < 0)
					return 0;
				if (ready)
					readchar();
				break;
			case M_OOB:			/* ^C and the like, sent anyway */
				if (len >= 3 && write(pty, m + at + 2, 1) < 0)
					return 0;
				break;
			}
		}
		break;
	}
	return 1;
}

/* getty on the terminal, as init would start it. */
static void getty(const char *line)
{
	char *av[3];
	int fd;
	if (fork())
		return;
	close(net);
	close(pty);
	setsid();			/* so the terminal becomes ours */
	if ((fd = open(line, O_RDWR)) < 0)
		_exit(1);
	dup2(fd, 0);
	dup2(fd, 1);
	dup2(fd, 2);
	if (fd > 2)
		close(fd);
	signal(SIGHUP, SIG_DFL);
	signal(SIGINT, SIG_DFL);
	signal(SIGQUIT, SIG_DFL);
	signal(SIGPIPE, SIG_DFL);
	av[0] = "getty";
	av[1] = (char *)line + 5;
	av[2] = 0;
	execv("/etc/getty", av);
	_exit(1);
}

/* Who was logged in there is not any more. */
static void logout(const char *line)
{
	struct stat st;
	struct utmp u;
	int fd;
	if (stat(line, &st) < 0 || (fd = open("/etc/utmp", O_WRONLY)) < 0)
		return;
	memset(&u, 0, sizeof u);
	lseek(fd, (long)(st.st_rdev & 0377) * sizeof u, SEEK_SET);
	write(fd, &u, sizeof u);
	close(fd);
}

static void session(void)
{
	static const u8 bind[] = { F_BIND, 2, 4, 0, 7, 0, 0x10, 0 };	/* 2.4, as VMS */
	static const u8 unbind[] = { F_UNBIND, 3, 0 };
	static u8 b[MSGMAX];
	char line[16];
	struct pollfd p[2];
	int n;

	tonet(bind, sizeof bind);
	if ((pty = posix_openpt(O_RDWR)) < 0) {
		static const char full[] = "No free terminals\r\n";
		while (!ready && (n = read(net, b, sizeof b)) > 0)
			fromnet(b, n);
		output((const u8 *)full, sizeof full - 1);
		tonet(unbind, sizeof unbind);
		return;
	}
	strcpy(line, ptsname(pty));
	getty(line);
	for (;;) {
		p[0].fd = net;
		p[0].events = POLLIN;
		p[1].fd = ready ? pty : -1;	/* output waits for the terminal */
		p[1].events = POLLIN;
		p[0].revents = p[1].revents = 0;
		if (poll(p, 2, -1) < 0) {
			if (errno == EINTR)
				continue;
			break;
		}
		if (p[0].revents & (POLLIN | POLLHUP | POLLERR)) {
			if ((n = read(net, b, sizeof b)) <= 0 || !fromnet(b, n))
				break;	/* gone, or unbound: close hangs up */
		}
		if (p[1].revents & (POLLIN | POLLHUP)) {
			if ((n = read(pty, b, 512)) <= 0) {	/* logged out */
				tonet(unbind, sizeof unbind);
				break;
			}
			output(b, n);
		}
	}
	logout(line);		/* first: once closed, the pty may be the next caller's */
	close(pty);
}

int main(int argc, char **argv)
{
	struct sockaddr_dn sa;
	int s, fg = argc > 1 && !strcmp(argv[1], "-f"), pid;

	if ((s = socket(AF_DECnet, SOCK_SEQPACKET, DNPROTO_NSP)) < 0) {
		perror("ctermd: socket (is dnetd running?)");
		return 1;
	}
	memset(&sa, 0, sizeof sa);
	sa.sdn_family = AF_DECnet;
	sa.sdn_objnum = 42;
	if (bind(s, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(s, 4) < 0) {
		perror("ctermd: object 42");
		return 1;
	}
	if (!fg) {
		if ((pid = fork()) != 0)
			return pid < 0;
		setsid();
		close(0);
		open("/dev/null", O_RDWR);
		dup2(0, 1);
		dup2(0, 2);
	}
	signal(SIGHUP, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	signal(SIGQUIT, SIG_IGN);
	signal(SIGPIPE, SIG_IGN);
	for (;;) {
		if ((net = accept(s, 0, 0)) < 0) {
			if (errno != EINTR)
				sleep(1);
			continue;
		}
		/* Fork twice: init adopts the session and reaps it. */
		if ((pid = fork()) == 0) {
			if (fork() == 0) {
				close(s);
				session();
				_exit(0);
			}
			_exit(0);
		}
		close(net);
		if (pid > 0)
			waitpid(pid, 0, 0);
	}
}
