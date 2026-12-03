#include <libc.h>

void __assert(const char *e, const char *file, int line)
{
	fprintf(stderr, "%s:%d: assertion failed: %s\n", file, line, e);
	abort();
}
