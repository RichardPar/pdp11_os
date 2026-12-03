#ifndef SYS_TIME_H
#define SYS_TIME_H
#include <sys/types.h>
#include <sys/select.h>
struct timezone { int tz_minuteswest, tz_dsttime; };
int gettimeofday(struct timeval *, void *), settimeofday(const struct timeval *, const void *);
#define timerclear(t) ((t)->tv_sec = (t)->tv_usec = 0)
#define timerisset(t) ((t)->tv_sec || (t)->tv_usec)
#define timercmp(a, b, CMP) ((a)->tv_sec == (b)->tv_sec ? (a)->tv_usec CMP (b)->tv_usec : (a)->tv_sec CMP (b)->tv_sec)
#define timeradd(a, b, r) do { (r)->tv_sec = (a)->tv_sec + (b)->tv_sec; \
	if (((r)->tv_usec = (a)->tv_usec + (b)->tv_usec) >= 1000000L) (r)->tv_sec++, (r)->tv_usec -= 1000000L; } while (0)
#define timersub(a, b, r) do { (r)->tv_sec = (a)->tv_sec - (b)->tv_sec; \
	if (((r)->tv_usec = (a)->tv_usec - (b)->tv_usec) < 0) (r)->tv_sec--, (r)->tv_usec += 1000000L; } while (0)
#endif
