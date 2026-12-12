/* Deflate, RFC 1951: each block with the standard codes or its own. */
#include "arc.h"

#define NL 288		/* literals and lengths: the last two are only in the standard code */

static u16 bb;
static u8 bn;
static u16 lf[286], df[30], code[NL + 30];
static u8 ll[NL + 30], dcode[256];	/* lengths: literals, then distances */

static void put(u16 v, u8 n)
{
	bb |= v << bn;
	bn += n;
	if (bn >= 16) {
		putb(bb);
		putb(bb >> 8);
		bn -= 16;
		bb = n - bn < 16 ? v >> (n - bn) : 0;
	}
}

/* The code of a match's length, less 257: l is the length - 3. */
static u8 lcode(u8 l, u8 *extra)
{
	u8 n = 0;
	*extra = 0;
	if (l < 8)
		return l;
	if (l == 255)
		return 28;
	while (l >> n > 7)
		n++;
	*extra = n;
	return (n << 2) + (l >> n);
}

static u8 distcode(u16 d)
{
	d--;
	return d < 256 ? dcode[d] : dcode[d >> 7] + 14;
}

static void codes(const u8 *len, u16 n, u16 *out)
{
	u16 next[17], i, c, r;
	u8 k;
	memset(next, 0, sizeof next);
	for (i = 0; i < n; i++)
		next[len[i]]++;
	next[0] = 0;
	for (i = 1, c = 0; i < 17; i++) {
		r = next[i];
		next[i] = c;
		c = (c + r) << 1;
	}
	for (i = 0; i < n; i++)
		if ((k = len[i])) {	/* they go out from the top bit */
			c = next[k]++;
			for (r = 0; k; k--, c >>= 1)
				r = r << 1 | (c & 1);
			out[i] = r;
		}
}

static void stdlens(void)
{
	memset(ll, 8, NL);
	memset(ll + 144, 9, 112);
	memset(ll + 256, 7, 24);
	memset(ll + NL, 5, 30);
}

static u32 cost(void)
{
	u32 c = 0;
	u16 i;
	for (i = 0; i < 286; i++)
		c += (u32)lf[i] * ll[i];
	for (i = 0; i < 30; i++)
		c += (u32)df[i] * ll[NL + i];
	return c;
}

/* The code lengths, in runs: to count them (freq), or to write them. */
static void lens(u16 nl, u16 nd, u16 *freq, const u16 *c, const u8 *cl)
{
	u16 i, n, total = nl + nd;
	u8 v, s, x, xn;
#define L(i) ll[(i) < nl ? (i) : (i) - nl + NL]
	for (i = 0; i < total; i += n) {
		v = L(i);
		for (n = 1; i + n < total && L(i + n) == v && n < (v ? 7 : 138); n++)
			;
		s = v, x = xn = 0;
		if (!v && n >= 11)
			s = 18, x = n - 11, xn = 7;
		else if (!v && n >= 3)
			s = 17, x = n - 3, xn = 3;
		else if (v && n >= 4) {		/* itself, then 3 to 6 more */
			n--;
			if (freq)
				freq[v]++;
			else
				put(c[v], cl[v]);
			s = 16, x = n - 3, xn = 2;
			n++;
		} else
			n = 1;
		if (freq)
			freq[s]++;
		else {
			put(c[s], cl[s]);
			put(x, xn);
		}
	}
}

static void block(int last)
{
	static const u8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	static u16 cf[19], cc[19];
	static u8 cl[19];
	u16 i, d, nl, nd, nc;
	u8 k, x;
	u32 std, own;

	memset(lf, 0, sizeof lf);
	memset(df, 0, sizeof df);
	for (i = 0; i < ntok; i++)
		if (tok_d[i]) {
			lf[257 + lcode(tok_c[i], &x)]++;
			df[distcode(tok_d[i])]++;
		} else
			lf[tok_c[i]]++;
	lf[256] = 1;
	stdlens();
	std = cost();
	for (i = 0; i < 2; i++) {	/* at least two codes of each kind */
		if (!lf[i])
			lf[i] = 1;
		if (!df[i])
			df[i] = 1;
	}
	hufflen(lf, 286, 15, ll);
	ll[286] = ll[287] = 0;
	hufflen(df, 30, 15, ll + NL);
	for (nl = 286; !ll[nl - 1]; nl--)
		;
	for (nd = 30; !ll[NL + nd - 1]; nd--)
		;
	memset(cf, 0, sizeof cf);
	lens(nl, nd, cf, 0, 0);
	hufflen(cf, 19, 7, cl);
	for (nc = 19; nc > 4 && !cl[order[nc - 1]]; nc--)
		;
	own = cost() + 14 + 3 * nc;
	for (i = 0; i < 19; i++)
		own += cf[i] * (cl[i] + (i == 16 ? 2 : i == 17 ? 3 : i == 18 ? 7 : 0));
	put(last, 1);
	if (std <= own) {
		put(1, 2);
		stdlens();
	} else {
		put(2, 2);
		put(nl - 257, 5);
		put(nd - 1, 5);
		put(nc - 4, 4);
		for (i = 0; i < nc; i++)
			put(cl[order[i]], 3);
		codes(cl, 19, cc);
		lens(nl, nd, 0, cc, cl);
	}
	codes(ll, NL, code);
	codes(ll + NL, 30, code + NL);
	for (i = 0; i < ntok; i++) {
		if (!(d = tok_d[i])) {
			put(code[tok_c[i]], ll[tok_c[i]]);
			continue;
		}
		k = lcode(tok_c[i], &x);
		put(code[257 + k], ll[257 + k]);
		put(tok_c[i] & ((1 << x) - 1), x);
		k = distcode(d);
		put(code[NL + k], ll[NL + k]);
		if (k > 3) {
			x = (k >> 1) - 1;
			put((d - 1) & ((1 << x) - 1), x);
		}
	}
	put(code[256], ll[256]);
}

void deflate(int level)
{
	u16 i;
	u8 n;
	for (i = 0; i < 256; i++) {
		for (n = 0; i >> n > 3; n++)
			;
		dcode[i] = i < 4 ? i : (n << 1) + (i >> n);
	}
	bb = bn = 0;
	lz(level, 258, block);
	if (bn)
		putb(bb);
	if (bn > 8)
		putb(bb >> 8);
	putflush();
}
