/* Fixed point: no FP11 needed.  A number is split into 13 low bits and the
 * rest, so that each part of a product is one MUL instruction. */
#include "fract.h"

/* a and b below 8 in size */
static fix mul(fix a, fix b)
{
	int ah = (int)(a >> 13), al = (int)a & 017777;
	int bh = (int)(b >> 13), bl = (int)b & 017777;
	return ((long)ah * bh << 2) + (((long)ah * bl + (long)al * bh) >> 11);
}

void row_fixed(const struct view *v, int py, int w, int h, int every, int *out, int n)
{
	fix px = v->x - v->step * (w / 2);
	fix y0 = v->y + v->step * (h / 2 - py);
	int i, k;

	for (i = 0; i < n; i++, px += v->step * every) {
		fix x = px, y = y0;
		fix cx = v->julia ? v->jx : px, cy = v->julia ? v->jy : y0;
		for (k = 0; k < v->limit; k++) {
			fix xx, yy;
			/* far outside: do not square what would overflow */
			if (x > 2 * FIXONE || x < -2 * FIXONE ||
			    y > 2 * FIXONE || y < -2 * FIXONE)
				break;
			xx = mul(x, x);
			yy = mul(y, y);
			if (xx + yy > 4 * FIXONE)
				break;
			y = (mul(x, y) << 1) + cy;
			x = xx - yy + cx;
		}
		out[i] = k;
	}
}
