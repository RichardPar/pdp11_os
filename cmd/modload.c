/* modload file, modunload, lsmod: the kernel's network driver module. */
#include <libc.h>
int main(int argc, char **argv)
{
	char *me = basename(argv[0]);
	struct modinfo m;

	if (!strcmp(me, "lsmod")) {
		if (getmod(&m) == 0)
			printf("%s: text %u, data %u, %u open\n", m.name, m.text, m.data, m.open);
		return 0;
	}
	if (!strcmp(me, "modunload")) {
		if (modunload() < 0) {
			fdprintf(2, "modunload: %s\n", errno == ENODEV ? "no module loaded" : strerror(errno));
			return 1;
		}
		return 0;
	}
	if (argc != 2) {
		fdprintf(2, "usage: modload file\n");
		return 1;
	}
	if (modload(argv[1]) < 0) {
		fdprintf(2, "modload: %s: %s\n", argv[1],
			errno == ENOEXEC ? "not a module for this kernel" :
			errno == ENODEV ? "its hardware is not fitted" :
			errno == EBUSY ? "a module is already loaded" : strerror(errno));
		return 1;
	}
	return 0;
}
