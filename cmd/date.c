/* date, or (root) date YYYYMMDDhhmm[ss] in UTC */
#include <libc.h>
static int num(char *s, int n) { int v = 0; while (n--) v = v * 10 + *s++ - '0'; return v; }
int main(int argc, char **argv)
{
	static const int cum[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
	if (argc > 1) {
		char *s = argv[1];
		int n = strlen(s), i, y, m;
		long t;
		for (i = 0; i < n && s[i] >= '0' && s[i] <= '9'; i++)
			;
		if (i != n || (n != 12 && n != 14) || (y = num(s, 4)) < 1970 || y > 2037 ||
		    (m = num(s + 4, 2)) < 1 || m > 12) {
			fdprintf(2, "usage: date [YYYYMMDDhhmm[ss]]\n");
			return 1;
		}
		t = (y - 1970) * 365L + (y - 1969) / 4 + cum[m - 1] + (m > 2 && y % 4 == 0)
		    + num(s + 6, 2) - 1;
		t = t * 86400 + num(s + 8, 2) * 3600L + num(s + 10, 2) * 60 + (n == 14 ? num(s + 12, 2) : 0);
		if (stime(t) < 0) {
			perror("date");
			return 1;
		}
	}
	printf("%s UTC\n", timestr(time(0)));
	return 0;
}
