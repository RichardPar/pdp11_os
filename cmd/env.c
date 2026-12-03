/* Print the environment. */
#include <libc.h>
int main(void)
{
	char **e;
	for (e = environ; *e; e++)
		printf("%s\n", *e);
	return 0;
}
