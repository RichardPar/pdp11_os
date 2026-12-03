/* sscanf: %d %i %u %o %x %s %c %[...] %n, with l, h and widths */
#include <libc.h>
#include <ctype.h>

int sscanf(const char *in, const char *f, ...)
{
	va_list ap;
	const char *s = in;
	int got = 0, w, l, skip, neg, base, k;
	unsigned long v;
	char *t;

	va_start(ap, f);
	for (; *f; f++) {
		if (isspace((unsigned char)*f)) {
			while (isspace((unsigned char)*s))
				s++;
			continue;
		}
		if (*f != '%' || f[1] == '%') {
			if (*f == '%')
				f++;
			if (*s != *f)
				break;
			s++;
			continue;
		}
		f++;
		skip = *f == '*';
		if (skip)
			f++;
		for (w = 0; *f >= '0' && *f <= '9'; f++)
			w = w * 10 + *f - '0';
		for (l = 0; *f == 'l' || *f == 'h'; f++)
			l += *f == 'l';
		if (*f == 'n') {
			if (!skip)
				*va_arg(ap, int *) = s - in;
			continue;
		}
		if (*f != 'c' && *f != '[')
			while (isspace((unsigned char)*s))
				s++;
		if (!*s)
			break;
		if (!w)
			w = *f == 'c' ? 1 : 32767;
		if (*f == 's' || *f == 'c' || *f == '[') {
			int not = 0;
			const char *set = 0, *e;
			if (*f == '[') {
				set = ++f;
				if (*f == '^')
					not = 1, set = ++f;
				if (*f == ']')
					f++;
				while (*f && *f != ']')
					f++;
			}
			e = f;
			t = skip ? 0 : va_arg(ap, char *);
			for (k = 0; k < w && *s; k++, s++) {
				if (*f == 's' && isspace((unsigned char)*s))
					break;
				if (set) {
					const char *p;
					int in_set = 0;
					for (p = set; p < e; p++)
						if (*p == *s)
							in_set = 1;
					if (in_set == not)
						break;
				}
				if (t)
					*t++ = *s;
			}
			if (!k)
				break;
			if (t && *f != 'c')
				*t = 0;
			got += !skip;
			continue;
		}
		base = *f == 'o' ? 8 : *f == 'x' ? 16 : *f == 'i' ? 0 : 10;
		v = strtoul(s + (neg = *s == '-'), &t, base);
		if (t == s + neg)
			break;
		if (*s == '+' && t == s + 1)
			break;
		s = t;
		if (neg)
			v = -v;
		if (!skip) {
			if (l)
				*va_arg(ap, unsigned long *) = v;
			else
				*va_arg(ap, unsigned *) = (unsigned)v;
			got++;
		}
	}
	va_end(ap);
	return got ? got : (*s ? 0 : EOF);
}
