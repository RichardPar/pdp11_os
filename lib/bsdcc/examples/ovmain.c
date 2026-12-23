/*
 * ovmain.c, ova.c, ovb.c: a program in overlays.  The code of ova.c and
 * of ovb.c takes turns at the same addresses; calls between them go by
 * way of stubs ld puts in the base.
 *
 *	cc -o ov ovmain.c -Z ova.c -Z ovb.c -Y
 *	./ov
 */
int a1(), b1();
long al();

main()
{
	int (*f)();

	f = b1;
	printf("a1(3) %d, b1(4) %d, via a pointer %d, al(7) %ld\n",
	    a1(3), b1(4), (*f)(2), al(7));
	return (0);
}
