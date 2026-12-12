/* Finds repeated strings, for deflate and lh5, and gives Huffman code lengths.
 * As in zlib: three bytes hash to a chain of the places they were seen, and a
 * match waits a byte in case the next one is longer. */
#include "arc.h"

__asm__(".comm _arcmem, 32768");
u16 arctab[NTOK / 2 * 3];
u16 ntok;

#define win arcmem
#define head HEAD
#define prev PREV
#define SLIDE (WSIZE / 2)
#define AT(p) (((p) + off) & (WSIZE - 1))	/* in prev: it does not slide */

void lz(int level, int maxlen, void (*block)(int last))
{
	static const u16 chains[10] = { 1, 1, 4, 8, 12, 16, 24, 48, 128, 1024 };
	static const u16 enough[10] = { 8, 8, 12, 16, 24, 32, 64, 128, 258, 258 };
	u16 chain = chains[level], good = enough[level];
	u16 pos = 1, avail = 0;		/* 0 in head and prev: none */
	u16 cur, lim, n, max, best, dist = 0, plen = 0, pdist = 0, h, i, off = 0;
	u8 eof = 0, held = 0, *a, *b;

	memset(head, 0, HSIZE * sizeof *head);
	ntok = 0;
	for (;;) {
		while (avail < (u16)maxlen + 3 && !eof) {
			if (pos >= WBUF - 600) {	/* the first third goes */
				memmove(win, win + SLIDE, WSIZE);
				pos -= SLIDE;
				off ^= SLIDE;
				for (i = 0; i < HSIZE; i++)
					head[i] = head[i] > SLIDE ? head[i] - SLIDE : 0;
				for (i = 0; i < WSIZE; i++)
					prev[i] = prev[i] > SLIDE ? prev[i] - SLIDE : 0;
			}
			n = rdata(win + pos + avail, WBUF - pos - avail);
			if (!n)
				eof = 1;
			avail += n;
		}
		if (!avail)
			break;
		best = 2;
		dist = 0;
		a = win + pos;
		if (avail >= 3) {
			h = (a[0] ^ a[1] << 4 ^ a[2] << 7) & (HSIZE - 1);
			cur = head[h];
			prev[AT(pos)] = cur;
			head[h] = pos;
			max = avail < (u16)maxlen ? avail : (u16)maxlen;
			if (cur && plen < good) {
				lim = pos > WSIZE - 1 ? pos - (WSIZE - 1) : 0;
				if (plen > best)
					best = plen;
				n = chain;
				while (cur > lim && best < max) {
					b = win + cur;
					if (b[best] == a[best] && b[0] == a[0] && b[1] == a[1]) {
						for (i = 2; i < max && b[i] == a[i]; i++)
							;
						if (i > best) {
							best = i;
							dist = pos - cur;
						}
					}
					if (!--n)
						break;
					h = prev[AT(cur)];
					if (h >= cur)
						break;
					cur = h;
				}
				if (best == 3 && dist > 4096)	/* dearer than three letters */
					dist = 0;
			}
		}
		if (plen && !dist) {		/* the last one was the better */
			tok_c[ntok] = plen - 3;
			tok_d[ntok++] = pdist;
			n = plen - 2;		/* this byte is in it, and done */
			pos++, avail--;
			while (n--) {
				if (avail >= 3) {
					a = win + pos;
					h = (a[0] ^ a[1] << 4 ^ a[2] << 7) & (HSIZE - 1);
					prev[AT(pos)] = head[h];
					head[h] = pos;
				}
				pos++, avail--;
			}
			plen = held = 0;
		} else {
			if (held) {
				tok_c[ntok] = win[pos - 1];
				tok_d[ntok++] = 0;
			}
			held = 1;
			plen = dist ? best : 0;
			pdist = dist;
			pos++, avail--;
		}
		if (ntok == NTOK) {
			block(0);
			ntok = 0;
		}
		if (arc_bad)
			return;
	}
	if (held) {			/* nothing can follow, so it is no match */
		tok_c[ntok] = win[pos - 1];
		tok_d[ntok++] = 0;
	}
	block(1);
}

/* Huffman's lengths for n symbols (510 at most), none over maxbits.  Two queues:
 * the leaves in order of frequency, and the pairs made, which come in order.
 * If one is too long the frequencies are evened out and it is done again. */
void hufflen(const u16 *freq, int n, int maxbits, u8 *len)
{
	static u16 f[510], ord[510], w[510], up[1020];	/* up: leaves by order, then pairs */
	u16 nl = 0, i, j, k, gap, li, pi, np, d, two[2], deep;

	for (i = 0; i < (u16)n; i++) {
		len[i] = 0;
		if ((f[i] = freq[i]))
			ord[nl++] = i;
	}
	if (nl < 2) {
		if (nl)
			len[ord[0]] = 1;
		return;
	}
	for (;;) {
		for (gap = nl >> 1; gap; gap >>= 1)
			for (i = gap; i < nl; i++) {
				k = ord[i];
				for (j = i; j >= gap && f[ord[j - gap]] > f[k]; j -= gap)
					ord[j] = ord[j - gap];
				ord[j] = k;
			}
		li = pi = 0;
		for (np = 0; np < nl - 1; np++) {
			for (i = 0; i < 2; i++)
				if (li < nl && (pi == np || f[ord[li]] <= w[pi]))
					two[i] = li++;
				else
					two[i] = nl + pi++;
			w[np] = 0;
			for (i = 0; i < 2; i++) {
				k = two[i];
				w[np] += k < nl ? f[ord[k]] : w[k - nl];
				up[k] = nl + np;
			}
		}
		deep = 0;
		w[np - 1] = 0;			/* now depths, from the root down */
		for (i = np - 1; i-- > 0; )
			w[i] = w[up[nl + i] - nl] + 1;
		for (i = 0; i < nl; i++) {
			d = w[up[i] - nl] + 1;
			if (d > deep)
				deep = d;
			len[ord[i]] = d;
		}
		if (deep <= (u16)maxbits)
			return;
		for (i = 0; i < nl; i++)
			f[ord[i]] = f[ord[i]] >> 1 | 1;
	}
}
