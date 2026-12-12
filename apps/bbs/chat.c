/* The chat room: chat.log, to which each line is one appended write.  Every
 * node looks at the end of it once a second. */
#include "bbs.h"

const char *chatname = "?";
static u32 pos;
static int in;

static void say(const char *fmt, const char *s)
{
	char b[200];
	int fd, n = snprintf(b, sizeof b, fmt, chatname, s);
	if (n >= (int)sizeof b) {
		n = sizeof b - 1;
		b[n - 1] = '\n';
	}
	if ((fd = open("chat.log", O_WRONLY | O_APPEND | O_CREAT, 0600)) >= 0) {
		write(fd, b, n);
		close(fd);
	}
}

/* Show what has been said since. */
static void look(void)
{
	static struct rd r;
	char l[200];
	struct stat st;
	int any = 0;
	if (stat("chat.log", &st) < 0 || st.st_size == pos)
		return;
	if (st.st_size < pos)		/* begun again */
		pos = 0;
	if (rdopen(&r, "chat.log") < 0)
		return;
	lseek(r.fd, pos, SEEK_SET);
	while (rdline(&r, l, sizeof l) >= 0) {
		if (!any++)
			interrupt();
		out("%s\n", l);
	}
	pos = st.st_size;
	if (r.fd > 0) {
		pos = lseek(r.fd, 0L, SEEK_CUR);
		rdclose(&r);
	}
	if (any)
		resume();
}

static void (*before)(void);
static void ticking(void)
{
	if (before)
		before();
	look();
}

void chat(void)
{
	char b[140];
	struct node d;
	struct stat st;
	int i, fd, n = 0;

	if (in)				/* called to it from itself */
		return;
	in = 1;
	if (lock("chat")) {
		for (i = 0; i < MAXNODE; i++)
			if (nodeget(i, &d) && !strcmp(d.what, "Chat"))
				n++;
		/* nobody else there: start afresh once it has grown */
		if (n < 2 && stat("chat.log", &st) == 0 && st.st_size > 20000L &&
		    (fd = open("chat.log", O_WRONLY | O_TRUNC)) >= 0)
			close(fd);
		unlock("chat");
	}
	out("|11Chat room|07: type and press Enter.  |15/w|07 who is here, |15/q|07 leave.\n");
	pos = stat("chat.log", &st) == 0 ? st.st_size : 0;
	say("* %s has come in%s\n", "");
	before = ontick;
	ontick = ticking;
	look();
	for (;;) {
		i = ask("|10> |07", b, sizeof b, 0);
		if (!strcasecmp(b, "/q"))
			break;
		if (!strcasecmp(b, "/w")) {
			for (i = 0; i < MAXNODE; i++)
				if (nodeget(i, &d))
					out("  %2d  %-23s %s\n", i + 1, d.user, d.what);
			continue;
		}
		if (!i)
			continue;
		clean(b);
		if (color)		/* the line just typed comes back with the name */
			out("\033[A\r\033[K");
		say("%s: %s\n", b);
		look();
	}
	ontick = before;
	say("* %s has left%s\n", "");
	in = 0;
}
