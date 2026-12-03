#ifndef TIME_H
#define TIME_H
#include <sys/types.h>
#include <sys/abi.h>		/* struct timespec, CLOCK_* */
#ifndef NULL
#define NULL ((void *)0)
#endif
#define CLOCKS_PER_SEC 60L
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
typedef int clockid_t;
time_t time(time_t *), mktime(struct tm *), timegm(struct tm *);
struct tm *gmtime(const time_t *), *localtime(const time_t *);
struct tm *gmtime_r(const time_t *, struct tm *), *localtime_r(const time_t *, struct tm *);
char *asctime(const struct tm *), *ctime(const time_t *);
size_t strftime(char *, size_t, const char *, const struct tm *);
long difftime(time_t, time_t);		/* no floating point: seconds */
clock_t clock(void);
int clock_gettime(clockid_t, struct timespec *), clock_settime(clockid_t, const struct timespec *);
int nanosleep(const struct timespec *, struct timespec *);
#endif
