/* Directories, read by name: opendir, readdir, rewinddir, closedir.
 *
 * This system's own directories are struct dirents, 16 bytes each, names of
 * DIRSIZ at most.  A remote mount (extmount) gives names of up to NAME_MAX:
 * its listing starts with a struct dirent of inode 0 named "\377L" (which a
 * reader of struct dirents passes over), and after it each name is
 *	inode (2 bytes), length (1), the name, a pad to an even length.
 * A read of the directory returns whole entries. */
#include <libc.h>

DIR *opendir(const char *path)
{
	DIR *d;
	int fd = open(path, O_RDONLY);
	struct stat s;
	if (fd < 0)
		return 0;
	if (fstat(fd, &s) < 0 || !S_ISDIR(s.st_mode)) {
		close(fd);
		errno = ENOTDIR;
		return 0;
	}
	if (!(d = malloc(sizeof *d))) {
		close(fd);
		errno = ENOMEM;
		return 0;
	}
	d->fd = fd;
	d->n = d->i = 0;
	d->first = 1;
	d->lng = 0;
	return d;
}

void rewinddir(DIR *d)
{
	lseek(d->fd, 0L, 0);
	d->n = d->i = 0;
	d->first = 1;
	d->lng = 0;
}

int closedir(DIR *d)
{
	int r = close(d->fd);
	free(d);
	return r;
}

struct direct *readdir(DIR *d)
{
	unsigned char *p;
	int k;
	for (;;) {
		if (d->i >= d->n) {
			if ((d->n = read(d->fd, d->b, sizeof d->b)) <= 0)
				return 0;
			d->i = 0;
			if (d->first && d->n >= 16 && !d->b[0] && !d->b[1] && (unsigned char)d->b[2] == 0377 &&
			    d->b[3] == 'L') {
				d->lng = 1;
				d->i = 16;
			}
			d->first = 0;
		}
		p = (unsigned char *)d->b + d->i;
		if (d->lng) {
			if (d->i + 3 > d->n || d->i + (k = (3 + p[2] + 1) & ~1) > d->n) {
				d->i = d->n;		/* broken: none more in this piece */
				continue;
			}
			d->e.d_ino = p[0] | p[1] << 8;
			d->e.d_namlen = p[2];
			memcpy(d->e.d_name, p + 3, p[2]);
		} else {
			if (d->i + 16 > d->n) {
				d->i = d->n;
				continue;
			}
			k = 16;
			d->e.d_ino = p[0] | p[1] << 8;
			for (d->e.d_namlen = 0; d->e.d_namlen < DIRSIZ && p[2 + d->e.d_namlen]; d->e.d_namlen++)
				d->e.d_name[d->e.d_namlen] = p[2 + d->e.d_namlen];
		}
		d->i += k;
		d->e.d_name[d->e.d_namlen] = 0;
		if (d->e.d_ino)
			return &d->e;
	}
}

/* The longest name a directory can hold: NAME_MAX where it lists in the long
 * form, DIRSIZ otherwise (or when it cannot be read). */
int namemax(const char *dir)
{
	DIR *d = opendir(*dir ? dir : ".");
	int n = DIRSIZ;
	if (d) {
		readdir(d);
		if (d->lng)
			n = NAME_MAX;
		closedir(d);
	}
	return n;
}

/* Whether the last part of path fits in its directory, so that the kernel
 * will not cut it (and two files become one). */
int namefits(const char *path)
{
	char d[PATH_MAX];		/* on the stack: only while here */
	const char *s = strrchr(path, '/');
	unsigned n = strlen(s ? s + 1 : path);
	if (n <= DIRSIZ)
		return 1;
	if (!s)
		return n <= (unsigned)namemax(".");
	if (s - path >= PATH_MAX)
		return 0;
	memcpy(d, path, s - path);
	d[s - path] = 0;
	return n <= (unsigned)namemax(*d ? d : "/");
}
