#include <libc.h>

time_t time(time_t *t)
{
	time_t v = ktime();
	if (t)
		*t = v;
	return v;
}
