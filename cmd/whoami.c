#include <libc.h>
int main(void)
{
	struct passwd p;
	if (!getpwuid(geteuid(), &p)) {
		fprintf(2, "whoami: no name for uid %u\n", geteuid());
		return 1;
	}
	printf("%s\n", p.name);
	return 0;
}
