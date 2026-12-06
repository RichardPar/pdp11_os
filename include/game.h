/* Helpers for the games: raw keys, arrows, a millisecond clock. */
#ifndef GAME_H
#define GAME_H
#include <libc.h>
#define UNUSED __attribute__((unused))
#define K_UP 0x101
#define K_DOWN 0x102
#define K_RIGHT 0x103
#define K_LEFT 0x104
#define NL "\r\n"			/* raw mode does not turn \n into CR LF */

static int gm_saved = -1;
UNUSED static void gm_end(void)
{
	if (gm_saved >= 0) {
		fputs("\033[?25h\033[0m", stdout);
		flush();
		stty(0, gm_saved);
		gm_saved = -1;
	}
}
/* Keys one at a time, no echo, cursor hidden; 0 if this is no terminal. */
UNUSED static int gm_begin(void)
{
	if ((gm_saved = gtty(0)) < 0) {
		fdprintf(2, "this game needs a terminal\n");
		return 0;
	}
	stty(0, T_RAW);
	atexit(gm_end);
	fputs("\033[?25l", stdout);
	srand((unsigned)time(NULL));
	return 1;
}
UNUSED static int gm_ready(long ms)
{
	struct pollfd p;
	p.fd = 0, p.events = POLLIN, p.revents = 0;
	return kpoll(&p, 1, ms) > 0 && (p.revents & POLLIN);
}
UNUSED static int gm_getc(void)
{
	unsigned char c;
	return read(0, &c, 1) == 1 ? c : -1;
}
/* A key: a character, K_* for an arrow, 27 for a lone ESC, -1 at EOF. */
UNUSED static int gm_key(void)
{
	static int cr;
	int c, n;
	for (;;) {
		flush();
		c = gm_getc();
		n = cr;
		cr = c == '\r';
		if (c < 0)
			return -1;
		if (c == 0 || (c == '\n' && n))	/* telnet: CR NUL or CR LF */
			continue;
		if (c == '\r')
			return '\n';
		if (c != 033)
			return c;
		if (!gm_ready(80))
			return 033;
		c = gm_getc();
		if (c != '[' && c != 'O')
			continue;
		switch (gm_getc()) {
		case 'A': return K_UP;
		case 'B': return K_DOWN;
		case 'C': return K_RIGHT;
		case 'D': return K_LEFT;
		}
	}
}
UNUSED static long gm_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_REALTIME, &t);
	return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}
UNUSED static int rnd(int n)
{
	return (int)((unsigned)rand() % (unsigned)n);
}
#define AT(r, c) printf("\033[%d;%dH", (r), (c))
#define CLS() fputs("\033[2J\033[H", stdout)
#endif
