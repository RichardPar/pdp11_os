/* Numbers: the PDP-11's 32-bit F format, about 7 digits.  The type is opaque
 * so that the compiler cannot use libgcc's floating point, which does not
 * work in this format.  With an FP11 the arithmetic is fp11.s, without one
 * libgcc's routines; the two give the same results. */
#ifndef NUM_H
#define NUM_H

typedef struct { unsigned short hi, lo; } num;

extern int usefpu;
void numfail(const char *) __attribute__((noreturn));	/* the user's */

/* libgcc's own cores (tools/libgcc/decfp.c), on the number's bits */
unsigned long decf_add(unsigned long, unsigned long), decf_mul(unsigned long, unsigned long);
unsigned long decf_div(unsigned long, unsigned long), decf_fromu(unsigned long, int);
long decf_fix(unsigned long);

/* fp11.s: the arithmetic returns nonzero on overflow */
int f11_add(num *, const num *, const num *), f11_sub(num *, const num *, const num *);
int f11_mul(num *, const num *, const num *), f11_div(num *, const num *, const num *);
void f11_flt(num *, const long *), f11_fix(long *, const num *);

num n_add(num, num), n_sub(num, num), n_mul(num, num), n_div(num, num);
num n_long(long), n_neg(num), n_abs(num);
long n_fix(num);		/* towards zero; fails if it does not fit */
num n_int(num);			/* the floor */
num n_trunc(num);
int n_cmp(num, num), n_sign(num);

/* decimal; n_parse returns the characters used, 0 if there is no number */
int n_parse(const char *, num *);
void n_format(num, char *);	/* at most 15 characters */
int n_digits(num, char *);

num n_sqr(num), n_exp(num), n_log(num), n_log10(num), n_sin(num), n_cos(num);
num n_atn(num), n_pow(num, num), n_rnd(void);
void n_seed(unsigned long);

#endif
