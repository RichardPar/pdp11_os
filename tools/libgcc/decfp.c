/* Floating point in software for the PDP-11, replacing libgcc's fp-bit.c,
 * which does not work with the DEC formats the compiler uses.
 *
 * F (float) and D (double): sign, an 8-bit exponent biased by 128, then 23 or
 * 55 bits of fraction below a hidden bit; value = 0.1fff... * 2^(e - 128).
 * An exponent of 0 is zero.  There are no infinities, NaNs or denormals.
 * Results are rounded half up, as the FP11 rounds them.  Overflow and
 * division by zero give the largest value of the right sign.
 *
 * The decf_ and decd_ cores work on the bits as integers (the first word of
 * the number is the most significant), so they can be tested on any host:
 * tools/libgcc/test.c.
 */
#ifdef DECFP_HOST
#include <stdint.h>
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
#else
typedef unsigned long u32;
typedef long s32;
typedef unsigned long long u64;
#endif
typedef unsigned short u16;

/* ---- F ---- */
#define FMAX(s) ((u32)(s) << 31 | 0x7fffffffUL)
#define FS(a) ((int)((a) >> 31))
#define FE(a) ((int)((a) >> 23) & 255)
#define FM(a) (FE(a) ? ((a) & 0x7fffffUL) | 0x800000UL : 0)

/* m has its top bit at bit 31: the low 8 bits are what is rounded off */
static u32 fpack(int s, int e, u32 m)
{
	m = (u32)(m + 0x80);
	if (m < 0x80) {		/* carried out */
		m = (u32)0x80000000UL;
		e++;
	}
	if (e > 255)
		return FMAX(s);
	if (e <= 0 || !m)
		return 0;
	return (u32)s << 31 | (u32)e << 23 | ((m >> 8) & 0x7fffffUL);
}

u32 decf_add(u32 a, u32 b)
{
	u32 ma, mb, lost;
	int d, e;

	if ((a & 0x7fffffffUL) < (b & 0x7fffffffUL)) {
		u32 t = a;
		a = b;
		b = t;
	}
	if (!FE(b))
		return FE(a) ? a : 0;
	d = FE(a) - FE(b);
	ma = (u32)(FM(a) << 7);
	mb = (u32)(FM(b) << 7);
	lost = d > 31 ? mb : d ? (u32)(mb << (32 - d)) : 0;
	mb = d > 31 ? 0 : mb >> d;
	e = FE(a) + 1;
	if (FS(a) == FS(b))
		ma = (u32)(ma + mb);
	else
		ma = (u32)(ma - mb - (lost != 0));
	if (!ma)
		return 0;
	while (!(ma & 0x80000000UL)) {
		ma = (u32)(ma << 1);
		e--;
	}
	return fpack(FS(a), e, ma);
}

u32 decf_mul(u32 a, u32 b)
{
	u32 x = FM(a), y = FM(b), xh, xl, yh, yl, mid, t, hi, m;
	int e;

	if (!x || !y)
		return 0;
	xh = x >> 12, xl = x & 0xfff;
	yh = y >> 12, yl = y & 0xfff;
	mid = (u32)(xh * yl + xl * yh);
	t = (u32)(xl * yl + ((mid & 0xfff) << 12));
	hi = (u32)(xh * yh + (mid >> 12) + (t >> 24));
	t &= 0xffffffUL;
	e = FE(a) + FE(b) - 128;
	if (hi & 0x800000UL)
		m = (u32)(hi << 8) | t >> 16;
	else {
		m = (u32)(hi << 9) | t >> 15;
		e--;
	}
	return fpack(FS(a) ^ FS(b), e, m);
}

u32 decf_div(u32 a, u32 b)
{
	u32 x = FM(a), y = FM(b), q = 0;
	int e, i;

	if (!y)
		return FMAX(FS(a));
	if (!x)
		return 0;
	e = FE(a) - FE(b) + 128;
	if (x >= y)
		e++;
	else
		x <<= 1;
	for (i = 0; i < 25; i++) {
		q <<= 1;
		if (x >= y) {
			x -= y;
			q |= 1;
		}
		x <<= 1;
	}
	return fpack(FS(a) ^ FS(b), e, (u32)(q << 7));
}

u32 decf_neg(u32 a) { return FE(a) ? a ^ (u32)0x80000000UL : 0; }

int decf_cmp(u32 a, u32 b)
{
	s32 x, y;
	/* sign and magnitude to two's complement, all zeros alike */
	x = !FE(a) ? 0 : FS(a) ? -(s32)(a & 0x7fffffffUL) : (s32)a;
	y = !FE(b) ? 0 : FS(b) ? -(s32)(b & 0x7fffffffUL) : (s32)b;
	return x < y ? -1 : x > y;
}

u32 decf_fromu(u32 v, int s)
{
	int e = 160;

	if (!v)
		return 0;
	while (!(v & 0x80000000UL)) {
		v = (u32)(v << 1);
		e--;
	}
	return fpack(s, e, v);
}

s32 decf_fix(u32 a)		/* towards zero */
{
	int n = FE(a) - 128;	/* bits before the point */
	u32 m;

	if (n <= 0)
		return 0;
	if (n > 31)
		return FS(a) ? (s32)(-0x7fffffffL - 1) : 0x7fffffffL;
	m = n >= 24 ? (u32)(FM(a) << (n - 24)) : FM(a) >> (24 - n);
	return FS(a) ? -(s32)m : (s32)m;
}

#ifndef DECFP_F_ONLY	/* basic uses only F: its copy leaves out the D half */
/* ---- D ---- */
#define DTOP ((u64)1 << 63)
#define DMAX(s) ((u64)(s) << 63 | ~DTOP)
#define DS(a) ((int)((a) >> 63))
#define DE(a) ((int)((a) >> 55) & 255)
#define DFRAC (((u64)1 << 55) - 1)
#define DM(a) (DE(a) ? ((a) & DFRAC) | (u64)1 << 55 : 0)

static u64 dpack(int s, int e, u64 m)	/* top bit at 63 */
{
	m += 0x80;
	if (m < 0x80) {
		m = DTOP;
		e++;
	}
	if (e > 255)
		return DMAX(s);
	if (e <= 0 || !m)
		return 0;
	return (u64)s << 63 | (u64)e << 55 | ((m >> 8) & DFRAC);
}

u64 decd_add(u64 a, u64 b)
{
	u64 ma, mb, lost;
	int d, e;

	if ((a & ~DTOP) < (b & ~DTOP)) {
		u64 t = a;
		a = b;
		b = t;
	}
	if (!DE(b))
		return DE(a) ? a : 0;
	d = DE(a) - DE(b);
	ma = DM(a) << 7;
	mb = DM(b) << 7;
	lost = d > 63 ? mb : d ? mb << (64 - d) : 0;
	mb = d > 63 ? 0 : mb >> d;
	e = DE(a) + 1;
	if (DS(a) == DS(b))
		ma += mb;
	else
		ma -= mb + (lost != 0);
	if (!ma)
		return 0;
	while (!(ma & DTOP)) {
		ma <<= 1;
		e--;
	}
	return dpack(DS(a), e, ma);
}

u64 decd_mul(u64 a, u64 b)
{
	u64 x = DM(a) << 8, y = DM(b) << 8, hi, lo;
	u16 p[4], q[4], r[8] = { 0 };	/* least significant first */
	int e, i, j;

	if (!x || !y)
		return 0;
	for (i = 0; i < 4; i++) {
		p[i] = (u16)(x >> 16 * i);
		q[i] = (u16)(y >> 16 * i);
	}
	for (i = 0; i < 4; i++) {
		u32 carry = 0;
		for (j = 0; j < 4; j++) {
			u32 t = (u32)((u32)p[i] * q[j] + r[i + j] + carry);
			r[i + j] = (u16)t;
			carry = t >> 16;
		}
		r[i + 4] = (u16)carry;
	}
	hi = (u64)r[7] << 48 | (u64)r[6] << 32 | (u64)r[5] << 16 | r[4];
	lo = (u64)r[3] << 48;
	e = DE(a) + DE(b) - 128;
	if (!(hi & DTOP)) {
		hi = hi << 1 | lo >> 63;
		e--;
	}
	return dpack(DS(a) ^ DS(b), e, hi);
}

u64 decd_div(u64 a, u64 b)
{
	u64 x = DM(a), y = DM(b), q = 0;
	int e, i;

	if (!y)
		return DMAX(DS(a));
	if (!x)
		return 0;
	e = DE(a) - DE(b) + 128;
	if (x >= y)
		e++;
	else
		x <<= 1;
	for (i = 0; i < 57; i++) {
		q <<= 1;
		if (x >= y) {
			x -= y;
			q |= 1;
		}
		x <<= 1;
	}
	return dpack(DS(a) ^ DS(b), e, q << 7);
}

u64 decd_neg(u64 a) { return DE(a) ? a ^ DTOP : 0; }

int decd_cmp(u64 a, u64 b)
{
	long long x, y;
	x = !DE(a) ? 0 : DS(a) ? -(long long)(a & ~DTOP) : (long long)a;
	y = !DE(b) ? 0 : DS(b) ? -(long long)(b & ~DTOP) : (long long)b;
	return x < y ? -1 : x > y;
}

u64 decd_fromu(u32 v, int s)	/* exact */
{
	int e = 160;

	if (!v)
		return 0;
	while (!(v & 0x80000000UL)) {
		v = (u32)(v << 1);
		e--;
	}
	return dpack(s, e, (u64)v << 32);
}

s32 decd_fix(u64 a)
{
	int n = DE(a) - 128;
	u32 m;

	if (n <= 0)
		return 0;
	if (n > 31)
		return DS(a) ? (s32)(-0x7fffffffL - 1) : 0x7fffffffL;
	m = (u32)(DM(a) >> (56 - n));
	return DS(a) ? -(s32)m : (s32)m;
}

u64 decf_extend(u32 a) { return (u64)a << 32; }
u32 decd_trunc(u64 a) { return DE(a) ? fpack(DS(a), DE(a), DM(a) >> 24) : 0; }
#endif /* DECFP_F_ONLY */

/* ---- the names GCC calls ---- */
#if !defined(DECFP_HOST) && !defined(DECFP_F_ONLY)
typedef float SF __attribute__((mode(SF)));
typedef float DF __attribute__((mode(DF)));
typedef int CMP __attribute__((mode(__libgcc_cmp_return__)));

static inline u32 fb(SF f) { union { SF f; u32 u; } x; x.f = f; return x.u; }
static inline SF ff(u32 u) { union { SF f; u32 u; } x; x.u = u; return x.f; }
static inline u64 db(DF f) { union { DF f; u64 u; } x; x.f = f; return x.u; }
static inline DF df(u64 u) { union { DF f; u64 u; } x; x.u = u; return x.f; }

SF __addsf3(SF a, SF b) { return ff(decf_add(fb(a), fb(b))); }
SF __subsf3(SF a, SF b) { return ff(decf_add(fb(a), decf_neg(fb(b)))); }
SF __mulsf3(SF a, SF b) { return ff(decf_mul(fb(a), fb(b))); }
SF __divsf3(SF a, SF b) { return ff(decf_div(fb(a), fb(b))); }
SF __negsf2(SF a) { return ff(decf_neg(fb(a))); }
CMP __cmpsf2(SF a, SF b) { return decf_cmp(fb(a), fb(b)); }
CMP __eqsf2(SF a, SF b) { return decf_cmp(fb(a), fb(b)); }
CMP __nesf2(SF a, SF b) { return decf_cmp(fb(a), fb(b)); }
CMP __ltsf2(SF a, SF b) { return decf_cmp(fb(a), fb(b)); }
CMP __lesf2(SF a, SF b) { return decf_cmp(fb(a), fb(b)); }
CMP __gtsf2(SF a, SF b) { return decf_cmp(fb(a), fb(b)); }
CMP __gesf2(SF a, SF b) { return decf_cmp(fb(a), fb(b)); }
CMP __unordsf2(SF a __attribute__((unused)), SF b __attribute__((unused))) { return 0; }
SF __floatsisf(s32 v) { return ff(decf_fromu(v < 0 ? -(u32)v : (u32)v, v < 0)); }
SF __floatunsisf(u32 v) { return ff(decf_fromu(v, 0)); }
s32 __fixsfsi(SF a) { return decf_fix(fb(a)); }

DF __adddf3(DF a, DF b) { return df(decd_add(db(a), db(b))); }
DF __subdf3(DF a, DF b) { return df(decd_add(db(a), decd_neg(db(b)))); }
DF __muldf3(DF a, DF b) { return df(decd_mul(db(a), db(b))); }
DF __divdf3(DF a, DF b) { return df(decd_div(db(a), db(b))); }
DF __negdf2(DF a) { return df(decd_neg(db(a))); }
CMP __cmpdf2(DF a, DF b) { return decd_cmp(db(a), db(b)); }
CMP __eqdf2(DF a, DF b) { return decd_cmp(db(a), db(b)); }
CMP __nedf2(DF a, DF b) { return decd_cmp(db(a), db(b)); }
CMP __ltdf2(DF a, DF b) { return decd_cmp(db(a), db(b)); }
CMP __ledf2(DF a, DF b) { return decd_cmp(db(a), db(b)); }
CMP __gtdf2(DF a, DF b) { return decd_cmp(db(a), db(b)); }
CMP __gedf2(DF a, DF b) { return decd_cmp(db(a), db(b)); }
CMP __unorddf2(DF a __attribute__((unused)), DF b __attribute__((unused))) { return 0; }
DF __floatsidf(s32 v) { return df(decd_fromu(v < 0 ? -(u32)v : (u32)v, v < 0)); }
DF __floatunsidf(u32 v) { return df(decd_fromu(v, 0)); }
s32 __fixdfsi(DF a) { return decd_fix(db(a)); }
DF __extendsfdf2(SF a) { return df(decf_extend(fb(a))); }
SF __truncdfsf2(DF a) { return ff(decd_trunc(db(a))); }
#endif
