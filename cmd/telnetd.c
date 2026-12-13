/* telnetd: telnet logins.  Each connection takes a free pseudo-terminal
 * from /dev/ptmx and starts getty on it.  Logging out closes the connection;
 * losing the connection hangs up the session.  There are as many as memory
 * and the process table allow.
 *
 * telnetd [-f] [-b] [-u user] [-l program] [port]: -f stays in the
 * foreground.  -l runs that program on each terminal instead of getty, -u as
 * that user.  -b offers the client binary transmission, for file transfers.
 * Written with the standard socket and pty calls, but for the system's own
 * utmp record. */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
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
#include <libc.h>		/* getpwnam */

#define IAC 255
#define DONT 254
#define DO 253
#define WONT 252
#define WILL 251
#define SB 250
#define IP 244
#define SE 240
#define BINARY 0
#define ECHO 1
#define SGA 3

static int net, pty;
static int binary, rawin;		/* -b; the client has agreed to send binary */
static char *prog, *user;		/* -l, -u */
static struct passwd pw;
static unsigned char out[1024];		/* for the client */
static unsigned outn;
static unsigned char in[256];		/* for the terminal */
static unsigned inn;

static void option(int verb, int opt)
{
	if (outn + 3 <= sizeof out) {
		out[outn++] = IAC;
		out[outn++] = verb;
		out[outn++] = opt;
	}
}

/* What the client typed, through the telnet protocol. */
static void typed(const unsigned char *b, int n)
{
	static int state, verb, cr;
	int i, c;
	for (i = 0; i < n; i++) {
		c = b[i];
		switch (state) {
		case 0:
			if (c == IAC) {
				state = 1;
				continue;
			}
			if (cr && (c == 0 || c == '\n')) {	/* CR NUL, CR LF: CR */
				cr = 0;
				continue;
			}
		key:
			if (inn < sizeof in)
				in[inn++] = c;
			cr = c == '\r' && !rawin;
			state = 0;
			continue;
		case 1:
			if (c == IAC)
				goto key;
			if (c == IP) {
				c = 3;			/* ^C */
				goto key;
			}
			state = c == SB ? 3 : c >= WILL ? 2 : 0;
			verb = c;
			continue;
		case 2:		/* we offered to echo and to suppress go-ahead */
			if (c == BINARY && binary) {	/* offered both ways at the start */
				if (verb == WILL)
					rawin = 1;
				else if (verb == WONT)
					rawin = 0;
				state = 0;
				continue;
			}
			if (verb == DO && c != ECHO && c != SGA)
				option(WONT, c);
			if (verb == WILL)
				option(c == SGA ? DO : DONT, c);
			state = 0;
			continue;
		case 3:
			if (c == IAC)
				state = 4;
			continue;
		default:
			state = c == SE ? 0 : 3;
		}
	}
}

/* getty on the terminal, as init would start it; or the program of -l. */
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
	if (prog) {
		if (user && (setgid(pw.gid) < 0 || setuid(pw.uid) < 0))
			_exit(1);
		chdir(user ? pw.home : "/");
		setenv("PATH", "/bin", 1);
		setenv("TERM", "vt100", 1);
		if (user) {
			setenv("USER", pw.name, 1);
			setenv("HOME", pw.home, 1);
		}
		av[0] = strrchr(prog, '/') ? strrchr(prog, '/') + 1 : prog;
		av[1] = 0;
		execv(prog, av);
		_exit(1);
	}
	av[0] = "getty";
	av[1] = (char *)line + 5;
	av[2] = 0;
	execv("/etc/getty", av);
	_exit(1);
}

/* Who is logged in there: name, or nobody any more. */
static void account(const char *line, const char *name)
{
	struct stat st;
	struct utmp u;
	int fd;
	if (stat(line, &st) < 0 || (fd = open("/etc/utmp", O_WRONLY)) < 0)
		return;
	memset(&u, 0, sizeof u);
	if (name) {
		strncpy(u.name, name, sizeof u.name);
		strncpy(u.line, line + 5, sizeof u.line);
		u.time = time(0);
	}
	lseek(fd, (long)(st.st_rdev & 0377) * sizeof u, SEEK_SET);
	write(fd, &u, sizeof u);
	close(fd);
}

static void relay(void);

static void session(void)
{
	char line[16];
	if ((pty = posix_openpt(O_RDWR)) < 0) {
		static const char full[] = "No free terminals\r\n";
		write(net, full, sizeof full - 1);
		return;
	}
	strcpy(line, ptsname(pty));
	getty(line);
	if (user)		/* getty's login does this itself */
		account(line, user);
	relay();
	/* the record goes first: once closed, the pty may be the next caller's */
	account(line, 0);
	close(pty);		/* hangs up whatever is left */
}

static void relay(void)
{
	unsigned char b[256];
	struct pollfd p[2];
	int n, i, k;

	option(WILL, ECHO);
	option(WILL, SGA);
	if (binary) {
		option(WILL, BINARY);
		option(DO, BINARY);
	}
	for (;;) {
		p[0].fd = net;
		p[0].events = (inn < sizeof in - 64 ? POLLIN : 0) | (outn ? POLLOUT : 0);
		p[1].fd = pty;
		p[1].events = (outn < sizeof out / 2 ? POLLIN : 0) | (inn ? POLLOUT : 0);
		if (poll(p, 2, -1) < 0 && errno != EINTR)
			return;
		if (p[0].revents & (POLLIN | POLLHUP | POLLERR) && inn < sizeof in - 64) {
			if ((n = read(net, b, sizeof in - 64 - inn)) <= 0)
				return;		/* the connection is gone: close hangs up */
			typed(b, n);
		}
		if (inn && (k = write(pty, in, inn)) > 0) {
			memmove(in, in + k, inn - k);
			inn -= k;
		}
		if (p[1].revents & POLLIN) {
			n = read(pty, b, (sizeof out - outn) / 2 < sizeof b ? (sizeof out - outn) / 2 : sizeof b);
			if (n == 0) {		/* logged out */
				while (outn && (k = write(net, out, outn)) > 0) {
					memmove(out, out + k, outn - k);
					outn -= k;
				}
				return;
			}
			for (i = 0; i < n; i++) {
				out[outn++] = b[i];
				if (b[i] == IAC)
					out[outn++] = IAC;
			}
		}
		if (outn && (k = write(net, out, outn)) > 0) {
			memmove(out, out + k, outn - k);
			outn -= k;
		}
	}
}

int main(int argc, char **argv)
{
	struct sockaddr_in sin;
	int s, one = 1, fg = 0, port = 23, pid;

	while (argc > 1) {
		if (!strcmp(argv[1], "-f"))
			fg = 1;
		else if (!strcmp(argv[1], "-b"))
			binary = 1;
		else if (!strcmp(argv[1], "-l") && argc > 2)
			prog = argv[2], argc--, argv++;
		else if (!strcmp(argv[1], "-u") && argc > 2)
			user = argv[2], argc--, argv++;
		else if (argv[1][0] < '0' || argv[1][0] > '9') {
			dprintf(2, "usage: telnetd [-f] [-b] [-u user] [-l program] [port]\n");
			return 2;
		} else
			port = atoi(argv[1]);
		argc--, argv++;
	}
	if (user && (!prog || !getpwnam(user, &pw))) {
		dprintf(2, prog ? "telnetd: %s: no such user\n" : "telnetd: -u %s needs -l\n", user);
		return 2;
	}
	if ((s = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
		perror("telnetd: socket");
		return 1;
	}
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
	memset(&sin, 0, sizeof sin);
	sin.sin_family = AF_INET;
	sin.sin_addr.s_addr = htonl(INADDR_ANY);
	sin.sin_port = htons(port);
	if (bind(s, (struct sockaddr *)&sin, sizeof sin) < 0 || listen(s, 4) < 0) {
		perror("telnetd");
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
			if (errno == EINTR || errno == ECONNABORTED)
				continue;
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
