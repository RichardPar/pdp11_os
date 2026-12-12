/* LHA's -lh5-, and reading -lh4- and -lh6-, which differ in the window.
 * A block is a count of codes, then three sets of code lengths (those of the
 * literal and length codes' own lengths, those codes, and the distances'). */
#include "arc.h"
#define NC 510			/* literals, and lengths 3 to 256 */
#define NT 19
#define win arcmem

static u16 bb;
static u8 bn;
static u8 clen[NC], plen[NT];

/* ---- writing ---- */

static void put(u16 v, u8 n)	/* the top bit first; bn: bits free in bb */
{
	while (n) {
		u8 k = n < bn ? n : bn;
		n -= k;
		bn -= k;
		bb |= ((v >> n) & ((1U << k) - 1)) << bn;
		if (!bn) {
			putb(bb);
			bb = 0;
			bn = 8;
		}
	}
}

static void codes(const u8 *len, u16 n, u16 *out)
{
	u16 next[18], i, c, r;
	memset(next, 0, sizeof next);
	for (i = 0; i < n; i++)
		next[len[i]]++;
	for (i = 1, c = 0; i < 17; i++) {
		r = next[i];
		next[i] = c;
		c = (c + r) << 1;
	}
	for (i = 0; i < n; i++)
		if (len[i])
			out[i] = next[len[i]]++;
}

static u8 pcode(u16 d)		/* bits in distance - 1 */
{
	u8 n = 0;
	for (d--; d; d >>= 1)
		n++;
	return n;
}

static int only(const u16 *f, u16 n)	/* the one symbol there is, or -1 */
{
	int one = -1;
	u16 i;
	for (i = 0; i < n; i++)
		if (f[i]) {
			if (one >= 0)
				return -1;
			one = i;
		}
	return one < 0 ? 0 : one;
}

static void putlens(const u8 *len, u16 n, u8 nbit, int special)
{
	u16 i = 0;
	u8 k;
	while (n && !len[n - 1])
		n--;
	put(n, nbit);
	while (i < n) {
		k = len[i++];
		if (k <= 6)
			put(k, 3);
		else
			put((1U << (k - 3)) - 2, k - 3);
		if ((int)i == special) {
			while (i < 6 && !len[i])
				i++;
			put((i - 3) & 3, 2);
		}
	}
}

/* The literal and length codes' lengths, with runs of zeros: counted or written. */
static void putclens(u16 *freq, const u16 *code, const u8 *len)
{
	u16 n = NC, i = 0, z;
	while (n && !clen[n - 1])
		n--;
	if (!freq)
		put(n, 9);
#define SYM(s) (freq ? (void)freq[s]++ : put(code[s], len[s]))
	while (i < n) {
		if (clen[i]) {
			SYM(clen[i] + 2);
			i++;
			continue;
		}
		for (z = 0; i < n && !clen[i]; i++)
			z++;
		if (z <= 2)
			while (z--)
				SYM(0);
		else if (z <= 18) {
			SYM(1);
			if (!freq)
				put(z - 3, 4);
		} else if (z == 19) {
			SYM(0);
			SYM(1);
			if (!freq)
				put(15, 4);
		} else {
			SYM(2);
			if (!freq)
				put(z - 20, 9);
		}
	}
}

static void block(int last)
{
	static u16 cf[NC], pf[14], tf[NT], cc[NC], pc[14], tc[NT];
	static u8 tlen[NT];
	u16 i, c, d;
	int one;
	u8 k;
	(void)last;
	if (!ntok)
		return;
	memset(cf, 0, sizeof cf);
	memset(pf, 0, sizeof pf);
	for (i = 0; i < ntok; i++)
		if (tok_d[i]) {
			cf[256 + tok_c[i]]++;
			pf[pcode(tok_d[i])]++;
		} else
			cf[tok_c[i]]++;
	put(ntok, 16);
	if ((one = only(cf, NC)) >= 0) {
		memset(clen, 0, sizeof clen);
		put(0, 5);
		put(0, 5);
		put(0, 9);
		put(one, 9);
	} else {
		hufflen(cf, NC, 16, clen);
		codes(clen, NC, cc);
		memset(tf, 0, sizeof tf);
		putclens(tf, 0, 0);
		if ((one = only(tf, NT)) >= 0) {
			memset(tlen, 0, sizeof tlen);
			put(0, 5);
			put(one, 5);
		} else {
			hufflen(tf, NT, 16, tlen);
			codes(tlen, NT, tc);
			putlens(tlen, NT, 5, 3);
		}
		putclens(0, tc, tlen);
	}
	if ((one = only(pf, 14)) >= 0) {
		memset(plen, 0, sizeof plen);
		put(0, 4);
		put(one, 4);
	} else {
		hufflen(pf, 14, 16, plen);
		codes(plen, 14, pc);
		putlens(plen, 14, 4, -1);
	}
	for (i = 0; i < ntok; i++) {
		d = tok_d[i];
		c = d ? 256 + tok_c[i] : tok_c[i];
		put(cc[c], clen[c]);
		if (d) {
			k = pcode(d);
			put(pc[k], plen[k]);
			if (k > 1)
				put((d - 1) & ((1U << (k - 1)) - 1), k - 1);
		}
	}
}

void lh5(void)
{
	bb = 0;
	bn = 8;
	lz(7, 256, block);
	if (bn < 8)
		putb(bb);
	putflush();
}

/* ---- reading: bb has the next 16 bits, spare the bn after them ---- */

struct huff {
	u16 count[17], first[17], sym[NC], fast[256];	/* fast: symbol << 4 | length */
	int one;		/* the only symbol, which takes no bits; or -1 */
};
#define ch ((struct huff *)arctab)[0]
#define ph ((struct huff *)arctab)[1]	/* the lengths' lengths too */
_Static_assert(2 * sizeof(struct huff) <= sizeof arctab, "arctab");
static u8 spare;

static void drop(u8 n)
{
	while (n > bn) {
		n -= bn;
		bb = bb << bn | spare >> (8 - bn);
		spare = inb();
		bn = 8;
	}
	if (n) {
		bb = bb << n | spare >> (8 - n);
		spare <<= n;
		bn -= n;
	}
}

static u16 get(u8 n)
{
	u16 v = n ? bb >> (16 - n) : 0;
	drop(n);
	return v;
}

static int build(struct huff *h, const u8 *len, u16 n)
{
	u16 off[17], next[17], i, c, k;
	u32 total = 0;
	h->one = -1;
	memset(h->count, 0, sizeof h->count);
	memset(h->fast, 0, sizeof h->fast);
	for (i = 0; i < n; i++)
		h->count[len[i]]++;
	h->count[0] = 0;
	off[0] = h->first[0] = 0;
	for (i = 1; i < 17; i++) {
		off[i] = off[i - 1] + h->count[i - 1];
		h->first[i] = (h->first[i - 1] + h->count[i - 1]) << 1;
		next[i] = h->first[i];
		total += (u32)h->count[i] << (16 - i);
	}
	if (total != 65536)
		return -1;
	for (i = 0; i < n; i++) {
		if (!(k = len[i]))
			continue;
		h->sym[off[k]++] = i;
		if (k <= 8) {
			c = next[k]++ << (8 - k);
			for (u16 j = 0; j < 1U << (8 - k); j++)
				h->fast[c + j] = i << 4 | k;
		}
	}
	return 0;
}

static u16 decode(struct huff *h)
{
	u16 e, c, i, k;
	if (h->one >= 0)
		return h->one;
	e = h->fast[bb >> 8];
	if (e) {
		drop(e & 15);
		return e >> 4;
	}
	for (i = 0, k = 1; k < 17; k++) {
		c = (bb >> (16 - k)) - h->first[k];
		if (bb >> (16 - k) >= h->first[k] && c < h->count[k]) {
			drop(k);
			return h->sym[i + c];
		}
		i += h->count[k];
	}
	return 0;			/* a whole code has no others */
}

static int readlens(u16 nn, u8 nbit, u16 special)
{
	u16 n = get(nbit), i = 0, k;
	if (n > nn)
		return -1;
	if (!n) {
		ph.one = get(nbit);
		return ph.one < (int)nn ? 0 : -1;
	}
	memset(plen, 0, sizeof plen);
	while (i < n) {
		k = get(3);
		if (k == 7)
			while (get(1))
				if (++k > 16)
					return -1;
		plen[i++] = k;
		if (i == special)
			i += get(2);	/* zeros */
	}
	return i > nn ? -1 : build(&ph, plen, nn);
}

static int readclens(void)
{
	u16 n = get(9), i = 0, c;
	if (n > NC)
		return -1;
	if (!n) {
		ch.one = get(9);
		return ch.one < NC ? 0 : -1;
	}
	memset(clen, 0, sizeof clen);
	while (i < n) {
		c = decode(&ph);
		if (c > 2)
			clen[i++] = c - 2;
		else
			i += c == 0 ? 1 : c == 1 ? get(4) + 3 : get(9) + 20;
	}
	return i > NC ? -1 : build(&ch, clen, NC);
}

const char *unlh(int method, u32 size)
{
	u16 np = method == 6 ? 16 : 14, left = 0, w = 0, c, d, n, f;
	u8 pbit = method == 6 ? 5 : 4, full = 0;

	bb = inb() << 8;
	bb |= inb();
	spare = inb();
	bn = 8;
	arc_short = 0;			/* a short member may end in those */
	while (size) {
		if (!left) {
			left = get(16);
			if (!left || readlens(NT, 5, 3) || readclens() || readlens(np, pbit, NT + 1))
				goto bad;
		}
		left--;
		c = decode(&ch);
		if (c < 256) {
			win[w++] = c;
			size--;
			if (w == WIN)
				goto flush;
			continue;
		}
		n = c - 256 + 3;
		d = decode(&ph);
		if (d > 1)
			d = (1U << (d - 1)) + get(d - 1);
		d++;
		if (n > size || (d > w && !full))
			goto bad;
		size -= n;
		f = (w - d) & (WIN - 1);
		while (n--) {
			win[w++] = win[f];
			f = (f + 1) & (WIN - 1);
			if (w == WIN) {
				wdata(win, w);
				w = 0;
				full = 1;
			}
		}
		if (arc_bad || arc_short > 3)
			break;
		continue;
flush:
		wdata(win, w);
		w = 0;
		full = 1;
		if (arc_bad || arc_short > 3)
			break;
	}
	wdata(win, w);
	return arc_bad ? "stopped" : arc_short > 3 ? "ends too soon" : 0;
bad:
	wdata(win, w);
	return arc_short > 3 ? "ends too soon" : "bad compressed data";
}
