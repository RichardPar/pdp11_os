/* Buffered line input. */
#include <libc.h>

int rdopen(struct rd *r, const char *name)	/* NULL or "-": standard input */
{
	r->n = r->i = 0;
	r->fd = 0;
	if (name && strcmp(name, "-") && (r->fd = open(name, O_RDONLY)) < 0) {
		perror(name);
		return -1;
	}
	return 0;
}
void rdclose(struct rd *r)
{
	if (r->fd > 0)
		close(r->fd);
}
/* One line without its newline; its length, or -1 at the end.  A line longer
 * than max-1 comes in pieces. */
int rdline(struct rd *r, char *b, int max)
{
	int n = 0;
	while (n < max - 1) {
		if (r->i >= r->n) {
			r->i = 0;
			if ((r->n = read(r->fd, r->b, sizeof r->b)) <= 0) {
				r->n = 0;
				b[n] = 0;
				return n ? n : -1;
			}
		}
		if ((b[n] = r->b[r->i++]) == '\n')
			break;
		n++;
	}
	b[n] = 0;
	return n;
}
