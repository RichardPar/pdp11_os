long fact(n) { return n <= 1 ? 1L : n * fact(n - 1); }
long g(n) { long r; if (n <= 1) return 1L; r = fact(n - 1); return n * r; }
main()
{
	printf("%ld %ld %ld %ld %ld\n", fact(1), fact(2), fact(5), fact(12), g(12));
}
