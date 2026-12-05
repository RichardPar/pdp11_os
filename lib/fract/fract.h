/* xfract's two arithmetics.  Each file works out one row of the picture:
 * how many steps each point takes to leave the circle of radius 2. */
#ifndef FRACT_H
#define FRACT_H

typedef long fix;		/* Q8.24 */
#define FIXONE 16777216L

struct view {
	fix x, y, step;		/* the centre, and a pixel: fixed point */
	fix jx, jy;		/* Julia's constant */
	double dx, dy, dstep;	/* the same, for the FP11 */
	double djx, djy;
	int julia, limit;
};

/* n points of row py, every `every` pixels, of a w by h picture */
void row_fixed(const struct view *, int py, int w, int h, int every, int *out, int n);
void row_fpu(const struct view *, int py, int w, int h, int every, int *out, int n);

/* The view in double, for the FP11 only. */
void fpu_from_fixed(struct view *);	/* take the fixed point view */
void fpu_to_fixed(struct view *);	/* and give it back */
/* the centre to pixel (px, py) of a w by h picture, then 4 times in (1),
 * out (-1) or neither (0) */
void fpu_move(struct view *, int px, int py, int w, int h, int in);
void fpu_julia_here(struct view *);	/* the constant is the centre */
#endif
