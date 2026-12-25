#include <libc.h>
int main(void)
{
	rndsave();
	reboot();
	perror("reboot");
	return 1;
}
