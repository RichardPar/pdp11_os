/* ovb.c: overlay 2 (see ovmain.c) */
int a1();

b1(n)
{
	if (n <= 0)
		return (1);
	return (3 * a1(n - 1) + 1);
}
