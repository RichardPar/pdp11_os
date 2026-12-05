/* The FP11, in double precision.  Built with -mfpu: call this only on a
 * machine that has one.  The kernel starts programs in double mode. */
#include "fract.h"

void row_fpu(const struct view *v, int py, int w, int h, int every, int *out, int n)
{
	double px, y0, dx;
	int i, k;

	px = v->dx - v->dstep * (w / 2);
	y0 = v->dy + v->dstep * (h / 2 - py);
	dx = v->dstep * every;
	for (i = 0; i < n; i++, px += dx) {
		double x = px, y = y0;
		double cx = v->julia ? v->djx : px, cy = v->julia ? v->djy : y0;
		for (k = 0; k < v->limit; k++) {
			double xx = x * x, yy = y * y;
			if (xx + yy > 4.0)
				break;
			y = 2.0 * x * y + cy;
			x = xx - yy + cx;
		}
		out[i] = k;
	}
}

#define SCALE 16777216.0	/* FIXONE */

void fpu_from_fixed(struct view *v)
{
	v->dx = v->x / SCALE;
	v->dy = v->y / SCALE;
	v->dstep = v->step / SCALE;
	v->djx = v->jx / SCALE;
	v->djy = v->jy / SCALE;
}

void fpu_to_fixed(struct view *v)
{
	__asm__ volatile("setl");	/* conversions to long */
	v->x = (fix)(v->dx * SCALE);
	v->y = (fix)(v->dy * SCALE);
	v->jx = (fix)(v->djx * SCALE);
	v->jy = (fix)(v->djy * SCALE);
	__asm__ volatile("seti");
}

void fpu_move(struct view *v, int px, int py, int w, int h, int in)
{
	v->dx += v->dstep * (px - w / 2);
	v->dy += v->dstep * (h / 2 - py);
	if (in > 0)
		v->dstep /= 4.0;
	else if (in < 0)
		v->dstep *= 4.0;
}

void fpu_julia_here(struct view *v)
{
	v->djx = v->dx;
	v->djy = v->dy;
}
