/* What px takes from 2.11BSD's libc and ours lacks: times().  Our clock counts the time since the
 * system started, not the time spent by the process, so the "seconds cpu time" is the elapsed time
 * since the program began. */
#include <time.h>

extern int clockget(int, struct timespec *);

struct tms { long tms_utime, tms_stime, tms_cutime, tms_cstime; };

static long start = -1;

static long ticks(void)
{
	struct timespec ts;

	clockget(1, &ts);
	return ts.tv_sec * 60L + ts.tv_nsec / 16666667L;
}

long times(struct tms *t)
{
	long now = ticks();

	if (start < 0)
		start = now;
	t->tms_utime = now - start;
	t->tms_stime = t->tms_cutime = t->tms_cstime = 0;
	return now;
}

/* px's long division, without an FP11 (the FP11 does it in 12div.s and 13mod.s): the divisor is first */
long pxldiv(long b, long a)
{
	return a / b;
}

long pxlmod(long b, long a)
{
	return a % b;
}
