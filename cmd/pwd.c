#include <libc.h>
int main(void)
{
	char *p = getcwd(0, 0);
	if (!p) {
		perror("pwd");
		return 1;
	}
	printf("%s\n", p);
	return 0;
}
