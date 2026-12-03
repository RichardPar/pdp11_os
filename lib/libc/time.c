/* <time.h> and <sys/time.h>: UTC only. */
#include <libc.h>
#include <sys/time.h>


int clock_gettime(clockid_t c, struct timespec *t) { return clockget(c, t); }
int clock_settime(clockid_t c, const struct timespec *t)
{
	if (c != CLOCK_REALTIME) {
		errno = EINVAL;
		return -1;
	}
	return stime(t->tv_sec);
}
int gettimeofday(struct timeval *tv, void *tz)
{
	struct timespec t;
	(void)tz;
	clockget(CLOCK_REALTIME, &t);
	tv->tv_sec = t.tv_sec;
	tv->tv_usec = t.tv_nsec / 1000;
	return 0;
}
int settimeofday(const struct timeval *tv, const void *tz)
{
	(void)tz;
	return stime(tv->tv_sec + (tv->tv_usec >= 500000L));
}
clock_t clock(void)
{
	struct timespec t;
	clockget(CLOCK_MONOTONIC, &t);
	return t.tv_sec * CLOCKS_PER_SEC + t.tv_nsec / (1000000000L / CLOCKS_PER_SEC);
}
long difftime(time_t a, time_t b) { return a - b; }

int nanosleep(const struct timespec *t, struct timespec *left)
{
	long ms = t->tv_sec * 1000 + t->tv_nsec / 1000000;
	if (left)
		left->tv_sec = left->tv_nsec = 0;
	return kpoll(0, 0, ms) < 0 ? -1 : 0;
}
int usleep(useconds_t us) { return kpoll(0, 0, (long)((us + 999) / 1000)) < 0 ? -1 : 0; }

static const char mlen[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
#define LEAP(y) ((y) % 4 == 0 && ((y) % 100 != 0 || (y) % 400 == 0))

struct tm *gmtime_r(const time_t *tp, struct tm *tm)
{
	long t = *tp, d = t / 86400, s = t % 86400;
	int y = 1970, m = 0, len;
	if (s < 0)
		s += 86400, d--;
	tm->tm_wday = (int)((d + 4) % 7);
	if (tm->tm_wday < 0)
		tm->tm_wday += 7;
	while (d >= (len = LEAP(y) ? 366 : 365))
		d -= len, y++;
	while (d < 0)
		d += LEAP(y - 1) ? 366 : 365, y--;
	tm->tm_yday = (int)d;
	while (d >= (len = mlen[m] + (m == 1 && LEAP(y))))
		d -= len, m++;
	tm->tm_year = y - 1900;
	tm->tm_mon = m;
	tm->tm_mday = (int)d + 1;
	tm->tm_hour = (int)(s / 3600);
	tm->tm_min = (int)(s / 60 % 60);
	tm->tm_sec = (int)(s % 60);
	tm->tm_isdst = 0;
	return tm;
}
static struct tm tmbuf;
struct tm *gmtime(const time_t *t) { return gmtime_r(t, &tmbuf); }
struct tm *localtime_r(const time_t *t, struct tm *tm) { return gmtime_r(t, tm); }	/* UTC */
struct tm *localtime(const time_t *t) { return gmtime_r(t, &tmbuf); }

time_t timegm(struct tm *tm)
{
	long d = 0;
	int y, m, mon = tm->tm_mon, year = tm->tm_year + 1900;
	year += mon / 12;
	if ((mon %= 12) < 0)
		mon += 12, year--;
	for (y = 1970; y < year; y++)
		d += LEAP(y) ? 366 : 365;
	for (y = year; y < 1970; y++)
		d -= LEAP(y) ? 366 : 365;
	for (m = 0; m < mon; m++)
		d += mlen[m] + (m == 1 && LEAP(year));
	d += tm->tm_mday - 1;
	return ((d * 24 + tm->tm_hour) * 60 + tm->tm_min) * 60L + tm->tm_sec;
}
time_t mktime(struct tm *tm)
{
	time_t t = timegm(tm);
	gmtime_r(&t, tm);
	return t;
}

static const char days[] = "SunMonTueWedThuFriSat", months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";

char *asctime(const struct tm *tm)
{
	static char b[28];
	sprintf(b, "%.3s %.3s %2d %02d:%02d:%02d %d\n", days + 3 * tm->tm_wday,
		months + 3 * tm->tm_mon, tm->tm_mday, tm->tm_hour, tm->tm_min,
		tm->tm_sec, tm->tm_year + 1900);
	return b;
}
char *ctime(const time_t *t) { return asctime(gmtime(t)); }

size_t strftime(char *s, size_t n, const char *f, const struct tm *tm)
{
	size_t i = 0;
	char b[32];
	const char *p;
	for (; *f && i + 1 < n; f++) {
		if (*f != '%') {
			s[i++] = *f;
			continue;
		}
		p = b;
		switch (*++f) {
		case 'a': sprintf(b, "%.3s", days + 3 * tm->tm_wday); break;
		case 'b': case 'h': sprintf(b, "%.3s", months + 3 * tm->tm_mon); break;
		case 'd': sprintf(b, "%02d", tm->tm_mday); break;
		case 'e': sprintf(b, "%2d", tm->tm_mday); break;
		case 'H': sprintf(b, "%02d", tm->tm_hour); break;
		case 'M': sprintf(b, "%02d", tm->tm_min); break;
		case 'S': sprintf(b, "%02d", tm->tm_sec); break;
		case 'm': sprintf(b, "%02d", tm->tm_mon + 1); break;
		case 'y': sprintf(b, "%02d", tm->tm_year % 100); break;
		case 'Y': sprintf(b, "%d", tm->tm_year + 1900); break;
		case 'j': sprintf(b, "%03d", tm->tm_yday + 1); break;
		case 'Z': p = "UTC"; break;
		case 'z': p = "+0000"; break;
		case 'T': sprintf(b, "%02d:%02d:%02d", tm->tm_hour, tm->tm_min, tm->tm_sec); break;
		case 'D': sprintf(b, "%02d/%02d/%02d", tm->tm_mon + 1, tm->tm_mday, tm->tm_year % 100); break;
		case 'F': sprintf(b, "%d-%02d-%02d", tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday); break;
		case 'c': p = asctime(tm); sprintf(b, "%.24s", p); p = b; break;
		case 's': { time_t t = timegm((struct tm *)tm); sprintf(b, "%ld", t); break; }
		case 'n': p = "\n"; break;
		case 't': p = "\t"; break;
		case '%': p = "%"; break;
		default: p = ""; break;
		}
		while (*p && i + 1 < n)
			s[i++] = *p++;
	}
	if (!n)
		return 0;
	s[i] = 0;
	return *f ? 0 : i;
}
