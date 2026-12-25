/* ecvt and fcvt for px's real-number output: our libc cannot print floating point.
 * The digits are made with the compiler's own double arithmetic, so it works without an FPU.
 *
 *	ecvt(v, n, &decpt, &sign)	n digits; the decimal point is decpt places in
 *	fcvt(v, n, &decpt, &sign)	n digits after the point; decpt may be 0 or negative
 *
 * The string is static, and has no more than 17 digits (all a D-format double holds). */

#define MAXD 17

static char buf[MAXD + 4];

static char *cvt(double v, int n, int *decpt, int *sign, int fixed)
{
	int e = 0, i, d, nd;
	char dig[MAXD + 2];

	*sign = 0;
	if (v < 0) {
		*sign = 1;
		v = -v;
	}
	if (v != 0) {
		/* v = m * 10^e with 1 <= m < 10 */
		while (v >= 10) {
			v /= 10;
			e++;
		}
		while (v < 1) {
			v *= 10;
			e--;
		}
	}
	*decpt = e + 1;
	if (v == 0)
		*decpt = 1;
	nd = fixed ? n + *decpt : n;
	if (nd > MAXD)
		nd = MAXD;
	if (nd < 0)
		nd = 0;
	/* nd digits and one more, to round on */
	for (i = 0; i <= nd; i++) {
		d = (int)v;
		if (d > 9)
			d = 9;
		dig[i] = '0' + d;
		v = (v - d) * 10;
	}
	if (dig[nd] >= '5') {
		for (i = nd - 1; i >= 0; i--) {
			if (dig[i] == '9')
				dig[i] = '0';
			else {
				dig[i]++;
				break;
			}
		}
		if (i < 0) {			/* 99.9 became 100.0 */
			for (i = nd; i > 0; i--)
				dig[i] = dig[i - 1];
			dig[0] = '1';
			if (fixed)		/* one more digit before the point */
				nd++;
			(*decpt)++;
		}
	}
	if (nd == 0 && fixed && dig[0] == '0')
		*decpt = -n;
	for (i = 0; i < nd && i < MAXD; i++)
		buf[i] = dig[i];
	buf[i] = 0;
	return buf;
}

char *ecvt(double v, int n, int *decpt, int *sign)
{
	return cvt(v, n, decpt, sign, 0);
}

char *fcvt(double v, int n, int *decpt, int *sign)
{
	return cvt(v, n, decpt, sign, 1);
}
