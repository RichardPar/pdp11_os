/* dd [if=file] [of=file] [bs=n] [count=n] [skip=n] [seek=n] [conv=notrunc]
 * Copy in blocks of bs bytes (default 512).  Numbers take b (512), k (1024) or
 * m (1048576) after them.  skip and seek count blocks of bs, on the input and
 * the output.  The output is cut to nothing first unless seek or conv=notrunc is
 * given.  A summary goes to the error output. */
#include <libc.h>

static long num(const char *s, const char *what)
{
	char *e;
	long v = strtol(s, &e, 10);
	if (*e == 'b' || *e == 'k' || *e == 'm') {
		v *= *e == 'b' ? 512L : *e == 'k' ? 1024L : 1048576L;
		e++;
	}
	if (*e || v < 0) {
		fdprintf(2, "dd: bad %s: %s\n", what, s);
		exit(1);
	}
	return v;
}

int main(int argc, char **argv)
{
	const char *inf = 0, *outf = 0;
	long bs = 512, count = -1, skip = 0, seek = 0, nfull = 0, npart = 0, ofull = 0, opart = 0, bytes = 0;
	int notrunc = 0, in = 0, out = 1, i, r, w, rc = 0;
	char *buf;
	for (i = 1; i < argc; i++) {
		char *a = argv[i], *v = strchr(a, '=');
		if (!v) {
			fdprintf(2, "usage: dd [if=file] [of=file] [bs=n] [count=n] [skip=n] [seek=n] [conv=notrunc]\n");
			return 1;
		}
		*v++ = 0;
		if (!strcmp(a, "if"))
			inf = v;
		else if (!strcmp(a, "of"))
			outf = v;
		else if (!strcmp(a, "bs"))
			bs = num(v, "bs");
		else if (!strcmp(a, "count"))
			count = num(v, "count");
		else if (!strcmp(a, "skip"))
			skip = num(v, "skip");
		else if (!strcmp(a, "seek"))
			seek = num(v, "seek");
		else if (!strcmp(a, "conv") && !strcmp(v, "notrunc"))
			notrunc = 1;
		else {
			fdprintf(2, "dd: unknown operand %s\n", a);
			return 1;
		}
	}
	if (bs < 1 || bs > 30720L) {
		fdprintf(2, "dd: bs must be from 1 to 30720\n");
		return 1;
	}
	if (!(buf = malloc((unsigned)bs))) {
		fdprintf(2, "dd: not enough memory\n");
		return 1;
	}
	if (inf && (in = open(inf, O_RDONLY)) < 0) {
		perror(inf);
		return 1;
	}
	if (outf && (out = open(outf, O_WRONLY | O_CREAT | (notrunc || seek ? 0 : O_TRUNC), 0644)) < 0) {
		perror(outf);
		return 1;
	}
	if (skip && lseek(in, skip * bs, 0) < 0) {	/* not seekable: read and drop */
		for (; skip > 0; skip--)
			if (read(in, buf, (unsigned)bs) <= 0)
				break;
	}
	if (seek && lseek(out, seek * bs, 0) < 0) {
		perror("dd: seek");
		return 1;
	}
	while (count != 0) {
		if ((r = read(in, buf, (unsigned)bs)) < 0) {
			perror(inf ? inf : "dd");
			rc = 1;
			break;
		}
		if (!r)
			break;
		for (w = 0; w < r;) {
			int k = write(out, buf + w, r - w);
			if (k <= 0) {
				perror(outf ? outf : "dd");
				rc = 1;
				goto done;
			}
			w += k;
		}
		if (r == bs)
			nfull++, ofull++;
		else
			npart++, opart++;
		bytes += r;
		if (count > 0)
			count--;
	}
done:
	fdprintf(2, "%ld+%ld records in\n%ld+%ld records out\n%ld bytes copied\n", nfull, npart, ofull, opart, bytes);
	return rc;
}
