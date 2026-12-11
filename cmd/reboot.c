#include <libc.h>
int main(void)
{
	reboot();
	perror("reboot");
	return 1;
}
