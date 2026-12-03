/* exit, atexit, abort. */
#include <libc.h>

static void (*atx[8])(void);
static int natx;

int atexit(void (*f)(void))
{
	if (natx == 8)
		return -1;
	atx[natx++] = f;
	return 0;
}

void exit(int c)
{
	while (natx)
		atx[--natx]();
	if (__stdio_flush)
		__stdio_flush();
	_exit(c);
}
void _Exit(int c) { _exit(c); }

void abort(void)
{
	if (__stdio_flush)
		__stdio_flush();
	signal(SIGABRT, SIG_DFL);
	kill(getpid(), SIGABRT);
	_exit(134);
}


