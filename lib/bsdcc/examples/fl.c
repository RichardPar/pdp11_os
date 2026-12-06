double pi = 3.14159265;
float half = 0.5;
double area(r) double r; { return pi * r * r; }
main()
{
	double a, s;
	float f;
	long big;
	int i;

	a = area(10.0);
	s = 0.0;
	for (i = 1; i <= 100; i++)
		s += 1.0 / i;
	f = half * 3.0 + 1.25e2;
	big = a * 1000000.;
	printf("area*1e6 %ld\n", big);
	printf("harmonic(100)*1000 %d\n", (int)(s * 1000.0));
	printf("f*100 %d neg %d\n", (int)(f * 100.), (int)(-2.5e-1 * 400));
	printf("%d %d %d\n", a > 314.0, a < 314.2, a == 0.0);
	return 0;
}
