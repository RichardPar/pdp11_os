#include <libc.h>
int main(void)
{
	halt();
	perror("halt");
	return 1;
}
