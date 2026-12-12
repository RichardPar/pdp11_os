/* Inflate, RFC 1951.  Codes of up to 9 bits are looked up; longer ones are
 * followed a bit at a time.  It never reads a byte it does not need, as
 * something else may follow the data. */
#include "arc.h"
#define win arcmem
#define FAST 9

struct huff {
	u16 count[16], sym[288], fast[1 << FAST];	/* fast: symbol << 4 | length */
};
#define lit ((struct huff *)arctab)[0]
#define dst ((struct huff *)arctab)[1]
_Static_assert(2 * sizeof(struct huff) <= sizeof arctab, "arctab");
static u32 bb;
static u8 bn, full;
static u16 w;

static u16 bits(u8 n)
{
	u16 v;
	while (bn < n) {
		bb |= (u32)inb() << bn;
		bn += 8;
	}
	v = n < 16 ? (u16)bb & ((1U << n) - 1) : (u16)bb;
	bb >>= n;
	bn -= n;
	return v;
}

/* 0 if the lengths are a whole code, or a single one */
static int build(struct huff *h, const u8 *len, u16 n)
{
	u16 off[16], next[16], i, c, r;
	int left = 1;
	u8 k, j;
	memset(h->count, 0, sizeof h->count);
	memset(h->fast, 0, sizeof h->fast);
	for (i = 0; i < n; i++)
		h->count[len[i]]++;
	c = n - h->count[0];
	h->count[0] = 0;
	off[0] = next[0] = 0;
	for (i = 1; i < 16; i++) {
		if (left < 16384)	/* (a 16-bit int: enough is enough) */
			left <<= 1;
		if ((left -= h->count[i]) < 0)
			return -1;
		off[i] = off[i - 1] + h->count[i - 1];
		next[i] = (next[i - 1] + h->count[i - 1]) << 1;
	}
	for (i = 0; i < n; i++) {
		if (!(k = len[i]))
			continue;
		h->sym[off[k]++] = i;
		if (k <= FAST) {
			u16 v = next[k]++;
			for (r = 0, j = k; j; j--, v >>= 1)
				r = r << 1 | (v & 1);
			for (; r < 1 << FAST; r += 1 << k)
				h->fast[r] = i << 4 | k;
		}
	}
	return left && c > 1 ? -1 : 0;
}

static int decode(struct huff *h)
{
	u16 e, code, first, index, n;
	u8 k;
	for (;;) {
		e = h->fast[(u16)bb & ((1 << FAST) - 1)];
		k = e & 15;
		if (k && k <= bn) {
			bb >>= k;
			bn -= k;
			return e >> 4;
		}
		if (bn >= FAST)
			break;
		bb |= (u32)inb() << bn;
		bn += 8;
		if (arc_short > 2)
			return -1;
	}
	code = first = index = 0;
	for (k = 1; k < 16; k++) {
		code |= bits(1);
		n = h->count[k];
		if (code < first + n)
			return h->sym[index + (code - first)];
		index += n;
		first = (first + n) << 1;
		code <<= 1;
	}
	return -1;
}

static void out(u8 c)
{
	win[w++] = c;
	if (w == WIN) {
		wdata(win, w);
		w = 0;
		full = 1;
	}
}

static const char bad[] = "bad compressed data", ends[] = "ends too soon";

static const char *codes(void)
{
	static const u8 lx[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
	static const u16 lb[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,
				    131,163,195,227,258 };
	static const u16 db[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,
				    1537,2049,3073,4097,6145,8193,12289,16385,24577 };
	int s;
	u16 n, d, f;
	while ((s = decode(&lit)) != 256) {
		if (arc_short)
			return ends;
		if (s < 0)
			return bad;
		if (s < 256) {
			out(s);
			continue;
		}
		if ((s -= 257) >= 29)
			return bad;
		n = lb[s] + bits(lx[s]);
		if ((s = decode(&dst)) < 0 || s >= 30)
			return arc_short ? ends : bad;
		d = db[s] + (s > 3 ? bits((s >> 1) - 1) : 0);
		if (d > w && !full)
			return bad;
		f = (w - d) & (WIN - 1);
		if (f < WIN - 258 && w < WIN - 258) {
			u8 *p = win + w, *q = win + f;
			w += n;
			do
				*p++ = *q++;
			while (--n);
		} else
			for (; n; n--, f = (f + 1) & (WIN - 1))
				out(win[f]);
		if (arc_bad)
			return "stopped";
	}
	return 0;
}

static const char *stored(void)
{
	u16 n;
	bb = bn = 0;		/* less than a byte is left in them */
	n = bits(16);
	if (n != (u16)~bits(16))
		return bad;
	for (; n; n--)
		out(inb());
	return 0;
}

static const char *own(void)
{
	static const u8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	static u8 len[320];
	u16 nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4, i, n;
	int s;
	u8 v;
	if (nl > 286 || nd > 30)
		return bad;
	memset(len, 0, 19);
	for (i = 0; i < nc; i++)
		len[order[i]] = bits(3);
	if (build(&lit, len, 19))
		return bad;
	for (i = 0; i < nl + nd; ) {
		if ((s = decode(&lit)) < 0)
			return arc_short ? ends : bad;
		if (s < 16) {
			len[i++] = s;
			continue;
		}
		v = 0;
		if (s == 16) {
			if (!i)
				return bad;
			v = len[i - 1];
			n = 3 + bits(2);
		} else
			n = s == 17 ? 3 + bits(3) : 11 + bits(7);
		if (i + n > nl + nd)
			return bad;
		while (n--)
			len[i++] = v;
	}
	if (!len[256] || build(&lit, len, nl) || build(&dst, len + nl, nd))
		return bad;
	return codes();
}

const char *inflate(void)
{
	static u8 len[288];
	const char *e;
	u8 last, type;
	bb = bn = full = 0;
	w = 0;
	do {
		last = bits(1);
		type = bits(2);
		if (type == 0)
			e = stored();
		else if (type == 1) {
			memset(len, 8, 288);
			memset(len + 144, 9, 112);
			memset(len + 256, 7, 24);
			build(&lit, len, 288);
			memset(len, 5, 30);
			build(&dst, len, 30);	/* (two codes are never used) */
			e = codes();
		} else
			e = type == 2 ? own() : bad;
		if (!e && arc_short)
			e = ends;
	} while (!e && !last);
	wdata(win, w);
	return e;
}
