#include <libc.h>
int main(void)
{
	struct passwd p;
	printf("uid=%u(%s) gid=%u euid=%u\n", getuid(),
	       getpwuid(getuid(), &p) ? p.name : "?", getgid(), geteuid());
	return 0;
}
