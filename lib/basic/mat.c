/* MAT.  A matrix is rows 1 to d1 and columns 1 to d2 of an array; row and
 * column 0 are left alone.  An array of one dimension is one column. */
#include "basic.h"

num matdet;
int matrows, matcols;

static unsigned rows(const struct var *v) { return v->d1; }
static unsigned cols(const struct var *v) { return v->d2 ? v->d2 : 1; }
static union cell *at(struct var *v, unsigned i, unsigned j)
{
	return &v->a[v->d2 ? i * (v->d2 + 1) + j : i];
}

static void exists(struct var *v)
{
	if (!v->a)
		dim(v, 10, 10);
}

static void numbers(const struct var *v)
{
	if (v->type == T_STR)
		fail(52, "Type mismatch");
}

static num get(struct var *v, unsigned i, unsigned j)
{
	return v->type == T_INT ? n_long(at(v, i, j)->i) : at(v, i, j)->n;
}

static void set(struct var *v, unsigned i, unsigned j, num n)
{
	if (v->type == T_INT) {
		long x = n_fix(n);
		if (x < -32768L || x > 32767)
			fail(51, "Integer error");
		at(v, i, j)->i = x;
	} else
		at(v, i, j)->n = n;
}

/* make v r by c; vector: one dimension */
static void shape(struct var *v, unsigned r, unsigned c, int vector)
{
	unsigned d2 = vector ? 0 : c;
	if (!v->a || v->d1 != r || v->d2 != d2)
		dim(v, r, d2);
}

/* results are built here, so that MAT A = A * B works */
static num *work;
static num *space(unsigned long n)
{
	free(work);
	work = n && n <= 4000 ? malloc((unsigned)n * sizeof *work) : 0;
	if (!work)
		fail(11, "Maximum memory exceeded");
	return work;
}

static void give(struct var *d, unsigned r, unsigned c, int vector)
{
	const num *w = work;
	unsigned i, j;
	shape(d, r, c, vector);
	for (i = 1; i <= r; i++)
		for (j = 1; j <= c; j++)
			set(d, i, j, *w++);
}

/* Gauss-Jordan with partial pivoting, on the n by 2n matrix at w */
static void invert(num *w, unsigned n)
{
	unsigned i, j, k, best, wide = 2 * n;
	num det = n_long(1), t, f;

	for (k = 0; k < n; k++) {
		best = k;
		for (i = k + 1; i < n; i++)
			if (n_cmp(n_abs(w[i * wide + k]), n_abs(w[best * wide + k])) > 0)
				best = i;
		if (!n_sign(w[best * wide + k])) {
			matdet = n_long(0);
			fail(56, "Can't invert matrix");
		}
		if (best != k) {
			for (j = 0; j < wide; j++) {
				t = w[k * wide + j];
				w[k * wide + j] = w[best * wide + j];
				w[best * wide + j] = t;
			}
			det = n_neg(det);
		}
		f = w[k * wide + k];
		det = n_mul(det, f);
		for (j = 0; j < wide; j++)
			w[k * wide + j] = n_div(w[k * wide + j], f);
		for (i = 0; i < n; i++) {
			if (i == k || !n_sign(f = w[i * wide + k]))
				continue;
			for (j = 0; j < wide; j++)
				w[i * wide + j] = n_sub(w[i * wide + j], n_mul(f, w[k * wide + j]));
		}
	}
	matdet = det;
}

void mat(int which, int ndims, int dest, int ai, int bi)
{
	struct var *d = &vars[dest], *a, *b;
	unsigned i, j, k, r, c, n;
	num *w, s;

	if (ndims) {		/* "(m,n)" gives the new shape */
		int q = ndims == 2 ? popint() : 0, m = popint();
		dim(d, m, q);
	}
	switch (which) {
	case M_READ:
		exists(d);
		for (i = 1; i <= rows(d); i++)
			for (j = 1; j <= cols(d); j++)
				mat_read(d, at(d, i, j));
		return;
	case M_PRINT:		/* ai is the separator, not a variable */
		exists(d);
		for (i = 1; i <= rows(d); i++) {
			for (j = 1; j <= cols(d); j++)
				mat_print(d, at(d, i, j), ai);
			if (ai && d->d2)
				mat_newline();
		}
		if (ai && !d->d2)
			mat_newline();
		return;
	case M_INPUT: {
		int first = 1;
		exists(d);
		matrows = matcols = 0;
		for (i = 1; i <= rows(d); i++)
			for (j = 1; j <= cols(d); j++) {
				if (!mat_input(d, at(d, i, j), first))
					return;
				first = 0;
				if (d->d2)
					matrows = i, matcols = j;
				else
					matrows = i;
			}
		return;
	}
	case M_ZER:
	case M_CON:
	case M_IDN:
		numbers(d);
		exists(d);
		for (i = 1; i <= rows(d); i++)
			for (j = 1; j <= cols(d); j++)
				set(d, i, j, n_long(which == M_CON || (which == M_IDN && i == j)));
		return;
	}
	a = &vars[ai];
	b = &vars[bi];
	numbers(d);
	numbers(a);
	exists(a);
	r = rows(a);
	c = cols(a);
	switch (which) {
	case M_COPY:
	case M_SCALE:
		s = which == M_SCALE ? popnum() : n_long(1);
		w = space((unsigned long)r * c);
		for (i = 1; i <= r; i++)
			for (j = 1; j <= c; j++)
				*w++ = which == M_SCALE ? n_mul(s, get(a, i, j)) : get(a, i, j);
		give(d, r, c, !a->d2);
		break;
	case M_ADD:
	case M_SUB:
		numbers(b);
		exists(b);
		if (rows(b) != r || cols(b) != c)
			fail(55, "Matrix dimension error");
		w = space((unsigned long)r * c);
		for (i = 1; i <= r; i++)
			for (j = 1; j <= c; j++)
				*w++ = which == M_ADD ? n_add(get(a, i, j), get(b, i, j))
						      : n_sub(get(a, i, j), get(b, i, j));
		give(d, r, c, !a->d2);
		break;
	case M_MUL:
		numbers(b);
		exists(b);
		if (rows(b) != c)
			fail(55, "Matrix dimension error");
		k = cols(b);
		w = space((unsigned long)r * k);
		for (i = 1; i <= r; i++)
			for (j = 1; j <= k; j++) {
				s = n_long(0);
				for (n = 1; n <= c; n++)
					s = n_add(s, n_mul(get(a, i, n), get(b, n, j)));
				*w++ = s;
			}
		give(d, r, k, !b->d2);
		break;
	case M_TRN:
		w = space((unsigned long)r * c);
		for (j = 1; j <= c; j++)
			for (i = 1; i <= r; i++)
				*w++ = get(a, i, j);
		give(d, c, r, 0);
		break;
	case M_INV:
		if (r != c || !a->d2)
			fail(55, "Matrix dimension error");
		w = space(2UL * r * r);
		for (i = 0; i < r; i++)
			for (j = 0; j < 2 * r; j++)
				w[i * 2 * r + j] = j < r ? get(a, i + 1, j + 1) : n_long(j - r == i);
		invert(w, r);
		shape(d, r, r, 0);
		for (i = 0; i < r; i++)
			for (j = 0; j < r; j++)
				set(d, i + 1, j + 1, w[i * 2 * r + r + j]);
		break;
	}
	free(work);
	work = 0;
}
