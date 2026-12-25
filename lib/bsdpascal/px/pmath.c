/* The mathematical functions px calls, with the compiler's double arithmetic (no libm here).
 * Each takes the address of its argument and puts the result there; math.s turns that into px's
 * way of calling a C function: the argument on the stack, the result in fr0.  About 15 digits. */

#define LN2	0.69314718055994530942
#define PI	3.14159265358979323846
#define TWOPI	6.28318530717958647692
#define PIO2	1.57079632679489661923

static double pxsqrt(double x)
{
	double y;
	int e = 0, i;

	if (x <= 0)
		return 0;
	while (x >= 4) {
		x /= 4;
		e++;
	}
	while (x < 1) {
		x *= 4;
		e--;
	}
	y = (x + 1) / 2;
	for (i = 0; i < 6; i++)
		y = (y + x / y) / 2;
	while (e > 0) {
		y *= 2;
		e--;
	}
	while (e < 0) {
		y /= 2;
		e++;
	}
	return y;
}

static double pxexp(double x)
{
	double r, term, sum;
	int n, i;

	if (x > 88.0)
		x = 88.0;		/* the D format's range */
	if (x < -88.0)
		return 0;
	n = (int)(x / LN2 + (x < 0 ? -0.5 : 0.5));
	r = x - n * LN2;
	term = sum = 1;
	for (i = 1; i < 22; i++) {
		term = term * r / i;
		sum += term;
	}
	while (n > 0) {
		sum *= 2;
		n--;
	}
	while (n < 0) {
		sum /= 2;
		n++;
	}
	return sum;
}

static double pxlog(double x)
{
	double y, y2, term, sum;
	int e = 0, i;

	if (x <= 0)
		return 0;
	while (x >= 1.5) {
		x /= 2;
		e++;
	}
	while (x < 0.75) {
		x *= 2;
		e--;
	}
	y = (x - 1) / (x + 1);
	y2 = y * y;
	term = y;
	sum = 0;
	for (i = 1; i < 40; i += 2) {
		sum += term / i;
		term *= y2;
		if (term < 1e-19 && term > -1e-19)
			break;
	}
	return 2 * sum + e * LN2;
}

/* x in -PI..PI */
static double reduce(double x)
{
	int k;

	if (x > PI || x < -PI) {
		k = (int)(x / TWOPI + (x < 0 ? -0.5 : 0.5));
		x -= k * TWOPI;
	}
	return x;
}

static double pxsin(double x)
{
	double term, sum, x2;
	int i;

	x = reduce(x);
	x2 = x * x;
	term = sum = x;
	for (i = 1; i < 30; i++) {
		term = -term * x2 / ((2 * i) * (2 * i + 1));
		sum += term;
		if (term < 1e-19 && term > -1e-19)
			break;
	}
	return sum;
}

static double pxcos(double x)
{
	double term, sum, x2;
	int i;

	x = reduce(x);
	x2 = x * x;
	term = sum = 1;
	for (i = 1; i < 30; i++) {
		term = -term * x2 / ((2 * i - 1) * (2 * i));
		sum += term;
		if (term < 1e-19 && term > -1e-19)
			break;
	}
	return sum;
}

static double pxatan(double x)
{
	double term, sum, x2;
	int i, inv = 0, neg = 0;

	if (x < 0) {
		neg = 1;
		x = -x;
	}
	if (x > 1) {
		inv = 1;
		x = 1 / x;
	}
	/* atan x = 2 atan (x / (1 + sqrt (1 + x x))), three times: x < 0.1 */
	for (i = 0; i < 3; i++)
		x = x / (1 + pxsqrt(1 + x * x));
	x2 = x * x;
	term = sum = x;
	for (i = 1; i < 30; i++) {
		term = -term * x2;
		sum += term / (2 * i + 1);
		if (term < 1e-19 && term > -1e-19)
			break;
	}
	sum *= 8;
	if (inv)
		sum = PIO2 - sum;
	return neg ? -sum : sum;
}

void pxm_sqrt(double *p) { *p = pxsqrt(*p); }
void pxm_exp(double *p) { *p = pxexp(*p); }
void pxm_log(double *p) { *p = pxlog(*p); }
void pxm_sin(double *p) { *p = pxsin(*p); }
void pxm_cos(double *p) { *p = pxcos(*p); }
void pxm_atan(double *p) { *p = pxatan(*p); }
