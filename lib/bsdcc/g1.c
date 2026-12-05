#include "c1.h"
int	line;
int	nerror;
struct	table	lsptab[1];
int	nstack;
int	nfloat;
char	*funcbase;
char	*curbase;
char	*coremax;
long	totspace;
int	regpanic;
int	panicposs;
jmp_buf	jmpbuf;
int	xlab1;
int	xlab2;
int	xop;
int	xzero;
