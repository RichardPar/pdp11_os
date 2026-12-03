#include <libc.h>
int main(int argc, char **argv)
{
	if (argc != 3 || link(argv[1], argv[2]) < 0) {
		perror("ln");
		return 1;
	}
	return 0;
}
