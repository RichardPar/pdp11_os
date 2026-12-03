#include <stdarg.h>
#include "kernel.h"

static void num(u32 v, u16 base)
{
	char b[12];
	int i = 0;
	do {
		b[i++] = "0123456789abcdef"[(u16)(v % base)];
		v /= base;
	} while (v);
	while (i)
		cnputc(b[--i]);
}

/* %s %c %d %u %o %x, and l (32-bit).  Polled console output. */
void printf(const char *f, ...)
{
	va_list ap;
	va_start(ap, f);
	for (; *f; f++) {
		int l = 0;
		if (*f != '%') {
			if (*f == '\n')
				cnputc('\r');
			cnputc(*f);
			continue;
		}
		if (*++f == 'l')
			l = 1, f++;
		if (*f == 's') {
			const char *s = va_arg(ap, char *);
			while (*s)
				cnputc(*s++);
		} else if (*f == 'c')
			cnputc(va_arg(ap, int));
		else
			num(l ? va_arg(ap, u32) : (u32)va_arg(ap, u16),
			    *f == 'o' ? 8 : *f == 'x' ? 16 : 10);
	}
	va_end(ap);
}

void panic(const char *s)
{
	spl(0340);
	printf("\npanic: %s\n", s);
	for (;;)
		cpuhalt();
}
