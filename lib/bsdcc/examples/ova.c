/* ova.c: overlay 1 (see ovmain.c) */
int b1();

a1(n)
{
	if (n <= 0)
		return (1);
	return (2 * b1(n - 1));
}

long
al(n)
{
	return (100000L * n + a1(n));
}
