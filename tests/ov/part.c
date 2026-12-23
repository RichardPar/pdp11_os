/* One overlay of ovtest, N 1, 2 or 3: some 20 KB of code in grind. */
#include "ov.h"

#define F2(n, name) ov##n##_##name
#define F(n, name) F2(n, name)
#if N == 1
#define NEXT 2
#elif N == 2
#define NEXT 3
#else
#define NEXT 1
#endif
#define ME(name) F(N, name)
#define NX(name) F(NEXT, name)

/* straight-line work, too much to fit three of in 64 KB */
#define S v = (u16)((u16)(v * 5u + 0x3d + N) ^ (v >> 7));
#define S8 S S S S S S S S
#define S64 S8 S8 S8 S8 S8 S8 S8 S8
#define S512 S64 S64 S64 S64 S64 S64 S64 S64

u16 ME(grind)(u16 v)
{
	S512 S512 S512
	return v;
}

/* through the overlays in turn, depth times, a long result each way */
u32 ME(mix)(u32 v, int depth)
{
	v = (v << 3 | v >> 29) ^ ME(grind)((u16)v);
	if (depth > 0)
		v = NX(mix)(v, depth - 1) + N;
	return v ^ ME(grind)((u16)(v >> 16));
}

/* the next overlay's mix through a pointer the base holds */
u32 ME(viaptr)(u32 v)
{
	return mix[NEXT](v, 2) + ME(grind)(7);
}

/* setjmp here; the next overlays go deeper, and the last longjmps back */
u32 ME(try)(int n)
{
	volatile u16 before = ME(grind)(n);
	if (setjmp(jb))
		return (u32)before << 16 | ME(grind)(before);	/* mapped again? */
	NX(dive)(n);
	return 0;		/* not reached */
}

void ME(dive)(int n)
{
	if (n <= 0)
		longjmp(jb, 1);
	ME(grind)(n);
	NX(dive)(n - 1);
}

void ME(sig)(int s)
{
	(void)s;
	sigs += ME(grind)(1) == ME(grind)(1);
}
