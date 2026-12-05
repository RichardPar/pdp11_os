/* PRINT USING.  Numeric fields: # digits, a point, commas, ** to fill with
 * stars, $$ a dollar before the number, ^^^^ an exponent, a minus after for
 * a trailing sign.  String fields: ! the first character, \   \ that many,
 * 'LLL 'RRR 'CCC left, right or centred, 'EEE that grows to fit.  Anything
 * else is printed as it is, and the format is used again for more values. */
#include "basic.h"

typedef void (*emitter)(const char *, unsigned);

static struct str *fmt;
static unsigned at;

void using_start(struct str *s)
{
	free(fmt);
	fmt = s;
	at = 0;
}

/* the length of the field starting at p, or 0 */
static unsigned fieldat(const char *p)
{
	const char *s = p;

	if (*p == '!')
		return 1;
	if (*p == '\\') {
		for (s++; *s == ' '; s++)
			;
		return *s == '\\' ? s - p + 1 : 0;
	}
	if (*p == '\'') {
		char c = toupper(p[1]);
		if (c != 'L' && c != 'R' && c != 'C' && c != 'E')
			return 1;
		for (s++; toupper(*s) == c; s++)
			;
		return s - p;
	}
	if ((p[0] == '*' && p[1] == '*') || (p[0] == '$' && p[1] == '$'))
		s += 2;
	else if (*p != '#' && !(*p == '.' && p[1] == '#'))
		return 0;
	while (*s == '#' || *s == ',')
		s++;
	if (*s == '.')
		for (s++; *s == '#'; s++)
			;
	if (!strncmp(s, "^^^^", 4))
		s += 4;
	if (*s == '-')
		s++;
	return s - p;
}

/* copy text up to the next field; returns its length, 0 at the end */
static unsigned literal(emitter emit)
{
	unsigned n = 0;
	while (at < fmt->len && !(n = fieldat(fmt->s + at)))
		emit(fmt->s + at++, 1);
	return at < fmt->len ? n : 0;
}

static void repeat(emitter emit, char c, int n)
{
	while (n-- > 0)
		emit(&c, 1);
}

static void string(const char *f, unsigned width, const struct str *s, emitter emit)
{
	char kind = *f == '\'' && width > 1 ? toupper(f[1]) : 'L';
	unsigned len = s->len;

	if (len > width) {
		emit(s->s, kind == 'E' ? len : width);
		return;
	}
	if (kind == 'R')
		repeat(emit, ' ', width - len);
	else if (kind == 'C')
		repeat(emit, ' ', (width - len) / 2);
	emit(s->s, len);
	if (kind == 'L' || kind == 'E')
		repeat(emit, ' ', width - len);
	else if (kind == 'C')
		repeat(emit, ' ', width - len - (width - len) / 2);
}

static void number(const char *f, unsigned width, num n, emitter emit)
{
	char d[6], out[64], *o = out;
	int before = 0, after = 0, comma = 0, expo = 0, trail = 0, dot = 0;
	int stars = f[0] == '*', dollar = f[0] == '$';
	int point = 0, exp10 = 0, i, keep, neg = n_sign(n) < 0, len;
	unsigned k = 0;

	if (stars || dollar)
		before = 2, k = 2;
	for (; k < width && (f[k] == '#' || f[k] == ','); k++) {
		before++;
		comma |= f[k] == ',';
	}
	if (k < width && f[k] == '.')
		for (dot = 1, k++; k < width && f[k] == '#'; k++)
			after++;
	if (k < width && f[k] == '^')
		expo = 1, k += 4;
	trail = k < width && f[k] == '-';
	if (after > 20 || before > 30)
		fail(116, "PRINT USING format error");

	memset(d, '0', sizeof d);
	if (n_sign(n))
		point = n_digits(n_abs(n), d);
	if (expo && n_sign(n)) {	/* the digits fill the field */
		int want = before - (neg && !trail);
		if (want < 0)
			want = 0;
		exp10 = point - want;
		point = want;
	}
	/* round to the digits that will show */
	keep = point + after;
	if (keep < 6) {
		int up = keep >= 0 && d[keep] >= '5';
		for (i = keep < 0 ? 0 : keep; i < 6; i++)
			d[i] = '0';
		for (i = keep - 1; up && i >= 0; i--) {
			if (d[i] == '9')
				d[i] = '0';
			else
				d[i]++, up = 0;
		}
		if (up) {		/* 999.. became 1000.. */
			memset(d, '0', sizeof d);
			d[0] = '1';
			point = keep < 0 ? point : point + 1;
		}
	}
	/* a number that rounds to nothing has no sign */
	for (i = 0; i < 6 && d[i] == '0'; i++)
		;
	if (i == 6)
		neg = 0;

	if (neg && !trail)
		*o++ = '-';
	if (dollar)
		*o++ = '$';
	if (point > 30) {		/* far too big for any field */
		strcpy(o, "*");
		emit("%", 1);
		emit(out, o - out + 1);
		return;
	}
	if (point <= 0) {
		if (before > (neg && !trail) + dollar)
			*o++ = '0';
	} else
		for (i = 0; i < point; i++) {
			*o++ = i < 6 ? d[i] : '0';
			if (comma && i < point - 1 && (point - 1 - i) % 3 == 0)
				*o++ = ',';
		}
	if (dot)
		*o++ = '.';
	for (i = point; i < point + after; i++)
		*o++ = i >= 0 && i < 6 ? d[i] : '0';
	if (expo) {
		sprintf(o, "E%c%02d", exp10 < 0 ? '-' : '+', abs(exp10));
		o += strlen(o);
	}
	if (trail)
		*o++ = neg ? '-' : ' ';
	len = o - out;
	if (len > (int)width)
		emit("%", 1);		/* too big for its field */
	else
		repeat(emit, stars ? '*' : ' ', width - len);
	emit(out, len);
}

void using_value(struct value *v, emitter emit)
{
	unsigned width;
	const char *f;

	if (!fmt || !(width = literal(emit))) {
		at = 0;
		if (!fmt || !(width = literal(emit)))
			fail(116, "PRINT USING format error");
	}
	f = fmt->s + at;
	at += width;
	if ((*f == '!' || *f == '\\' || *f == '\'') != (v->t == T_STR))
		fail(116, "PRINT USING format error");
	if (v->t == T_STR)
		string(f, width, v->u.s, emit);
	else
		number(f, width, v->t == T_INT ? n_long(v->u.i) : v->u.n, emit);
}

void using_end(emitter emit)
{
	if (fmt)
		literal(emit);
	free(fmt);
	fmt = 0;
}
