/* The operations on whichever arithmetic this machine has, decimal
 * conversion, and the mathematical functions. */
#include <libc.h>
#include <ctype.h>
#include "num.h"

int usefpu;

static unsigned long bits(num a) { return (unsigned long)a.hi << 16 | a.lo; }
static num number(unsigned long v) { num r; r.hi = v >> 16; r.lo = v; return r; }

static num op(unsigned long (*soft)(unsigned long, unsigned long),
	      int (*hard)(num *, const num *, const num *), num a, num b)
{
	num r;
	if (usefpu) {
		if (hard(&r, &a, &b))
			numfail("Illegal number");
		return r;
	}
	r = number(soft(bits(a), bits(b)));
	if ((r.hi & 0x7fff) == 0x7fff && r.lo == 0xffff)	/* it stops at the largest */
		numfail("Illegal number");
	return r;
}
num n_add(num a, num b) { return op(decf_add, f11_add, a, b); }
num n_mul(num a, num b) { return op(decf_mul, f11_mul, a, b); }

num n_sub(num a, num b)
{
	if (usefpu)
		return op(decf_add, f11_sub, a, b);
	if (b.hi & 0x7f80)
		b.hi ^= 0x8000;
	return op(decf_add, f11_add, a, b);
}

num n_div(num a, num b)
{
	if (!(b.hi & 0x7f80))
		numfail("Division by 0");
	return op(decf_div, f11_div, a, b);
}

num n_long(long v)
{
	num r;
	if (!usefpu)
		return number(decf_fromu(v < 0 ? -(unsigned long)v : (unsigned long)v, v < 0));
	f11_flt(&r, &v);
	return r;
}

static int expo(num a) { return (a.hi >> 7) & 255; }
int n_sign(num a) { return !expo(a) ? 0 : a.hi & 0x8000 ? -1 : 1; }
num n_neg(num a) { if (expo(a)) a.hi ^= 0x8000; return a; }
num n_abs(num a) { a.hi &= 0x7fff; return a; }

long n_fix(num a)
{
	long v;
	if (expo(a) > 128 + 31)
		numfail("Integer error");
	if (usefpu)
		f11_fix(&v, &a);
	else
		v = decf_fix(bits(a));
	return v;
}

num n_trunc(num a)
{
	return expo(a) >= 128 + 24 ? a : n_long(n_fix(a));	/* no fraction left */
}

num n_int(num a)
{
	num t = n_trunc(a);
	return n_sign(a) < 0 && n_cmp(t, a) ? n_sub(t, n_long(1)) : t;
}

int n_cmp(num a, num b)
{
	int sa = n_sign(a), sb = n_sign(b), r = 0;
	if (sa != sb)
		return sa < sb ? -1 : 1;
	if (!sa)
		return 0;
	if ((a.hi & 0x7fff) != (b.hi & 0x7fff))
		r = (a.hi & 0x7fff) < (b.hi & 0x7fff) ? -1 : 1;
	else if (a.lo != b.lo)
		r = a.lo < b.lo ? -1 : 1;
	return sa < 0 ? -r : r;
}

/* ---- decimal ----
 * Scaling by ten is done with 32 bits of mantissa (m * 2^e, top bit set),
 * so that the 24 bits of the result are not worn away on the way. */
struct ext { unsigned long m; int e; };

static void norm(struct ext *x)
{
	while (x->m && !(x->m & 0x80000000UL)) {
		x->m <<= 1;
		x->e--;
	}
}

static void times10(struct ext *x)
{
	x->m = ((x->m + 4) >> 3) * 5;
	x->e += 4;
	norm(x);
}

static void over10(struct ext *x)
{
	unsigned long q = x->m / 5, r = x->m % 5;
	x->e -= 1;
	while (!(q & 0x80000000UL)) {
		q <<= 1;
		r <<= 1;
		if (r >= 5) {
			r -= 5;
			q |= 1;
		}
		x->e--;
	}
	x->m = q;
}

int n_parse(const char *s, num *out)
{
	const char *p = s;
	unsigned long m = 0;
	int scale = 0, digits = 0, dot = 0, e;
	struct ext x;

	for (;; p++) {
		if (isdigit(*p)) {
			digits++;
			if (m < 100000000UL) {
				m = m * 10 + (*p - '0');
				scale -= dot;
			} else
				scale += !dot;
		} else if (*p == '.' && !dot)
			dot = 1;
		else
			break;
	}
	if (!digits)
		return 0;
	if ((*p == 'e' || *p == 'E') &&
	    (isdigit(p[1]) || ((p[1] == '+' || p[1] == '-') && isdigit(p[2])))) {
		int neg = p[1] == '-';
		p += p[1] == '+' || p[1] == '-' ? 2 : 1;
		for (e = 0; isdigit(*p); p++)
			if (e < 1000)
				e = e * 10 + (*p - '0');
		scale += neg ? -e : e;
	}
	x.m = m;
	x.e = 0;
	norm(&x);
	if (m && scale > 50)
		numfail("Illegal number");
	if (scale < -60)
		x.m = 0;
	for (; x.m && scale > 0; scale--)
		times10(&x);
	for (; x.m && scale < 0; scale++)
		over10(&x);
	/* value = x.m * 2^x.e = 0.1... * 2^(x.e + 32) */
	e = x.e + 32 + 128;
	if (x.m) {
		unsigned long r = x.m + 0x80;
		if (r < 0x80) {
			r = 0x80000000UL;
			e++;
		}
		x.m = r;
	}
	if (x.m && e > 255)
		numfail("Illegal number");
	if (!x.m || e <= 0)
		out->hi = out->lo = 0;
	else {
		out->hi = (unsigned)e << 7 | ((unsigned)(x.m >> 24) & 127);
		out->lo = (unsigned)(x.m >> 8);
	}
	return p - s;
}

/* the six significant digits of a number that is not zero; returns how
 * many of them come before the point */
int n_digits(num a, char *d)
{
	struct ext x;
	unsigned long v;
	int dec = 0, i;

	x.m = ((unsigned long)((a.hi & 127) | 128) << 16 | a.lo) << 8;
	x.e = expo(a) - 128 - 32;
	/* bring it to [100000, 1000000), i.e. 2^x.e * x.m with x.e near -13 */
	while (x.e > -12 || (x.e == -12 && (x.m >> 12) >= 1000000UL)) {
		over10(&x);
		dec++;
	}
	while (x.e < -15 || (x.m >> -x.e) < 100000UL) {
		times10(&x);
		dec--;
	}
	while ((x.m >> -x.e) >= 1000000UL) {
		over10(&x);
		dec++;
	}
	v = ((x.m >> (-x.e - 1)) + 1) >> 1;
	if (v >= 1000000UL) {
		v = 100000UL;
		dec++;
	}
	for (i = 5; i >= 0; i--, v /= 10)
		d[i] = '0' + v % 10;
	return 6 + dec;
}

/* Six significant digits; E notation below .1 or from a million. */
void n_format(num a, char *out)
{
	int n, i, point;
	char d[6];

	if (!n_sign(a)) {
		strcpy(out, "0");
		return;
	}
	if (n_sign(a) < 0)
		*out++ = '-';
	point = n_digits(a, d);
	for (n = 6; n > 1 && d[n - 1] == '0'; n--)
		;
	if (point > 6 || point < 0) {
		*out++ = d[0];
		if (n > 1) {
			*out++ = '.';
			for (i = 1; i < n; i++)
				*out++ = d[i];
		}
		sprintf(out, "E%c%d", point - 1 < 0 ? '-' : '+', abs(point - 1));
		return;
	}
	for (i = 0; i < point; i++)
		*out++ = i < n ? d[i] : '0';
	if (n > point) {
		*out++ = '.';
		for (i = point; i < n; i++)
			*out++ = i < 0 ? '0' : d[i];
	}
	*out = 0;
}

/* ---- functions ---- */
static num K(const char *s)
{
	num r;
	if (*s == '-') {
		n_parse(s + 1, &r);
		return n_neg(r);
	}
	n_parse(s, &r);
	return r;
}
#define ONE n_long(1)

static num scale2(num a, long k)	/* a * 2^k */
{
	long e = expo(a) + k;
	if (!expo(a) || e <= 0)
		return n_long(0);
	if (e > 255)
		numfail("Illegal number");
	a.hi = (a.hi & ~0x7f80) | (unsigned)e << 7;
	return a;
}

num n_sqr(num a)
{
	num g;
	int i;
	if (n_sign(a) < 0)
		numfail("Imaginary square roots");
	if (!n_sign(a))
		return a;
	g = scale2(a, -((expo(a) - 128) / 2));
	for (i = 0; i < 7; i++)
		g = scale2(n_add(g, n_div(a, g)), -1);
	return g;
}

num n_exp(num a)
{
	long k;
	num r, sum, term;
	int i;
	if (n_cmp(a, n_long(89)) > 0)
		numfail("Illegal number");
	if (n_cmp(a, n_long(-89)) < 0)
		return n_long(0);
	k = n_fix(n_int(n_add(n_div(a, K(".69314718")), K(".5"))));
	/* ln 2 in two parts, the first exact in a few bits */
	r = n_sub(n_sub(a, n_mul(n_long(k), K(".693359375"))), n_mul(n_long(k), K("-2.1219444E-4")));
	sum = term = ONE;
	for (i = 1; i < 9; i++) {
		term = n_div(n_mul(term, r), n_long(i));
		sum = n_add(sum, term);
	}
	return scale2(sum, k);
}

num n_log(num a)
{
	long k;
	num s, s2, p, sum;
	int i;
	if (n_sign(a) <= 0)
		numfail("Illegal argument in LOG");
	k = expo(a) - 128;
	a = scale2(a, -k);			/* [.5, 1) */
	if (n_cmp(a, K(".70710678")) < 0) {
		a = scale2(a, 1);
		k--;
	}
	s = n_div(n_sub(a, ONE), n_add(a, ONE));
	s2 = n_mul(s, s);
	sum = p = s;
	for (i = 3; i <= 11; i += 2) {
		p = n_mul(p, s2);
		sum = n_add(sum, n_div(p, n_long(i)));
	}
	return n_add(n_mul(n_long(k), K(".69314718")), scale2(sum, 1));
}

num n_log10(num a) { return n_mul(n_log(a), K(".43429448")); }

/* sin(a + quarter * pi/2) */
static num sine(num a, long quarter)
{
	num k, r, r2, term, sum;
	int i, c;
	k = n_int(n_add(n_div(a, K("1.5707963")), K(".5")));
	r = n_sub(n_sub(a, n_mul(k, K("1.5703125"))), n_mul(k, K("4.8382679E-4")));
	quarter = (quarter + n_fix(k)) & 3;
	c = quarter & 1;			/* a cosine series */
	r2 = n_mul(r, r);
	sum = term = c ? ONE : r;
	for (i = c ? 1 : 2; i < 11; i += 2) {
		term = n_neg(n_div(n_mul(term, r2), n_long((long)i * (i + 1))));
		sum = n_add(sum, term);
	}
	return quarter & 2 ? n_neg(sum) : sum;
}
num n_sin(num a) { return sine(a, 0); }
num n_cos(num a) { return sine(a, 1); }

num n_atn(num a)
{
	int neg = n_sign(a) < 0, inv, shift, i;
	num p, x2, sum;
	a = n_abs(a);
	if ((inv = n_cmp(a, ONE) > 0))
		a = n_div(ONE, a);
	if ((shift = n_cmp(a, K(".26794919")) > 0))
		a = n_div(n_sub(n_mul(a, K("1.7320508")), ONE), n_add(K("1.7320508"), a));
	x2 = n_neg(n_mul(a, a));
	sum = p = a;
	for (i = 3; i <= 13; i += 2) {
		p = n_mul(p, x2);
		sum = n_add(sum, n_div(p, n_long(i)));
	}
	if (shift)
		sum = n_add(sum, K(".52359878"));
	if (inv)
		sum = n_sub(K("1.5707963"), sum);
	return neg ? n_neg(sum) : sum;
}

num n_pow(num a, num b)
{
	num r = ONE;
	if (!n_cmp(n_trunc(b), b) && n_cmp(n_abs(b), n_long(64)) <= 0) {
		long k = n_fix(b), i = labs(k);
		for (; i; i >>= 1) {		/* whole powers by squaring */
			if (i & 1)
				r = n_mul(r, a);
			if (i > 1)
				a = n_mul(a, a);
		}
		return k < 0 ? n_div(ONE, r) : r;
	}
	if (!n_sign(a))
		return a;
	return n_exp(n_mul(b, n_log(a)));
}

static unsigned long seed = 1;
void n_seed(unsigned long s) { seed = s; }
num n_rnd(void)
{
	seed = seed * 1103515245UL + 12345;
	return scale2(n_long((long)(seed >> 8)), -24);
}
