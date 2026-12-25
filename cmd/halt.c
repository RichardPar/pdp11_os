#include <libc.h>
int main(void)
{
	rndsave();
	halt();
	perror("halt");
	return 1;
}
