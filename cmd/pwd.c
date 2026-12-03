#include <libc.h>
int main(void)
{
	char path[256], t[256];
	struct stat d, up, e;
	struct dirent de;
	char name[DIRSIZ + 4];
	int fd;
	path[0] = 0;
	for (;;) {
		if (stat(".", &d) < 0 || stat("..", &up) < 0)
			goto bad;
		if (d.st_ino == up.st_ino && d.st_dev == up.st_dev)
			break;
		if (chdir("..") < 0 || (fd = open(".", O_RDONLY)) < 0)
			goto bad;
		for (;;) {
			if (read(fd, &de, sizeof de) != sizeof de)
				goto bad;
			if (!de.d_ino)
				continue;
			if (d.st_dev == up.st_dev) {
				if (de.d_ino == d.st_ino)
					break;
				continue;
			}
			/* a mounted disk: the entry has the covered inode's number */
			memcpy(name, de.d_name, DIRSIZ);
			name[DIRSIZ] = 0;
			if (stat(name, &e) == 0 && e.st_dev == d.st_dev && e.st_ino == d.st_ino)
				break;
		}
		close(fd);
		memcpy(name, de.d_name, DIRSIZ);
		name[DIRSIZ] = 0;
		if (strlen(path) + strlen(name) + 2 > sizeof path)
			goto bad;
		strcpy(t, path);
		strcpy(path, "/");
		strcat(path, name);
		strcat(path, t);
	}
	printf("%s\n", *path ? path : "/");
	return 0;
bad:
	perror("pwd");
	return 1;
}
